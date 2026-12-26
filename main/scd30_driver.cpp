#include "scd30_driver.h"

#include <cmath>
#include <cstring>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace app {

namespace {

constexpr const char *TAG = "scd30";
constexpr uint16_t kScd30I2cAddr = 0x61;

// Sensirion SCD30 I2C command set
constexpr uint16_t kCmdTriggerContinuousMeasurement = 0x0010;
constexpr uint16_t kCmdStopContinuousMeasurement = 0x0104;
constexpr uint16_t kCmdSetMeasurementInterval = 0x4600;
constexpr uint16_t kCmdGetDataReadyStatus = 0x0202;
constexpr uint16_t kCmdReadMeasurement = 0x0300;
constexpr uint16_t kCmdSetAutoSelfCalibration = 0x5306;
constexpr uint16_t kCmdSetTemperatureOffset = 0x5403;
constexpr uint16_t kCmdSetAltitudeCompensation = 0x5102;
constexpr uint16_t kCmdReadFirmwareVersion = 0xD100;
constexpr uint16_t kCmdSoftReset = 0xD304;

// SCD30 supports up to 150 ms clock stretching; keep transfer timeout generous
constexpr uint32_t kScd30SclWaitUs = 100000;
constexpr int kI2cTransferTimeoutMs = 250;

float DecodeBigEndianFloat(uint16_t msw, uint16_t lsw)
{
    uint32_t raw = (static_cast<uint32_t>(msw) << 16) | static_cast<uint32_t>(lsw);
    float value = 0.0f;
    std::memcpy(&value, &raw, sizeof(value));
    return value;
}

} // namespace

Scd30Driver::~Scd30Driver()
{
    if (m_dev != nullptr) {
        i2c_master_bus_rm_device(m_dev);
        m_dev = nullptr;
    }
    if (m_bus != nullptr) {
        i2c_del_master_bus(m_bus);
        m_bus = nullptr;
    }
}

uint8_t Scd30Driver::ComputeCrc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80) {
                crc = static_cast<uint8_t>((crc << 1) ^ 0x31);
            } else {
                crc = static_cast<uint8_t>(crc << 1);
            }
        }
    }
    return crc;
}

esp_err_t Scd30Driver::WriteCommand(uint16_t cmd)
{
    uint8_t buf[2] = {
        static_cast<uint8_t>(cmd >> 8),
        static_cast<uint8_t>(cmd & 0xFF),
    };
    return i2c_master_transmit(m_dev, buf, sizeof(buf), kI2cTransferTimeoutMs);
}

esp_err_t Scd30Driver::WriteCommandWithArg(uint16_t cmd, uint16_t arg)
{
    uint8_t buf[5];
    buf[0] = static_cast<uint8_t>(cmd >> 8);
    buf[1] = static_cast<uint8_t>(cmd & 0xFF);
    buf[2] = static_cast<uint8_t>(arg >> 8);
    buf[3] = static_cast<uint8_t>(arg & 0xFF);
    buf[4] = ComputeCrc8(&buf[2], 2);
    return i2c_master_transmit(m_dev, buf, sizeof(buf), kI2cTransferTimeoutMs);
}

esp_err_t Scd30Driver::ReadWords(uint16_t *words, size_t word_count)
{
    if (words == nullptr || word_count == 0 || word_count > 6) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buf[6 * 3];
    const size_t byte_len = word_count * 3;
    esp_err_t err = i2c_master_receive(m_dev, buf, byte_len, kI2cTransferTimeoutMs);
    if (err != ESP_OK) {
        return err;
    }

    for (size_t i = 0; i < word_count; ++i) {
        const uint8_t *p = &buf[i * 3];
        const uint8_t expected_crc = ComputeCrc8(p, 2);
        if (expected_crc != p[2]) {
            ESP_LOGW(TAG, "CRC mismatch on word %u: expected 0x%02X, got 0x%02X",
                     static_cast<unsigned>(i), expected_crc, p[2]);
            return ESP_ERR_INVALID_CRC;
        }
        words[i] = (static_cast<uint16_t>(p[0]) << 8) | p[1];
    }

    return ESP_OK;
}

