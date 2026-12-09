// QR codes and status for the access-point portal; see setup_page.h.
#include "setup_page.h"

#include <cstdio>
#include <cstring>

#include <esp_timer.h>

#include "fx.h"
#include "hw.h"
#include "gfx.h"
#include "i18n.h"
#include "qr.h"
#include "readfont.h"
#include "look.h"

namespace setup_page {
namespace {

using ui::Rect;

constexpr int64_t kCloseAfterJoinUs = 15 * 1000000LL;   // setup: AP closes this long after success
constexpr int64_t kIdleCloseUs = 10 * 60 * 1000000LL;   // no phone and no request for this long

const char* ReasonText(const char* reason) {
    if (std::strcmp(reason, "wrong_password") == 0) return T("Wrong password", "密码不正确");
    if (std::strcmp(reason, "not_found") == 0) return T("Network not found", "未找到该网络");
    return T("Timed out", "连接超时");
}

class PortalPage : public ui::Page {
public:
    const char* Name() const override { return "portal"; }
    gfx::Color Background() const override { return gfx::kBlack; }
    uint32_t IdleTimeoutMs() const override { return 0; }   // the QR code stays readable
    bool CursorVisible() const override { return false; }

    void Prepare(portal::Mode mode) { mode_ = mode; }

    void Enter() override {
        if (portal::Active() && portal::Get().mode == mode_) return;
        failed_ = false;
        code_.size = 0;
        // A hub exchange or sync holds most of the memory for a few seconds:
        // none starts from now on, and the access point waits for the one
        // that is running.
        portal::SetPending(true);
        waiting_ = true;
        wait_since_ = esp_timer_get_time();
        StartWhenQuiet();
    }

    void Removed() override {
        waiting_ = false;
        portal::SetPending(false);
        portal::Stop();
        qr_text_[0] = '\0';
    }

    bool Update(float dt) override {
        if (failed_) {
            ui::Pop();
            return false;
        }
        if (waiting_) {
            StartWhenQuiet();
            return true;
        }
        clock_ += dt;
        const int64_t now = esp_timer_get_time();
        if (now - polled_ < 250000) return Busy();
        polled_ = now;
        const portal::Status st = portal::Get();
        // Close: the page said so, setup finished, or nobody has used it for a while.
        const bool joined_long_ago = mode_ == portal::Mode::kSetup && st.join == portal::Join::kConnected &&
                                     now - st.joined_at_us > kCloseAfterJoinUs;
        const bool idle = st.stations == 0 && now - st.last_request_us > kIdleCloseUs && now - opened_at_ > kIdleCloseUs;
        if (st.done || joined_long_ago || idle) {
            if (joined_long_ago) ui::Toast(T("Wi-Fi connected", "Wi-Fi 已连接"));
            ui::Pop();
            return false;
        }
        bool changed = false;
        if (st.stations != shown_.stations || st.join != shown_.join || std::strcmp(st.reason, shown_.reason) != 0 ||
            std::strcmp(st.join_ssid, shown_.join_ssid) != 0 || std::strcmp(st.password, shown_.password) != 0) {
            if (st.join == portal::Join::kConnected && shown_.join != portal::Join::kConnected) fx::Play(fx::Cue::kDone);
            if (st.join == portal::Join::kFailed && shown_.join != portal::Join::kFailed) fx::Play(fx::Cue::kError);
            // A phone on the access point: show the page address unless the user chose a code.
            if (!manual_) show_url_ = st.stations > 0;
            shown_ = st;
            changed = true;
        }
        if (changed) Refresh(false);
        return changed || Busy();
    }

    bool HandleKey(const hw::KeyEvent& event) override {
        const bool confirm = event.key == hw::kKeyActA || event.key == hw::kKeyPwrA;
        if (confirm && !event.pressed && event.held_ms < 600) {
            show_url_ = !show_url_;
            manual_ = true;
            Refresh(true);
            return true;
        }
        return false;
    }

    void Draw() override {
        if (failed_) return;
        if (waiting_) {
            gfx::TextCentered(kFontUi, gfx::kWidth / 2, 70, T("Starting hotspot", "正在开启热点"), gfx::kWhite);
            gfx::TextCentered(kFontSmall, gfx::kWidth / 2, 94, T("Please wait.", "请稍候。"), gfx::kGray400);
            return;
        }
        DrawQr();
        DrawSide();
    }

private:
    static constexpr int64_t kQuietWaitUs = 15000000;

    void StartWhenQuiet() {
        const int64_t now = esp_timer_get_time();
        if (portal::NetworkBusy() && now - wait_since_ < kQuietWaitUs) return;
        if (now - wait_since_ > 100000) std::printf("HC portal waited_ms=%lld\n", (now - wait_since_) / 1000);
        waiting_ = false;
        const esp_err_t result = portal::Start(mode_);
        portal::SetPending(false);
        if (result != ESP_OK) {
            std::printf("HC portal start failed %s\n", esp_err_to_name(result));
            ui::Toast(T("Hotspot unavailable", "无法开启热点"), true);
            failed_ = true;
            return;
        }
        show_url_ = false;
        manual_ = false;
        opened_at_ = now;
        Refresh(true);
    }

