// ANet Card Firmware: the product shell (lock screen, voice, capture, inbox)
// with the hardware check reachable from Settings.
#include <cstdio>

#include <esp_app_desc.h>
#include <esp_log.h>
#include <esp_ota_ops.h>
#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "app.h"
#include "bootanim.h"
#include "card.h"
#include "console.h"
#include "gfx.h"
#include "hw.h"

namespace {

constexpr char kTag[] = "anetcard";

void Report(const char* step, esp_err_t result) {
    std::printf("HC init step=%s result=%s\n", step, esp_err_to_name(result));
}

}  // namespace

extern "C" void app_main(void) {
    const esp_app_desc_t* app = esp_app_get_description();
    ESP_LOGI(kTag, "ANet Card Firmware %s, ESP-IDF %s", app->version, app->idf_ver);

    // sdspi reconfigures its CS pin on every mount; the GPIO driver reports
    // that as a conflict although it is expected.
    esp_log_level_set("gpio", ESP_LOG_ERROR);
    esp_err_t result = hw::BoardInit();
    Report("board", result);
    if (result != ESP_OK) {
        ESP_LOGE(kTag, "board safe state failed; display and motor stay disabled");
        while (true) vTaskDelay(portMAX_DELAY);
    }
    Report("framebuffer", gfx::Init());
    Report("display", hw::DisplayInit());
    Report("input", hw::InputInit());
    // The boot animation plays on its own task while the remaining modules
    // initialise; app::Run waits for it before the first page is drawn.
    Report("nvs", hw::NvsInit());
    std::printf("HC init step=bootanim started=%d count=%d selected=%d\n", bootanim::StartBoot(), bootanim::Count(),
                bootanim::Selected());
    Report("leds", hw::LedsInit());
    Report("console", console::Start());
    // Wi-Fi initialisation calibrates the radio for tens of milliseconds with
    // the CPU held; it waits until the animation has finished.
    const bool animated = bootanim::WaitBoot();
    Report("wifi", hw::NetInit());
#if CONFIG_ANETCARD_HEALTH_CHECK
    // The health check image is installed over USB only; it confirms itself so
    // that a rollback never brings back an image the user replaced.
    esp_ota_mark_app_valid_cancel_rollback();
    app::Run(animated);
#else
    card::Run(animated);
#endif
}
