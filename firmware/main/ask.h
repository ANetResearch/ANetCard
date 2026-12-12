// A request for a decision (ANet Inbox contract 1.0, kind "ask") kept in a
// store::Message of kind kAsk, so that the record keeps its size:
//
//   text      summary 0x1F option 0 0x1F option 1 [0x1F option 2]
//   voice_ms  seconds from `at` to the expiry (at most 65535)
//   reserved  bits 0-1 risk (0 low, 1 medium, 2 high), bits 2-3 the deny
//             option, bits 4-5 the number of options, bits 8-10 the option
//             chosen + 1 (0: none), bit 11 chosen on this card, bits 12-13
//             the outcome (Outcome), bit 14 quiet (shown without an alert),
//             bit 15 spoken (a question answered in free text by voice)
//   state     kReceived open; kSent answered here, waiting for the Inbox's
//             verdict; kOpened settled; kFailed the Inbox did not accept
//             this card's answer (open again)
//
// An Inbox fits every ask to the card before sending it: a summary of at most
// 120 bytes, two or three options of at most 18 bytes each. A spoken question
// may have a single option, the one that skips it.
//
// An answer (store::Kind::kTaskAnswer) keeps the option chosen + 1 in
// `reserved`, or kSpokenAnswer when its text is the transcript of what the
// owner said.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "store.h"

namespace ask {

constexpr int kMaxOptions = 3;
constexpr char kSep = '\x1f';

enum class Outcome : uint8_t { kOpen, kAnswered, kExpired, kWithdrawn };

constexpr uint16_t kQuiet = 1u << 14;    // delivered without an alert (quiet hours)
constexpr uint16_t kSpoken = 1u << 15;   // form question with free text: answered by voice
constexpr uint16_t kFlags = kQuiet | kSpoken;
constexpr uint16_t kSpokenAnswer = 0x8000;   // kTaskAnswer.reserved: the text is the answer

struct Ask {
    char summary[128];
    char options[kMaxOptions][24];
    int count;
    int risk;
    int deny;
    uint32_t expires;   // Unix seconds
    int chosen;         // -1 for none
    bool here;          // chosen on this card
    Outcome outcome;
    bool quiet;         // arrived without an alert
    bool spoken;        // may be answered in free text by voice
};

inline uint16_t Pack(int risk, int deny, int count, int chosen, bool here = false, Outcome outcome = Outcome::kOpen) {
    return static_cast<uint16_t>((risk & 3) | ((deny & 3) << 2) | ((count & 3) << 4) | (((chosen + 1) & 7) << 8) |
                                 (here ? 1 << 11 : 0) | ((static_cast<int>(outcome) & 3) << 12));
}

// The packed fields of `reserved` with a new choice and outcome; the flags stay.
inline uint16_t Settle(uint16_t reserved, int chosen, bool here, Outcome outcome) {
    return static_cast<uint16_t>(Pack(reserved & 3, (reserved >> 2) & 3, (reserved >> 4) & 3, chosen, here, outcome) |
                                 (reserved & kFlags));
}

inline bool Unpack(const store::Message& m, Ask* a) {
    if (m.kind != store::Kind::kAsk) return false;
    *a = Ask{};
    a->risk = m.reserved & 3;
    a->deny = (m.reserved >> 2) & 3;
    a->count = (m.reserved >> 4) & 3;
    a->chosen = static_cast<int>((m.reserved >> 8) & 7) - 1;
    a->here = (m.reserved >> 11) & 1;
    a->outcome = static_cast<Outcome>((m.reserved >> 12) & 3);
    a->quiet = (m.reserved & kQuiet) != 0;
    a->spoken = (m.reserved & kSpoken) != 0;
    a->expires = m.at + m.voice_ms;
    const char* p = m.text;
    const char* end = std::strchr(p, kSep);
    int n = end ? static_cast<int>(end - p) : static_cast<int>(std::strlen(p));
    std::snprintf(a->summary, sizeof(a->summary), "%.*s", n, p);
    int found = 0;
    while (end && found < kMaxOptions) {
        p = end + 1;
        end = std::strchr(p, kSep);
        n = end ? static_cast<int>(end - p) : static_cast<int>(std::strlen(p));
        std::snprintf(a->options[found], sizeof(a->options[0]), "%.*s", n, p);
        ++found;
    }
    const int least = a->spoken ? 1 : 2;
    if (a->count < least || a->count > found) a->count = found;
    if (a->deny >= a->count) a->deny = a->count - 1;
    return a->count >= least;
}

// Whether this card may choose option i: denying is always possible; a card
// approves at most medium risk (it cannot tell who holds it).
inline bool MayChoose(const Ask& a, int i) { return i == a.deny || a.risk <= 1; }

// The option an answer chose, or -1 for a spoken answer or none.
inline int AnswerChoice(uint16_t answer_reserved) {
    return answer_reserved == 0 || answer_reserved == kSpokenAnswer ? -1 : static_cast<int>(answer_reserved) - 1;
}

// Whether the request still waits for a decision at Unix time `now`.
inline bool Open(const store::Message& m, const Ask& a, uint32_t now) {
    return a.outcome == Outcome::kOpen && m.state != store::State::kSent && now < a.expires;
}

}  // namespace ask