    bool Busy() const { return shown_.join == portal::Join::kConnecting; }

    void Refresh(bool force) {
        char text[96];
        if (show_url_) std::snprintf(text, sizeof(text), "%s", portal::kUrl);
        else portal::WifiQr(text, sizeof(text));
        if (force || std::strcmp(text, qr_text_) != 0) {
            std::snprintf(qr_text_, sizeof(qr_text_), "%s", text);
            if (!qr::Encode(qr_text_, &code_)) code_.size = 0;
        }
        if (force) shown_ = portal::Get();
    }

    // The code on a white plate, top left; below it, which scanner to use.
    void DrawQr() const {
        constexpr int kBox = 136;
        constexpr int kX = 6, kY = 6;
        if (code_.size == 0) return;
        const int quiet = 2;
        const int m = kBox / (code_.size + 2 * quiet);
        const int plate = m * (code_.size + 2 * quiet);
        const int ox = kX + (kBox - plate) / 2;
        const int oy = kY + (kBox - plate) / 2;
        gfx::RoundFill(ox - 2, oy - 2, plate + 4, plate + 4, 8, gfx::kWhite);
        const int qx = ox + quiet * m, qy = oy + quiet * m;
        for (int y = 0; y < code_.size; ++y) {
            int run = -1;
            for (int x = 0; x <= code_.size; ++x) {
                const bool dark = x < code_.size && code_.Get(x, y);
                if (dark && run < 0) run = x;
                if (!dark && run >= 0) {
                    gfx::Fill(qx + run * m, qy + y * m, (x - run) * m, m, gfx::kBlack);
                    run = -1;
                }
            }
        }
        // WeChat's scanner does not join Wi-Fi networks; the system camera does.
        gfx::TextCentered(kFontSmall, kX + kBox / 2, 150, show_url_ ? T("Scan to open the page", "相机扫码打开页面")
                                                               : T("Scan with phone camera", "请用手机相机扫码"),
                          gfx::kGray400);
    }

    // The network name in large type: on one line when it fits, otherwise
    // broken after its last hyphen ("ANET-CARD-" / "B008").
    static int DrawSsid(const anet_font_t& font, int x, int y, int w, const char* ssid) {
        if (gfx::TextWidth(font, ssid) <= w) {
            gfx::Text(font, x, y, ssid, gfx::kWhite);
            return y + font.height + 2;
        }
        const char* cut = std::strrchr(ssid, '-');
        if (!cut || !cut[1]) {
            gfx::TextFit(font, x, y, ssid, w, gfx::kWhite);
            return y + font.height + 2;
        }
        char head[24];
        std::snprintf(head, sizeof(head), "%.*s", static_cast<int>(cut - ssid + 1), ssid);
        gfx::TextFit(font, x, y, head, w, gfx::kWhite);
        gfx::TextFit(font, x, y + font.height, cut + 1, w, gfx::kWhite);
        return y + 2 * font.height + 2;
    }

