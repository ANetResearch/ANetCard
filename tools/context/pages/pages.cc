// The pages of the second brain drawn on a computer: the card's own pages (ctx_page.cc), drawing code, fonts and rules; no card, no network.
//   pages <readfont.bin> <folder> [en]     writes one .ppm for each page
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "ctx.h"
#include "ctx_page.h"
#include "fx.h"
#include "i18n.h"
#include "look.h"
#include "mind.h"
#include "power.h"
#include "readfont.h"

// ---- the system
static int64_t clock_us = 1000000;
int64_t esp_timer_get_time() { return clock_us; }
namespace i18n { Lang current = Lang::kZh; }
namespace hw { esp_err_t DisplayBegin(int, int, int, int) { return 0; } esp_err_t DisplayStream(const void*, size_t) { return 0; } esp_err_t DisplayEnd() { return 0; } bool NetIp(char* o, size_t n) { std::snprintf(o, n, "192.168.1.20"); return true; } }
namespace diag { void Glyph(uint32_t c) { std::printf("MISSING CHARACTER U+%04X\n", unsigned(c)); } }
namespace fx { void Play(Cue, int) {} }
namespace power { bool ScreenOn() { return true; } void RequestWake(Reason) {} }
namespace mind { bool ByHand() { return true; } }
static anet_cjk_font_t cjk; static anet_font_t read_font; static std::vector<uint8_t> pack;
namespace readfont { const anet_font_t& Get() { return read_font; } }
static bool LoadFont(const char* path) {
    FILE* f = std::fopen(path, "rb"); if (!f) return false;
    std::fseek(f, 0, SEEK_END); pack.resize(std::ftell(f)); std::rewind(f); const bool ok = std::fread(pack.data(), 1, pack.size(), f) == pack.size(); std::fclose(f);
    uint32_t h[9]; std::memcpy(h, pack.data(), 36); const uint8_t* b = pack.data();
    if (!ok || h[1] != 2) return false;
    cjk = {}; cjk.count = h[3]; cjk.ascent = b[10]; cjk.glyphs = reinterpret_cast<const anet_cjk_glyph_t*>(b + h[6]); cjk.bitmap = b + h[7];
    read_font = {b[8], b[9], reinterpret_cast<const anet_glyph_t*>(b + h[4]), b + h[5], &cjk}; return true;
}

// ---- the runtime: a stack of pages, and what lies over them
namespace ui {
static std::vector<Page*> stack; static std::string toast;
void Push(Page* p, bool) { stack.push_back(p); p->focus = 0; p->Enter(); }
void Pop(bool) { if (stack.empty()) return; Page* p = stack.back(); stack.pop_back(); p->Leave(); p->Removed(); }
Page* TopPage() { return stack.empty() ? nullptr : stack.back(); }
bool Contains(const Page* p) { for (Page* q : stack) if (q == p) return true; return false; }
void SetFocus(Page* p, int i) { p->focus = i; }
void Toast(const char* t, bool) { toast = t; }
void RequestFullRedraw() {}
void DrawTile(const Rect& r, gfx::Color c, int radius) { gfx::RoundFill(r.x, r.y, r.w, r.h, radius, c); }
}

// ---- the card
static char network[33] = "Home"; static bool allowed = false; static uint32_t now_unix = 1766820000;
namespace ctx { bool Here(char s[33]) { std::strcpy(s, network); return network[0]; } bool Allowed() { return allowed; } void AllowHere(bool on) { allowed = on; } void Settle() {} }
static ctx::Host host{[] { return now_unix; }, [] { return clock_us / 1000; }, [](uint8_t* p, size_t n) { while (n--) *p++ = std::rand(); }, []() -> mind::Vault* { return nullptr; }, [] {}, [] {}, [] {}, [] {},
    [](const char*, void*, size_t) { return false; }, [](const char*, const void*, size_t) { return true; }, [](bool) {}, "ANet Card", false};

