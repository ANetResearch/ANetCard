// A small retained UI runtime in the spirit of lilt (github.com/chhongzh/lilt):
//   - everything that moves is driven by damped springs (SwiftUI response/damping);
//   - press gives feedback, release triggers;
//   - one global focus cursor that stretches toward its target and settles;
//   - pages push in from the right, the page below recedes by a third;
//   - Back peeks the page out on press and closes it on release;
//   - slow actions run off the UI task with loading dots, then a check or a cross.
#pragma once

#include <cstdint>

#include <esp_err.h>

#include "gfx.h"
#include "hw.h"

namespace ui {

using gfx::Rect;

struct Spring {
    float value = 0.0f;
    float velocity = 0.0f;
    float target = 0.0f;
    void Snap(float v) {
        value = target = v;
        velocity = 0.0f;
    }
    // Advances by dt seconds; returns true while still moving.
    bool Step(float dt, float response, float damping);
};

// Spring presets (response seconds, damping ratio).
struct Motion {
    float response;
    float damping;
};
constexpr Motion kSnappy{0.16f, 0.82f};
constexpr Motion kSmooth{0.30f, 1.00f};
constexpr Motion kBouncy{0.32f, 0.62f};
constexpr Motion kPage{0.34f, 0.92f};

enum class JobState { kIdle, kRunning, kSucceeded, kFailed };

class Page {
public:
    virtual ~Page() = default;
    virtual const char* Name() const = 0;
    virtual void Enter() {}
    virtual void Leave() {}
    // Popped off the stack (after Leave). Pages free what they only need while open;
    // Leave alone is not enough, since a covered page is still drawn during slides.
    virtual void Removed() {}
    // Per-frame logic. Return true when the page content changed.
    virtual bool Update(float dt) { return false; }
    // Draws in page coordinates; the runtime applies slide and scroll offsets.
    virtual void Draw() = 0;
    // Drawn after the cursor: images and colour elements that must not invert.
    virtual void DrawOverlay() {}
    virtual int FocusCount() const { return 0; }
    virtual Rect FocusRect(int index) const { return {}; }
    virtual int FocusRadius(int index) const { return 10; }
    virtual void Activate(int index) {}
    // Raw key access before navigation. Return true to consume the event.
    virtual bool HandleKey(const hw::KeyEvent& event) { return false; }
    // Back is allowed unless the page is busy with an uninterruptible action.
    virtual bool CanGoBack() const { return true; }
    virtual int ContentWidth() const { return gfx::kWidth; }
    // Hides the cursor, e.g. during a full-screen colour test.
    virtual bool CursorVisible() const { return true; }
    // Modal pages (dialogs) rise from the bottom over the dimmed page below.
    virtual bool Modal() const { return false; }
    // Opens and closes through black (fade out, then in) instead of sliding
    // over the page below: for full-screen states such as the voice page.
    virtual bool FadeTransition() const { return false; }
    // Colour behind the page. Product pages use pure black, matching the sprites.
    virtual gfx::Color Background() const { return gfx::kCarbon; }
    // Milliseconds without input before the screen turns off; 0 keeps it on.
    virtual uint32_t IdleTimeoutMs() const { return 120000; }
    // When only part of the page changed, its screen rectangle: the runtime
    // then sends just that part to the panel. Return false for a full flush.
    virtual bool PartialDirty(Rect* rect) const { return false; }

    int focus = 0;
    float saved_scroll = 0.0f;  // owned by the runtime
};

// Runtime control (UI task only, except where noted).
void Push(Page* page, bool animate = true);
void Pop(bool animate = true);
Page* TopPage();
void PopToRoot();
int Depth();
// Whether a page is anywhere in the stack.
bool Contains(const Page* page);
void SetFocus(Page* page, int index);
void Toast(const char* text, bool failure = false);
void RequestFullRedraw();
void Bump(int dx, int dy);

// Background jobs: one at a time, on a dedicated task.
using JobFn = esp_err_t (*)(void* context);
bool StartJob(JobFn fn, void* context, int focus_index, Page* owner = nullptr);
Page* JobOwner();
JobState Job();
int JobFocus();
uint32_t JobElapsedMs();
esp_err_t JobResult();
void JobAcknowledge();
bool CancelRequested();
void RequestCancel();

// Commands posted from other tasks (serial console). Thread safe.
using CommandHandler = void (*)(const char* command);
void SetCommandHandler(CommandHandler handler);
bool OnTask();                             // the caller is the task of the screen
void PostCommand(const char* command);

// Overlay drawn above every page and the toast (the island). update returns
// true when it changed, with the changed screen rectangle in *dirty.
struct Overlay {
    bool (*update)(float dt, Rect* dirty);
    void (*draw)();
};
void SetOverlay(const Overlay* overlay);
// Something lies over the page: a toast, or an overlay that moves. For a page that sends its pictures to the panel by itself.
bool Above();
// The page has sent a picture to the panel by itself: what the panel shows is no longer what the runtime sent.
void PanelTaken();

// Power integration; the hooks run on the UI task.
struct PowerHooks {
    // Every loop iteration. Returns false while the screen is off: the loop
    // then sleeps until Wake() instead of rendering.
    bool (*tick)(int64_t now_us);
    // Every key event first; return true to consume it.
    bool (*key)(const hw::KeyEvent& event);
    // After the first frame has been sent following a wake.
    void (*frame_shown)();
};
void SetPowerHooks(const PowerHooks* hooks);
// Wakes the UI task from its wait (thread safe; not from an ISR).
void Wake();
// Prints the framebuffer as base64 RGB565 rows ("HC shot ..."); UI task only.
void DumpFrame();
// "home > messages > conversation" (diagnostics; any task).
void DescribeStack(char* out, size_t size);

// Frame statistics for the display test.
struct FrameStats {
    uint32_t frames;
    uint32_t flushed_pixels;
    uint32_t last_flush_us;
};
FrameStats Stats();

// Priority of the frame loop's task (see Run).
constexpr int kTaskPriority = 5;

// Runs the frame loop with root at the bottom of the stack and, optionally,
// first shown above it without animation. Never returns.
void Run(Page* root, Page* first = nullptr);

// Shared drawing helpers in the ANet bento style.
constexpr int kMargin = 8;
constexpr int kGap = 6;
constexpr int kTileRadius = 12;
// Rounded glass: measured with the corner gauge and stored in NVS.
int ScreenCornerRadius();
void SetScreenCornerRadius(int radius);
// Tiles touching a screen corner use a concentric radius so they stay whole.
int TileRadius(const Rect& page_rect, int base = kTileRadius);

void DrawTile(const Rect& r, gfx::Color fill = gfx::kGray900, int radius = kTileRadius);
// A lilt-style button tile: label and optional icon, with job feedback.
void DrawButton(const Rect& r, const char* label, const uint8_t* icon, int focus_index, const Page* page);
void DrawLoadingDots(int cx, int cy, gfx::Color color);
void DrawHeader(const char* title, const char* right = nullptr);

}  // namespace ui