    void DrawSide() const {
        const anet_font_t& big = readfont::Get();
        const anet_font_t& huge = readfont::Pager();
        const int x = 152, w = gfx::kWidth - x - 6;
        const portal::Status& st = shown_;
        const bool files = mode_ == portal::Mode::kFiles;
        const int step = show_url_ ? 2 : 1;
        char line[64];

        if (st.join == portal::Join::kConnecting) {
            gfx::Text(kFontSmall, x, 6, T("Connecting", "正在连接"), gfx::kGray400);
            DrawSsid(big, x, 28, w, st.join_ssid);
            ui::DrawLoadingDots(x + 24, 110, gfx::kWhite);
        } else if (st.join == portal::Join::kConnected) {
            gfx::Text(huge, x, 4, T("Connected", "已连接"), look::kFg);
            const int y = DrawSsid(big, x, 44, w, st.join_ssid);
            // English lines are broken by hand: TextWrap breaks between any two characters.
            gfx::TextWrap(kFontSmall, x, y + 6, w,
                          files ? T("Continue on the phone\nto view recordings.", "可继续在手机上查看录音。")
                                : T("The hotspot closes in\n15 s; the card then\nuses this network.",
                                    "热点将在 15 秒后关闭，卡片开始使用该网络。"),
                          gfx::kGray400, 3, 16);
        } else if (step == 1) {
            std::snprintf(line, sizeof(line), "1 / 2  %s", T("Join hotspot", "加入热点"));
            gfx::Text(kFontSmall, x, 6, line, gfx::kGray400);
            DrawSsid(big, x, 26, w, st.ssid);
            gfx::Text(kFontSmall, x, 88, T("Password", "密码"), gfx::kGray500);
            char pw[12];
            std::snprintf(pw, sizeof(pw), "%.4s %.4s", st.password, st.password + 4);
            gfx::Text(huge, x, 104, pw, gfx::kWhite);
            if (st.join == portal::Join::kFailed) {
                std::snprintf(line, sizeof(line), T("Failed: %s", "上次连接失败：%s"), ReasonText(st.reason));
                gfx::TextFit(kFontSmall, x, 138, line, w, look::kMuted);
            }
        } else {
            std::snprintf(line, sizeof(line), "2 / 2  %s",
                          files ? T("View recordings", "查看录音") : T("Open setup page", "打开配置页"));
            gfx::Text(kFontSmall, x, 6, line, files ? gfx::kGray400 : look::kFg);
            gfx::TextWrap(kFontSmall, x, 26, w,
                          files ? T("Scan, or open this\naddress in a browser:", "扫码，或在浏览器中输入：")
                                : T("If no page opens, turn off\nmobile data and open:",
                                    "未自动弹出时，请关闭移动数据，在浏览器中输入："),
                          gfx::kGray300, 3, 17);
            gfx::Text(huge, x, 66, hw::kApHost, gfx::kWhite);
            if (st.join == portal::Join::kFailed) {
                std::snprintf(line, sizeof(line), T("Failed: %s", "连接失败：%s"), ReasonText(st.reason));
                gfx::TextFit(kFontSmall, x, 110, line, w, look::kMuted);
            } else if (st.stations > 0) {
                gfx::Text(kFontSmall, x, 110, T("Phone connected", "手机已加入热点"), look::kFg);
            }
        }
        gfx::Text(kFontSmall, x, 154, show_url_ ? T("A Wi-Fi code", "A 热点码") : T("A URL code", "A 网址码"), gfx::kGray500);
        gfx::TextRight(kFontSmall, gfx::kWidth - 6, 154, T("B Exit", "B 退出"), gfx::kGray500);
    }

    portal::Mode mode_ = portal::Mode::kSetup;
    portal::Status shown_{};
    qr::Code code_{};
    char qr_text_[96] = "";
    bool show_url_ = false;
    bool manual_ = false;
    bool failed_ = false;
    bool waiting_ = false;     // for a hub exchange to end before the access point starts
    int64_t wait_since_ = 0;
    int64_t polled_ = 0;
    int64_t opened_at_ = 0;
    float clock_ = 0.0f;
};

PortalPage portal_page;

class PromptPage : public ui::Page {
public:
    const char* Name() const override { return "wifi-prompt"; }
    bool Modal() const override { return true; }
    void Draw() override {
        const Rect card = Card();
        ui::DrawTile(card, gfx::kGray800, ui::TileRadius(card, 14));
        gfx::Text(readfont::Get(), card.x + 14, card.y + 10, T("Unable to connect to Wi-Fi", "无法连接 Wi-Fi"),
                  gfx::kWhite);
        gfx::TextWrap(kFontSmall, card.x + 14, card.y + 38, card.w - 28,
                      T("No saved network is reachable.\nScan with a phone to set up a new network.",
                        "已保存的网络均无法连接。可用手机扫码，为卡片配置新的网络。"),
                      gfx::kGray300, 2, 16);
        ui::DrawButton(FocusRect(0), T("Later", "稍后"), nullptr, 0, this);
        ui::DrawButton(FocusRect(1), T("Set up by phone", "用手机配置"), nullptr, 1, this);
    }
    int FocusCount() const override { return 2; }
    Rect FocusRect(int index) const override {
        const Rect card = Card();
        const int w = (card.w - 28 - ui::kGap) / 2;
        return {card.x + 14 + index * (w + ui::kGap), card.Bottom() - 42, w, 32};
    }
    void Enter() override { focus = 1; }
    void Activate(int index) override {
        ui::Pop();
        if (index == 1) Open(portal::Mode::kSetup);
    }

private:
    static Rect Card() { return {ui::kMargin, 30, gfx::kWidth - 2 * ui::kMargin, gfx::kHeight - 30 - ui::kMargin}; }
};

PromptPage prompt_page;

}  // namespace

void Open(portal::Mode mode) {
    if (ui::TopPage() == &portal_page) return;
    portal_page.Prepare(mode);
    ui::Push(&portal_page);
}

bool IsOpen() { return ui::TopPage() == &portal_page; }

void OfferSetup() {
    if (ui::TopPage() == &prompt_page || ui::TopPage() == &portal_page) return;
    ui::Push(&prompt_page);
}

bool IsSetupPage(const ui::Page* page) { return page == &portal_page || page == &prompt_page; }

}  // namespace setup_page
