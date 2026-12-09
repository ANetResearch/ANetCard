// Pairing in person over every channel; see pairlab.h.
#include "pairlab.h"

#include <atomic>
#include <initializer_list>
#include <cstdio>
#include <cstring>

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "fx.h"
#include "hlink.h"
#include "hw.h"
#include "i18n.h"
#include "nearby.h"
#include "nfc.h"
#include "social.h"
#include "ultra.h"

namespace pairlab {
namespace {

// Go: [kGo, step, skip]; Ready: [kReady, step]; Result: [kResultMsg, step, ok].
enum Ctl : uint8_t { kGo = 1, kReady = 2, kResultMsg = 3 };

SemaphoreHandle_t lock = nullptr;
Status status{};
std::atomic<bool> running{false};
std::atomic_bool cancel{false};
bool full_test = false;   // NFC and vibration too ("pair channels all")
char identity[176];
char peer_line[176];

void Set(int step, Result r, uint32_t ms = 0) {
    xSemaphoreTake(lock, portMAX_DELAY);
    status.result[step] = r;
    if (ms) status.ms[step] = ms;
    status.current = r == Result::kRunning ? step : (status.current == step ? -1 : status.current);
    xSemaphoreGive(lock);
    if (r != Result::kRunning && r != Result::kWaiting) {
        static const char* const kNames[] = {"waiting", "running", "passed", "failed", "skipped"};
        std::printf("HC pairlab step=%s result=%s ms=%lu\n", StepName(static_cast<Step>(step)), kNames[static_cast<int>(r)],
                    static_cast<unsigned long>(ms));
    }
}

void SetPhase(Phase p) {
    xSemaphoreTake(lock, portMAX_DELAY);
    status.phase = p;
    xSemaphoreGive(lock);
}

bool Send(Ctl type, int step, uint8_t ok = 0) {
    const uint8_t m[3] = {type, static_cast<uint8_t>(step), ok};
    return nearby::SendControl(m, sizeof(m));
}

// Waits for `type` about `step`; false on timeout or cancel.
bool Expect(Ctl type, int step, uint32_t timeout_ms, uint8_t* ok = nullptr) {
    const int64_t until = esp_timer_get_time() + static_cast<int64_t>(timeout_ms) * 1000;
    while (!cancel.load() && esp_timer_get_time() < until) {
        uint8_t m[8];
        const int n = nearby::ReceiveControl(m, sizeof(m), 100);
        if (n >= 2 && m[0] == type && m[1] == step) {
            if (ok) *ok = n >= 3 ? m[2] : 0;
            return true;
        }
    }
    return false;
}

void StackPrompt() {
    // The vibration needs the cards back to back: four seconds to do it.
    for (int s = 4; s > 0 && !cancel.load(); --s) {
        xSemaphoreTake(lock, portMAX_DELAY);
        status.stack_prompt = true;
        status.stack_left_s = s;
        xSemaphoreGive(lock);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    status.stack_prompt = false;
    xSemaphoreGive(lock);
}

void Hex(const uint8_t* p, size_t n, char* out) {
    for (size_t i = 0; i < n; ++i) std::snprintf(out + 2 * i, 3, "%02x", p[i]);
}

// The data part of a step. The leader sends; the follower receives and
// checks. Returns true when the follower received the proof.
bool Carry(Step step, bool leader, const uint8_t* proof) {
    switch (step) {
        case Step::kNfc: {
            char mine[16], theirs[32] = "";
            Hex(proof, 4, mine);
            nfc::ExchangeResult r{};
            const bool allowed = nfc::TargetModeAllowed();
            nfc::AllowTargetMode(true);
            const esp_err_t e = nfc::Exchange(mine, theirs, sizeof(theirs), 8000, cancel, &r);
            nfc::AllowTargetMode(allowed);
            nfc::Sleep();
            return e == ESP_OK && std::strcmp(theirs, mine) == 0;
        }
        case Step::kVibration: {
            if (leader) return hlink::Send(proof, 3) == ESP_OK;
            uint8_t got[3];
            return hlink::Receive(got, 3, 9000) == ESP_OK && std::memcmp(got, proof, 3) == 0;
        }
        case Step::kSound: {
            // The follower listens while the leader's tune plays (LeadStep).
            uint8_t got[ultra::kMaxBytes];
            const bool ok = ultra::Receive(got, sizeof(got), 20000, &cancel) == 4 && std::memcmp(got, proof, 4) == 0;
            hw::AudioSetRate(hw::kAudioSampleRate);
            hw::AudioPower(false);
            return ok;
        }
        default: return false;
    }
}

// While the tune plays: has the follower answered? (Checked every 20 ms.)
struct Answer {
    int step;
    bool answered;
    uint8_t ok;
};

bool Answered(void* context) {
    auto* a = static_cast<Answer*>(context);
    if (cancel.load()) return true;
    uint8_t m[8];
    const int n = nearby::ReceiveControl(m, sizeof(m), 0);
    if (n >= 3 && m[0] == kResultMsg && m[1] == a->step) {
        a->answered = true;
        a->ok = m[2];
    }
    return a->answered;
}

uint32_t Since(int64_t t0) { return static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000); }

// The leader's part of a step. Every step, skipped ones too, starts with Go
// and waits for the follower's Ready: the follower may finish the radio
// exchange seconds later, and a message sent before its session starts is
// lost.
void LeadStep(Step step) {
    const int i = static_cast<int>(step);
    uint8_t proof[4];
    char label[16];
    std::snprintf(label, sizeof(label), "pair %s", StepName(step));
    nearby::Proof(label, proof, sizeof(proof));
    Set(i, Result::kRunning);
    const int64_t t0 = esp_timer_get_time();
    const bool skip = step == Step::kNfc && !nfc::TargetModeAllowed();
    bool ready = false;
    for (int attempt = 0; attempt < 8 && !ready && !cancel.load(); ++attempt) {
        Send(kGo, i, skip ? 1 : 0);
        ready = Expect(kReady, i, 1500);
    }
    if (!ready) {
        Set(i, Result::kFailed, Since(t0));
        return;
    }
    if (skip) {
        Set(i, Result::kSkipped);
        return;
    }
    if (step == Step::kVibration) StackPrompt();
    vTaskDelay(pdMS_TO_TICKS(step == Step::kVibration ? 600 : 400));   // the other card is listening
    if (step == Step::kSound) {
        // The tune plays until the other card has the proof, then ends.
        Answer answer{i, false, 0};
        ultra::SendOverMusic(proof, 4, 20000, Answered, &answer, 0.75f);
        hw::AudioSetRate(hw::kAudioSampleRate);
        hw::AudioPower(false);
        if (!answer.answered) answer.answered = Expect(kResultMsg, i, 3000, &answer.ok);
        Set(i, answer.answered && answer.ok == 1 ? Result::kPassed : Result::kFailed, Since(t0));
        return;
    }
    Carry(step, true, proof);
    uint8_t ok = 0;
    const bool answered = Expect(kResultMsg, i, step == Step::kNfc ? 10000 : 6000, &ok);
    Set(i, answered && ok == 1 ? Result::kPassed : Result::kFailed, Since(t0));
}

// The follower answers whichever step the leader starts; steps it never
// heard of are marked failed.
void Follow() {
    int next = static_cast<int>(Step::kNfc);
    for (int k = next; k < kSteps; ++k) Set(k, Result::kWaiting);
    int64_t waiting_since = esp_timer_get_time();
    Set(next, Result::kRunning);
    while (next < kSteps && !cancel.load()) {
        if (esp_timer_get_time() - waiting_since > 40000000) {   // the leader went quiet
            for (int k = next; k < kSteps; ++k) Set(k, Result::kFailed, 0);
            return;
        }
        uint8_t m[8];
        const int n = nearby::ReceiveControl(m, sizeof(m), 100);
        if (n < 2 || m[0] != kGo) continue;
        const int step = m[1];
        if (step < next) {   // a repeated Go: our Ready was lost
            Send(kReady, step);
            continue;
        }
        if (step >= kSteps) continue;
        for (int k = next; k < step; ++k) Set(k, Result::kSkipped);   // the leader left them out
        Send(kReady, step);
        next = step + 1;
        if (n >= 3 && m[2] == 1) {
            Set(step, Result::kSkipped);
        } else {
            Set(step, Result::kRunning);
            const int64_t t0 = esp_timer_get_time();
            uint8_t proof[4];
            char label[16];
            std::snprintf(label, sizeof(label), "pair %s", StepName(static_cast<Step>(step)));
            nearby::Proof(label, proof, sizeof(proof));
            if (static_cast<Step>(step) == Step::kVibration) StackPrompt();
            const bool ok = Carry(static_cast<Step>(step), false, proof);
            Send(kResultMsg, step, ok ? 1 : 0);
            Set(step, ok ? Result::kPassed : Result::kFailed, Since(t0));
        }
        if (next < kSteps) Set(next, Result::kRunning);
        waiting_since = esp_timer_get_time();
    }
}

void Task(void*) {
    fx::Mute(true);   // the sound steps own the speaker and microphones
    const int64_t t0 = esp_timer_get_time();
    nearby::Exchange ex{};
    const esp_err_t e = nearby::PairExchange(identity, &ex, 120000, cancel);
    if (e != ESP_OK) {
        Set(0, Result::kFailed, static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000));
        SetPhase(cancel.load() ? Phase::kOff : Phase::kNotFound);
    } else {
        std::snprintf(peer_line, sizeof(peer_line), "%s", ex.line);
        const bool leader = nearby::IsLeader();
        xSemaphoreTake(lock, portMAX_DELAY);
        status.code = ex.code;
        status.leader = leader;
        std::snprintf(status.card, sizeof(status.card), "%s", ex.card);
        // The name from the identity line ("…;name=…;").
        const char* n = std::strstr(ex.line, ";name=");
        size_t k = 0;
        if (n) {
            n += 6;
            while (n[k] && n[k] != ';' && k + 1 < sizeof(status.name)) ++k;
            std::memcpy(status.name, n, k);
        }
        status.name[k] = '\0';
        status.phase = Phase::kTesting;
        xSemaphoreGive(lock);
        Set(0, Result::kPassed, static_cast<uint32_t>((esp_timer_get_time() - t0) / 1000));
        if (leader) {
            for (Step s : {Step::kNfc, Step::kVibration, Step::kSound}) {
                if (cancel.load()) break;
                if (!full_test && s != Step::kSound) {
                    Set(static_cast<int>(s), Result::kSkipped);
                    continue;
                }
                LeadStep(s);
            }
        } else {
            Follow();
        }
        nearby::EndSession();
        SetPhase(cancel.load() ? Phase::kOff : Phase::kDone);
    }
    fx::Mute(false);
    running = false;
    vTaskDelete(nullptr);
}

}  // namespace

