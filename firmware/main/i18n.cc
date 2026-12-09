// Interface language; see i18n.h.
#include "i18n.h"

#include <cstdio>

#include <nvs.h>

namespace i18n {

namespace {
constexpr char kNamespace[] = "i18n";
constexpr char kKey[] = "lang";
}  // namespace

Lang current = Lang::kEn;

void Init() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v = 0;
    if (nvs_get_u8(h, kKey, &v) == ESP_OK && v <= static_cast<uint8_t>(Lang::kZh)) current = static_cast<Lang>(v);
    nvs_close(h);
    std::printf("HC i18n lang=%s\n", current == Lang::kZh ? "zh" : "en");
}

void Set(Lang lang) {
    current = lang;
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, kKey, static_cast<uint8_t>(lang));
    nvs_commit(h);
    nvs_close(h);
}

const char* Name(Lang lang) { return lang == Lang::kZh ? "中文" : "English"; }

}  // namespace i18n
