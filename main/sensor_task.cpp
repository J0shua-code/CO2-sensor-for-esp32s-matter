#include "sensor_task.h"
#include "matter_device.h"
#include "scd30_driver.h"

#include <cmath>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sdkconfig.h>

namespace app {

namespace {

constexpr const char *TAG = "sensor_task";
constexpr uint32_t kTaskStackSize = 4096;
constexpr UBaseType_t kTaskPriority = 4;

// Deadband thresholds to avoid noisy Matter subscription traffic
constexpr float kCo2DeadbandPpm = 10.0f;
constexpr float kTempDeadbandC = 0.10f;
constexpr float kHumidityDeadbandRh = 0.50f;

constexpr int kMaxConsecutiveFailuresBeforeNull = 5;
constexpr int kReinitThreshold = 3;

Scd30Config BuildDriverConfig()
{
    Scd30Config cfg;
    cfg.i2c_port = static_cast<i2c_port_num_t>(CONFIG_SCD30_I2C_PORT);
    cfg.sda_gpio = CONFIG_SCD30_I2C_SDA_GPIO;
    cfg.scl_gpio = CONFIG_SCD30_I2C_SCL_GPIO;
    cfg.i2c_freq_hz = static_cast<uint32_t>(CONFIG_SCD30_I2C_FREQ_HZ);
    cfg.measurement_interval_sec = static_cast<uint16_t>(CONFIG_SCD30_MEASUREMENT_INTERVAL_SEC);
#ifdef CONFIG_SCD30_ENABLE_ASC
    cfg.enable_asc = true;
#else
    cfg.enable_asc = false;
#endif
    cfg.temp_offset_centi_c = static_cast<uint16_t>(CONFIG_SCD30_TEMP_OFFSET_CENTI_C);
    cfg.altitude_meters = static_cast<uint16_t>(CONFIG_SCD30_ALTITUDE_METERS);
#ifdef CONFIG_SCD30_USE_MOCK_DATA
    cfg.mock_mode = true;
#else
    cfg.mock_mode = false;
#endif
    return cfg;
}

void SensorTaskEntry(void *arg)
{
    (void)arg;
    Scd30Driver scd30;
    const Scd30Config cfg = BuildDriverConfig();

    // Give Matter stack a moment to finish initializing clusters
    vTaskDelay(pdMS_TO_TICKS(1500));

    while (scd30.Init(cfg) != ESP_OK) {
        ESP_LOGW(TAG, "Retrying SCD30 initialization in 5 s...");
        vTaskDelay(pdMS_TO_TICKS(5000));
    }

    bool has_published = false;
    Scd30Reading last_published{};
    int64_t last_publish_us = 0;
    int consecutive_failures = 0;
    bool marked_unavailable = false;

    const int64_t heartbeat_us = static_cast<int64_t>(CONFIG_SCD30_REPORT_HEARTBEAT_SEC) * 1000000LL;

    while (true) {
        bool ready = false;
        esp_err_t err = scd30.IsDataReady(ready);

        if (err != ESP_OK) {
            ++consecutive_failures;
            ESP_LOGW(TAG, "IsDataReady failed (%d/%d): %s",
                     consecutive_failures, kMaxConsecutiveFailuresBeforeNull, esp_err_to_name(err));
        } else if (ready) {
            Scd30Reading reading{};
            err = scd30.ReadMeasurement(reading);
            if (err == ESP_OK) {
                consecutive_failures = 0;
                marked_unavailable = false;

                const int64_t now_us = esp_timer_get_time();
                const bool heartbeat_due = !has_published || ((now_us - last_publish_us) >= heartbeat_us);
                const bool co2_changed = !has_published || (std::fabs(reading.co2_ppm - last_published.co2_ppm) >= kCo2DeadbandPpm);
                const bool temp_changed = !has_published || (std::fabs(reading.temperature_c - last_published.temperature_c) >= kTempDeadbandC);
                const bool rh_changed = !has_published || (std::fabs(reading.humidity_rh - last_published.humidity_rh) >= kHumidityDeadbandRh);

                if (heartbeat_due || co2_changed || temp_changed || rh_changed) {
                    ESP_LOGI(TAG, "SCD30: CO2=%.1f ppm | Temp=%.2f C | RH=%.2f %%",
                             reading.co2_ppm, reading.temperature_c, reading.humidity_rh);
                    MatterDevice::Instance().UpdateMeasurements(reading.co2_ppm,
                                                                reading.temperature_c,
                                                                reading.humidity_rh);
                    last_published = reading;
                    last_publish_us = now_us;
                    has_published = true;
                }
            } else if (err != ESP_ERR_INVALID_STATE) {
                ++consecutive_failures;
                ESP_LOGW(TAG, "ReadMeasurement failed (%d/%d): %s",
                         consecutive_failures, kMaxConsecutiveFailuresBeforeNull, esp_err_to_name(err));
            }
        }

        if (consecutive_failures > 0 && (consecutive_failures % kReinitThreshold) == 0) {
            ESP_LOGW(TAG, "Attempting SCD30 recovery...");
            scd30.Init(cfg);
        }

        if (consecutive_failures >= kMaxConsecutiveFailuresBeforeNull && !marked_unavailable) {
            ESP_LOGE(TAG, "SCD30 unavailable after %d failures; reporting null measurements", consecutive_failures);
            MatterDevice::Instance().ClearMeasurements();
            marked_unavailable = true;
            has_published = false;
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

} // namespace

esp_err_t StartSensorTask()
{
    BaseType_t ok = xTaskCreate(SensorTaskEntry, "scd30_sensor", kTaskStackSize, nullptr, kTaskPriority, nullptr);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

} // namespace app
