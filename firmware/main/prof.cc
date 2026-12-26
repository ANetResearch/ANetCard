#include "sdkconfig.h"
#if CONFIG_IDF_TARGET_ESP32S3
// TEMPORARY: where the time goes
#include <driver/gptimer.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_ipc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstdio>
#include <cstring>
#include <xtensa_context.h>
extern "C" void* volatile pxCurrentTCBs[2];
static uint16_t *text, *iram; static uint32_t other, all; static gptimer_handle_t t; static void* tasks[12]; static uint32_t count[12];
static bool IRAM_ATTR hit(gptimer_handle_t h, const gptimer_alarm_event_data_t* e, void* x) {
    void* tcb = pxCurrentTCBs[xPortGetCoreID()]; uint32_t pc = (*(XtExcFrame**)tcb)->pc; ++all;
    for (int i = 0; i < 12; ++i) { if (!tasks[i]) tasks[i] = tcb; if (tasks[i] == tcb) { ++count[i]; break; } }
    if (pc - 0x42000000 < 0x400000) ++text[(pc - 0x42000000) >> 4]; else if (pc - 0x40370000 < 0x20000) ++iram[(pc - 0x40370000) >> 4]; else ++other;
    return false;
}
static void begin(void* x) {
    text = (uint16_t*)heap_caps_calloc(0x40000, 2, MALLOC_CAP_SPIRAM); iram = (uint16_t*)heap_caps_calloc(0x2000, 2, MALLOC_CAP_SPIRAM);
    gptimer_config_t c = {}; c.clk_src = GPTIMER_CLK_SRC_DEFAULT; c.direction = GPTIMER_COUNT_UP; c.resolution_hz = 1000000; gptimer_new_timer(&c, &t);
    gptimer_event_callbacks_t cb = {}; cb.on_alarm = hit; gptimer_register_event_callbacks(t, &cb, nullptr); gptimer_enable(t);
    gptimer_alarm_config_t a = {}; a.alarm_count = 197; a.flags.auto_reload_on_alarm = true; gptimer_set_alarm_action(t, &a);
}
void ProfStart(int core) {
    static int at = -1; if (at < 0) { esp_ipc_call_blocking(core, begin, nullptr); at = core; }
    memset(text, 0, 0x80000); memset(iram, 0, 0x4000); other = all = 0; memset(tasks, 0, sizeof tasks); memset(count, 0, sizeof count); gptimer_start(t);
}
void ProfShow() {
    gptimer_stop(t); printf("P all %lu\nP other %lu\n", all, other);
    for (int i = 0; i < 12 && tasks[i]; ++i) printf("T %s %lu\n", pcTaskGetName((TaskHandle_t)tasks[i]), count[i]);
    for (int i = 0; i < 0x40000; ++i) if (text[i] > 3) printf("P %x %u\n", 0x42000000 + i * 16, text[i]);
    for (int i = 0; i < 0x2000; ++i) if (iram[i] > 3) printf("P %x %u\n", 0x40370000 + i * 16, iram[i]);
    printf("P end 0\n");
}

#endif