static std::string folder; static int number = 0;
static void Shot(const char* name) {
    clock_us += 1000000; ui::Page* p = ui::TopPage(); if (!p) { std::printf("no page for %s\n", name); return; }
    p->Update(0.02f); gfx::ResetView(); gfx::Clear(p->Background()); p->Draw();
    if (p->FocusCount() && p->CursorVisible()) { const gfx::Rect r = p->FocusRect(p->focus); gfx::InvertRounded(r.x, r.y, r.w, r.h, p->FocusRadius(p->focus)); }
    if (!ui::toast.empty()) { const int w = std::min(gfx::kWidth - 2 * look::kInset, gfx::TextWidth(kFontUi, ui::toast.c_str()) + 28); look::Card((gfx::kWidth - w) / 2, 128, w, 32); gfx::TextFit(kFontUi, (gfx::kWidth - w) / 2 + 14, 135, ui::toast.c_str(), w - 28, look::kFg); ui::toast.clear(); }
    char path[300]; std::snprintf(path, sizeof path, "%s/%d-%s.ppm", folder.c_str(), ++number, name); FILE* f = std::fopen(path, "wb"); std::fprintf(f, "P6 %d %d 255\n", gfx::kWidth, gfx::kHeight);
    for (int i = 0; i < gfx::kWidth * gfx::kHeight; ++i) { const unsigned c = gfx::Framebuffer()[i]; const uint8_t q[3] = {uint8_t((c >> 11) * 255 / 31), uint8_t((c >> 5 & 63) * 255 / 63), uint8_t((c & 31) * 255 / 31)}; std::fwrite(q, 1, 3, f); } std::fclose(f); std::printf("%s\n", path);
}
static void Key(int focus) { clock_us += 1000000; ui::Page* p = ui::TopPage(); p->focus = focus; p->Update(0.02f); p->Activate(focus); }

#include "mind_move.h"
namespace mind { Moved Adopt(const char*) { return Moved::kOther; } bool OwnTf() { return false; } }
namespace ctx { void DrawTest(bool cable, const char* computer, const char* app); void DrawChange(const char* app, const char* text); void DrawUse(int computer, const char* app, char what); }
int main(int argc, char** argv) {
    if (argc < 3 || !LoadFont(argv[1])) return 1;
    folder = argv[2]; if (argc > 3) i18n::current = i18n::Lang::kEn; setenv("TZ", "Asia/Shanghai", 1); tzset(); gfx::Init(); ctx::Init(&host);
    ctx::DrawTest(true, "MacBook Pro", "Claude Code"); ctx::Ask(); Shot("new-computer"); ui::Push(ctx::Page()); std::swap(ui::stack[0], ui::stack[1]); Key(0); Shot("allowed");
    ctx::DrawUse(0, "Claude Code", 'r'); now_unix += 700; ctx::DrawUse(0, "Codex", 'r'); ctx::DrawUse(0, "Codex", 'r'); now_unix += 900; ctx::DrawUse(0, "Claude Code", 'w'); ctx::PagesChanged();
    ctx::DrawTest(false, "Thinkpad", "Codex"); ctx::Ask(); Shot("without-cable"); Key(1); ui::toast.clear(); ctx::PagesChanged(); ui::Page* m = ui::TopPage();
    m->focus = 0; Shot("second-brain"); m->focus = 4; Shot("computers"); Key(3); Shot("one-computer"); ui::Pop(); Key(1); Shot("usb"); ui::Pop(); m->Update(0); Key(5); Shot("last-uses"); ui::Pop(); m->focus = m->FocusCount() - 1; Shot("more"); 
    ctx::DrawChange("Claude Code", "爸爸教我焊接时说：先看懂，再动手"); ctx::Ask(); Shot("change-by-a-program");
    ui::toast.clear(); ui::stack.clear(); ui::Push(mind::MovePage()); Shot("other-card"); for (int i = 0; i < 27; ++i) Key(i * 7 % 32); Shot("other-card-code"); for (int i = 27; i < 52; ++i) Key(i * 7 % 32); Shot("other-card-wrong");
}