esp_err_t Scd30Driver::ExecuteReadCommand(uint16_t cmd, uint16_t *words, size_t word_count, uint32_t delay_ms)
{
    esp_err_t err = WriteCommand(cmd);
    if (err != ESP_OK) {
        return err;
    }
    // SCD30 datasheet requires >= 3 ms delay and separate read transaction (no repeated START)
    if (delay_ms > 0) {
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
    return ReadWords(words, word_count);
}

esp_err_t Scd30Driver::Init(const Scd30Config &cfg)
{
    m_cfg = cfg;
    m_initialized = false;

    if (m_cfg.mock_mode) {
        ESP_LOGW(TAG, "Initialized in SIMULATED/MOCK mode (no physical SCD30 I2C used)");
        m_mock_last_ready_us = 0;
        m_initialized = true;
        return ESP_OK;
    }

    if (m_bus == nullptr) {
        i2c_master_bus_config_t bus_cfg = {};
        bus_cfg.i2c_port = m_cfg.i2c_port;
        bus_cfg.sda_io_num = static_cast<gpio_num_t>(m_cfg.sda_gpio);
        bus_cfg.scl_io_num = static_cast<gpio_num_t>(m_cfg.scl_gpio);
        bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
        bus_cfg.glitch_ignore_cnt = 7;
        bus_cfg.flags.enable_internal_pullup = true;

        esp_err_t err = i2c_new_master_bus(&bus_cfg, &m_bus);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
            return err;
        }
    }

    if (m_dev == nullptr) {
        i2c_device_config_t dev_cfg = {};
        dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        dev_cfg.device_address = kScd30I2cAddr;
        dev_cfg.scl_speed_hz = m_cfg.i2c_freq_hz;
        dev_cfg.scl_wait_us = kScd30SclWaitUs;

        esp_err_t err = i2c_master_bus_add_device(m_bus, &dev_cfg, &m_dev);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "i2c_master_bus_add_device failed: %s", esp_err_to_name(err));
            return err;
        }
    }

    // Allow SCD30 power-up time before probing
    vTaskDelay(pdMS_TO_TICKS(100));

    uint8_t fw_major = 0;
    uint8_t fw_minor = 0;
    esp_err_t err = ReadFirmwareVersion(fw_major, fw_minor);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to communicate with SCD30 at 0x%02X (SDA=%d, SCL=%d): %s",
                 kScd30I2cAddr, m_cfg.sda_gpio, m_cfg.scl_gpio, esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "SCD30 detected! Firmware version: %u.%u (SDA=%d, SCL=%d, %lu Hz)",
             fw_major, fw_minor, m_cfg.sda_gpio, m_cfg.scl_gpio,
             static_cast<unsigned long>(m_cfg.i2c_freq_hz));

    // Configure measurement interval (2..1800 s)
    uint16_t interval = m_cfg.measurement_interval_sec;
    if (interval < 2) {
        interval = 2;
    } else if (interval > 1800) {
        interval = 1800;
    }
    err = WriteCommandWithArg(kCmdSetMeasurementInterval, interval);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to set measurement interval (%u s): %s", interval, esp_err_to_name(err));
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    // Configure Automatic Self-Calibration (ASC)
    err = WriteCommandWithArg(kCmdSetAutoSelfCalibration, m_cfg.enable_asc ? 1 : 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to configure ASC (%d): %s", m_cfg.enable_asc ? 1 : 0, esp_err_to_name(err));
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    // Configure temperature offset (in 0.01 C ticks)
    err = WriteCommandWithArg(kCmdSetTemperatureOffset, m_cfg.temp_offset_centi_c);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to set temp offset (%u): %s", m_cfg.temp_offset_centi_c, esp_err_to_name(err));
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    // Optional altitude compensation
    if (m_cfg.altitude_meters > 0) {
        err = WriteCommandWithArg(kCmdSetAltitudeCompensation, m_cfg.altitude_meters);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to set altitude (%u m): %s", m_cfg.altitude_meters, esp_err_to_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    m_initialized = true;
    return StartContinuousMeasurement(0);
}

esp_err_t Scd30Driver::ReadFirmwareVersion(uint8_t &major, uint8_t &minor)
{
    if (m_cfg.mock_mode) {
        major = 3;
        minor = 66;
        return ESP_OK;
    }
    uint16_t raw = 0;
    esp_err_t err = ExecuteReadCommand(kCmdReadFirmwareVersion, &raw, 1, 5);
    if (err != ESP_OK) {
        return err;
    }
    major = static_cast<uint8_t>((raw >> 8) & 0xFF);
    minor = static_cast<uint8_t>(raw & 0xFF);
    return ESP_OK;
}

esp_err_t Scd30Driver::SoftReset()
{
    if (m_cfg.mock_mode) {
        return ESP_OK;
    }
    esp_err_t err = WriteCommand(kCmdSoftReset);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
    return err;
}

esp_err_t Scd30Driver::StartContinuousMeasurement(uint16_t ambient_pressure_mbar)
{
    if (m_cfg.mock_mode) {
        return ESP_OK;
    }
    if (ambient_pressure_mbar != 0 && (ambient_pressure_mbar < 700 || ambient_pressure_mbar > 1400)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = WriteCommandWithArg(kCmdTriggerContinuousMeasurement, ambient_pressure_mbar);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Started continuous measurement (interval=%u s, ASC=%s)",
                 m_cfg.measurement_interval_sec, m_cfg.enable_asc ? "on" : "off");
    }
    return err;
}

