#include "app_button.h"
#include "matter_device.h"

#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_matter.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>

namespace app {

namespace {

constexpr const char *TAG = "app_button";
constexpr uint32_t kPollMs = 20;
constexpr int64_t kDebounceUs = 40000;          // 40 ms
constexpr int64_t kLongPressFactoryResetUs = 5000000; // 5 s
constexpr int64_t kMultiClickWindowUs = 1200000; // 1.2 s between clicks
constexpr int kCommissioningClickCount = 3;

void ButtonTaskEntry(void *arg)
{
    (void)arg;
    const gpio_num_t pin = static_cast<gpio_num_t>(CONFIG_SCD30_BUTTON_GPIO);

    gpio_config_t io_cfg = {};
    io_cfg.pin_bit_mask = 1ULL << pin;
    io_cfg.mode = GPIO_MODE_INPUT;
    io_cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    io_cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_cfg.intr_type = GPIO_INTR_DISABLE;
    gpio_config(&io_cfg);

    ESP_LOGI(TAG, "Button active on GPIO %d (hold 5 s = factory reset, 3x click = open commissioning window)",
             CONFIG_SCD30_BUTTON_GPIO);

    bool pressed = false;
    int64_t press_start_us = 0;
    bool long_press_triggered = false;
    int click_count = 0;
    int64_t last_release_us = 0;

    while (true) {
        const bool raw_pressed = (gpio_get_level(pin) == 0);
        const int64_t now_us = esp_timer_get_time();

        if (raw_pressed && !pressed) {
            pressed = true;
            press_start_us = now_us;
            long_press_triggered = false;
        } else if (raw_pressed && pressed) {
            if (!long_press_triggered && (now_us - press_start_us) >= kLongPressFactoryResetUs) {
                long_press_triggered = true;
                ESP_LOGW(TAG, "Long press (5 s) detected — performing Matter factory reset!");
                esp_matter::factory_reset();
            }
        } else if (!raw_pressed && pressed) {
            pressed = false;
            const int64_t held_us = now_us - press_start_us;
            if (!long_press_triggered && held_us >= kDebounceUs) {
                ++click_count;
                last_release_us = now_us;
                if (click_count >= kCommissioningClickCount) {
                    click_count = 0;
                    ESP_LOGI(TAG, "Triple-click detected — opening commissioning window");
                    MatterDevice::Instance().OpenCommissioningWindow();
                }
            }
        }

        if (click_count > 0 && !pressed && (now_us - last_release_us) > kMultiClickWindowUs) {
            click_count = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
}

} // namespace

esp_err_t StartButtonTask()
{
#if CONFIG_SCD30_BUTTON_GPIO < 0
    ESP_LOGI(TAG, "Button disabled (CONFIG_SCD30_BUTTON_GPIO < 0)");
    return ESP_OK;
#else
    BaseType_t ok = xTaskCreate(ButtonTaskEntry, "app_button", 3072, nullptr, 3, nullptr);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
#endif
}

} // namespace app
