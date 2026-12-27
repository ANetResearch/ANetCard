#include "mind_keep.h"

#include <algorithm>
#include <cstring>
#include <strings.h>

namespace mind {

const char* KeepRules() {
    return "\nKEEP: 多年以后仍有用的事，每条一行，每行都以 KEEP: 开头，最多六条，格式为 类别 | 公开或私密 | 内容 | 理由。"
           "类别只用：事实、喜好、决定、人、项目、想法、经历、原话。"
           "内容用录音里说的语言写，录音是英文就写英文，不要翻译；人名、地名、品名照录音原样写。内容是一句脱离上下文也能看懂的话，写明是谁。"
           "录音里不一定有卡片主人：说话人没有标明是主人时，不要写成主人的事，按录音里的称呼写；听不出是谁的事就不写。"
           "同一件事只写一行。录音里先说后改的，只写最后的结论；取消了的不写，若改成了别的安排就写改成了什么。"
           "长期的习惯、分工、约定和每年要做的事也算有用的事。"
           "理由只写录音里说出来的原因，用原话的意思；没有说原因就留空，不要解释这条为什么值得记，也不要编造。"
           "家人、健康、钱、感情一律标私密。"
           "寒暄、天气、一次性的安排、还没有决定的打算、玩笑与气话、听不清的话、旁人的私事与秘密、密码与证件号码都不要写。没有值得记的就不写 KEEP 行。";
}

int ReadKeep(const char* answer, Memory* out, int capacity) {
    int count = 0;
    bool begun = false;                          // after the first KEEP the model often leaves the word out: such a line counts when it begins with a kind
    for (const char* line = answer; line && *line && count < capacity; line = std::strchr(line, '\n')) {
        while (*line == '\n' || *line == ' ' || *line == '-') ++line;
        const bool named = !strncasecmp(line, "KEEP", 4);
        if (!named && !begun) continue;
        begun = true;
        const char* p = line + (named ? 4 : 0);
        if (named) { if (*p == ':') ++p; else if (std::strncmp(p, "：", 3) == 0) p += 3; }
        const char* end = std::strchr(p, '\n');
        if (!end) end = p + std::strlen(p);
        Memory* m = &out[count];
        *m = {};
        char word[2][16] = {};
        for (int k = 0; k < 4 && p < end; ++k) {
            const char* bar = static_cast<const char*>(std::memchr(p, '|', end - p));
            const char* stop = bar && k < 3 ? bar : end;
            while (p < stop && *p == ' ') ++p;
            int n = static_cast<int>(stop - p);
            while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\r')) --n;
            char* to = k < 2 ? word[k] : k == 2 ? m->text : m->why;
            const int room = k < 2 ? 15 : k == 2 ? kMaxText : kMaxWhy;
            if (n > room) { n = room; while (n > 0 && (static_cast<uint8_t>(p[n]) & 0xC0) == 0x80) --n; }
            std::memcpy(to, p, n);
            to[n] = 0;
            p = stop < end ? stop + 1 : end;
        }
        if (!m->text[0] || !KindFrom(word[0], &m->kind)) continue;
        if (!SensFrom(word[1], &m->sens)) { if (!named) continue; m->sens = Sens::kPrivate; }      // when in doubt
        ++count;
    }
    return count;
}

}  // namespace mind