const char* StepName(Step step) {
    switch (step) {
        case Step::kRadio: return "radio";
        case Step::kNfc: return "nfc";
        case Step::kVibration: return "vibration";
        case Step::kSound: return "sound";
    }
    return "?";
}

void Start(const char* line) {
    if (!lock) lock = xSemaphoreCreateMutex();
    if (running.exchange(true)) return;
    std::snprintf(identity, sizeof(identity), "%s", line);
    peer_line[0] = '\0';
    cancel = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    status = Status{};
    status.phase = Phase::kSearching;
    status.current = 0;
    status.result[0] = Result::kRunning;
    xSemaphoreGive(lock);
    if (xTaskCreate(Task, "pairlab", 6144, nullptr, 4, nullptr) != pdPASS) {
        running = false;
        SetPhase(Phase::kNotFound);
    }
}

void Cancel() {
    cancel = true;
    ultra::Stop();
    nearby::EndSession();
}

Status Get() {
    if (!lock) return Status{};
    xSemaphoreTake(lock, portMAX_DELAY);
    const Status s = status;
    xSemaphoreGive(lock);
    return s;
}

bool Active() { return running.load(); }

void SetFullTest(bool on) { full_test = on; }
bool FullTest() { return full_test; }

bool Confirm() {
    if (!peer_line[0] || Get().phase != Phase::kDone) return false;
    return social::AddFromLine(peer_line);
}

}  // namespace pairlab
