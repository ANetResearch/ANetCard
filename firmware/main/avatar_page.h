// The card's own avatar: stored code, and the editor page (settings, 卡片头像).
#pragma once

#include "avatar.h"
#include "ui.h"

namespace avatar_page {

void Load();                       // from NVS, at start
const avatar::Code& Mine();
const char* MineText();            // text code, "a1-…"
void SetMine(const avatar::Code& code);   // saves (console, sync)
// A short description for the settings row ("派对帽 · 墨镜", or "默认").
void Describe(char* out, size_t size);
// Called after a change is saved (sync to the Mac and peers).
void SetOnChanged(void (*changed)());
ui::Page* Editor();
bool IsAvatarPage(const ui::Page* page);

}  // namespace avatar_page
