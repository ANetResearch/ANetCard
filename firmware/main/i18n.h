// Interface language. English is the default; Chinese is chosen in
// Settings > Language and kept in NVS. Every user-visible string is written
// as T("English", "中文"): both literals stay in flash and the choice is made
// when the string is used, so a change applies from the next frame.
//
// Not translated: console and log output ("HC ..."), protocol fields, NVS
// keys, prompts and phrases sent to models, and text the user wrote.
#pragma once

#include <cstdint>

namespace i18n {

enum class Lang : uint8_t { kEn = 0, kZh = 1 };

extern Lang current;

// Reads the saved language (call once at boot, after NVS is initialised).
void Init();
inline Lang Get() { return current; }
inline bool Zh() { return current == Lang::kZh; }
// Applies and saves the language.
void Set(Lang lang);
// The language's own name ("English", "中文").
const char* Name(Lang lang);

}  // namespace i18n

// The interface string for the current language.
inline const char* T(const char* en, const char* zh) { return i18n::Zh() ? zh : en; }
