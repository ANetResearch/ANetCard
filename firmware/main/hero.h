// The interface's large words, in both languages. tools/gen_assets.py draws
// every Chinese character of the string literals in this file into the large
// bold faces (kFontBig; the kActionWords and kVoiceWords lines also into kFontHero). English
// display words are in capitals: kFontHero is Inter Black Italic, the brand
// tagline's face.
#pragma once

#include "i18n.h"

namespace hero {

struct Word {
    const char* en;
    const char* zh;
};
inline const char* Pick(const Word& w) { return i18n::Zh() ? w.zh : w.en; }

// Home functions, in the order of card.cc's Action (display face).
constexpr Word kActionWords[] = {{"MESSAGES", "消息"}, {"RECORD", "记录"}, {"FRIENDS", "好友"}, {"TO-DO", "待办"}, {"ASK", "随口问"}, {"TODAY", "今日"}, {"NETWORK", "网络"}, {"SETTINGS", "设置"}, {"ALARM", "闹钟"}, {"MEMORY", "记忆"}, {"GAMES", "游戏"}, {"CARTRIDGES", "卡带"}};
inline const char* Action(int i) { return Pick(kActionWords[i]); }

// The voice page's states (display face, like the home functions).
enum class VoiceWord { kListening, kThinking, kAnswering, kNoSpeech, kNoAnswer };
constexpr Word kVoiceWords[] = {{"LISTENING", "在听"}, {"THINKING", "思考中"}, {"ANSWERING", "回答中"}, {"NO SPEECH", "未听到"}, {"NO ANSWER", "未能回答"}};
inline const char* Voice(VoiceWord w) { return Pick(kVoiceWords[static_cast<int>(w)]); }

// Lock screen signals and status words.
inline const char* Unread() { return T("Unread", "未读"); }
inline const char* Todo() { return T("To-do", "待办"); }
inline const char* Reply() { return T("Awaiting reply", "待回复"); }
inline const char* Results() { return T("New results", "新结果"); }
inline const char* Reminder() { return T("Reminder", "提醒"); }
inline const char* Cloud() { return T("Processing", "整理中"); }
inline const char* Update() { return T("Update", "更新"); }
inline const char* Recording() { return T("Recording", "记录中"); }
inline const char* Offline() { return T("Offline", "离线"); }
inline const char* Battery() { return T("Low battery", "电量低"); }
inline const char* Ready() { return T("Ready", "就绪"); }
inline const char* Thinking() { return T("Thinking", "思考中"); }
inline const char* Listening() { return T("Listening", "在听"); }
inline const char* Speaking() { return T("Answering", "回答中"); }
inline const char* Working() { return T("Working", "处理中"); }
inline const char* Waiting() { return T("Needs reply", "等你回复"); }

// Friends.
inline const char* AddFriend() { return T("Add friend", "添加好友"); }
inline const char* Tap() { return T("Tap", "碰一碰"); }
inline const char* Code() { return T("Code", "配对码"); }
inline const char* NoFriends() { return T("No friends yet", "还没有好友"); }
inline const char* NoMessages() { return T("No messages", "还没有消息"); }

// Weekdays for the date line.
constexpr Word kWeekdays[] = {{"Sun", "周日"}, {"Mon", "周一"}, {"Tue", "周二"}, {"Wed", "周三"}, {"Thu", "周四"}, {"Fri", "周五"}, {"Sat", "周六"}};
constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

}  // namespace hero