esp_err_t Scd30Driver::StopContinuousMeasurement()
{
    if (m_cfg.mock_mode) {
        return ESP_OK;
    }
    return WriteCommand(kCmdStopContinuousMeasurement);
}

esp_err_t Scd30Driver::IsDataReady(bool &ready)
{
    ready = false;
    if (!m_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (m_cfg.mock_mode) {
        const int64_t now_us = esp_timer_get_time();
        const int64_t period_us = static_cast<int64_t>(m_cfg.measurement_interval_sec) * 1000000LL;
        if (m_mock_last_ready_us == 0 || (now_us - m_mock_last_ready_us) >= period_us) {
            m_mock_last_ready_us = now_us;
            ready = true;
        }
        return ESP_OK;
    }

    uint16_t status = 0;
    esp_err_t err = ExecuteReadCommand(kCmdGetDataReadyStatus, &status, 1, 5);
    if (err != ESP_OK) {
        return err;
    }
    ready = (status == 1);
    return ESP_OK;
}

esp_err_t Scd30Driver::ReadMeasurement(Scd30Reading &out)
{
    if (!m_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (m_cfg.mock_mode) {
        constexpr float kMockBaseCo2Ppm = 620.0f;
        constexpr float kMockBaseTempC = 23.4f;
        constexpr float kMockBaseRhPct = 48.0f;

        m_mock_phase += 0.25f;
        out.co2_ppm = kMockBaseCo2Ppm + 250.0f * std::sin(m_mock_phase);
        out.temperature_c = kMockBaseTempC + 1.2f * std::sin(m_mock_phase * 0.7f);
        out.humidity_rh = kMockBaseRhPct + 5.0f * std::cos(m_mock_phase * 0.5f);
        return ESP_OK;
    }

    uint16_t words[6] = {};
    esp_err_t err = ExecuteReadCommand(kCmdReadMeasurement, words, 6, 5);
    if (err != ESP_OK) {
        return err;
    }

    const float co2 = DecodeBigEndianFloat(words[0], words[1]);
    const float temp = DecodeBigEndianFloat(words[2], words[3]);
    const float rh = DecodeBigEndianFloat(words[4], words[5]);

    if (!std::isfinite(co2) || !std::isfinite(temp) || !std::isfinite(rh)) {
        ESP_LOGW(TAG, "Discarding non-finite SCD30 reading");
        return ESP_ERR_INVALID_RESPONSE;
    }

    // SCD30 can output 0.0 ppm on the very first sample right after boot before NDIR stabilizes
    if (co2 <= 0.0f) {
        ESP_LOGW(TAG, "Discarding unstabilized SCD30 sample (CO2=%.1f ppm)", co2);
        return ESP_ERR_INVALID_STATE;
    }

    out.co2_ppm = co2;
    out.temperature_c = temp;
    out.humidity_rh = rh;
    return ESP_OK;
}

} // namespace app
