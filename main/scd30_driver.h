#pragma once

#include <cstdint>
#include <esp_err.h>
#include <driver/i2c_master.h>

namespace app {

struct Scd30Reading {
    float co2_ppm = 0.0f;
    float temperature_c = 0.0f;
    float humidity_rh = 0.0f;
};

struct Scd30Config {
    i2c_port_num_t i2c_port = I2C_NUM_0;
    int sda_gpio = 1;
    int scl_gpio = 2;
    uint32_t i2c_freq_hz = 50000;
    uint16_t measurement_interval_sec = 5;
    bool enable_asc = true;
    uint16_t temp_offset_centi_c = 0;
    uint16_t altitude_meters = 0;
    bool mock_mode = false;
};

class Scd30Driver {
public:
    Scd30Driver() = default;
    ~Scd30Driver();

    Scd30Driver(const Scd30Driver &) = delete;
    Scd30Driver &operator=(const Scd30Driver &) = delete;

    esp_err_t Init(const Scd30Config &cfg);
    esp_err_t StartContinuousMeasurement(uint16_t ambient_pressure_mbar = 0);
    esp_err_t StopContinuousMeasurement();
    esp_err_t IsDataReady(bool &ready);
    esp_err_t ReadMeasurement(Scd30Reading &out);
    esp_err_t ReadFirmwareVersion(uint8_t &major, uint8_t &minor);
    esp_err_t SoftReset();

    bool IsInitialized() const { return m_initialized; }

private:
    static uint8_t ComputeCrc8(const uint8_t *data, size_t len);
    esp_err_t WriteCommand(uint16_t cmd);
    esp_err_t WriteCommandWithArg(uint16_t cmd, uint16_t arg);
    esp_err_t ReadWords(uint16_t *words, size_t word_count);
    esp_err_t ExecuteReadCommand(uint16_t cmd, uint16_t *words, size_t word_count, uint32_t delay_ms = 5);

    Scd30Config m_cfg{};
    i2c_master_bus_handle_t m_bus = nullptr;
    i2c_master_dev_handle_t m_dev = nullptr;
    bool m_initialized = false;

    // Mock state
    int64_t m_mock_last_ready_us = 0;
    float m_mock_phase = 0.0f;
};

} // namespace app
