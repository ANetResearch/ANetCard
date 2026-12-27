#include "mind_keep.h"

#include <algorithm>
#include <cstring>
#include <strings.h>

namespace mind {

const char* KeepRules() {
    return "\nKEEP: 多年以后仍有用的、关于卡片主人的事，每条一行，最多六条，格式为 类别 | 公开或私密 | 内容 | 理由。"
           "类别只用：事实、喜好、决定、人、项目、想法、经历、原话。内容写成脱离上下文也能看懂的一句话，写明是谁；"
           "决定与想法要在理由里写出当时为什么这样想，录音里没有说理由就留空，不要编造。家人、健康、钱、感情一律标私密。"
           "寒暄、天气、一次性的安排、听不清的话、别人的秘密、密码与证件号码都不要写。没有值得记的就不写 KEEP 行。";
}

int ReadKeep(const char* answer, Memory* out, int capacity) {
    int count = 0;
    for (const char* line = answer; line && *line && count < capacity; line = std::strchr(line, '\n')) {
        while (*line == '\n' || *line == ' ' || *line == '-') ++line;
        if (strncasecmp(line, "KEEP", 4)) continue;
        const char* p = line + 4;
        if (*p == ':') ++p; else if (std::strncmp(p, "：", 3) == 0) p += 3;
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
        if (!SensFrom(word[1], &m->sens)) m->sens = Sens::kPrivate;        // when in doubt
        ++count;
    }
    return count;
}

}  // namespace mind
