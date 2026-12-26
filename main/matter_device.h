#pragma once

#include <cstdint>
#include <esp_err.h>

namespace app {

class MatterDevice {
public:
    static MatterDevice &Instance();

    // Creates the Matter root node, endpoints, and clusters (call before esp_matter::start()).
    esp_err_t InitDataModel();

    // Thread-safe: schedules updates to all 4 clusters on the Matter thread.
    void UpdateMeasurements(float co2_ppm, float temp_c, float humidity_rh);

    // Thread-safe: reports null / Unknown when sensor is persistently unavailable.
    void ClearMeasurements();

    // Thread-safe: opens a 300 s basic commissioning window (for multi-admin / chip-tool).
    void OpenCommissioningWindow();

    uint16_t GetAirQualityEndpointId() const { return m_aq_endpoint_id; }
    uint16_t GetTemperatureEndpointId() const { return m_temp_endpoint_id; }
    uint16_t GetHumidityEndpointId() const { return m_humidity_endpoint_id; }

private:
    MatterDevice() = default;

    void ApplyMeasurementsOnMatterThread(float co2_ppm, float temp_c, float humidity_rh);
    void ClearMeasurementsOnMatterThread();
    void LogClusterReadbackOnMatterThread();

    uint16_t m_aq_endpoint_id = 0;
    uint16_t m_temp_endpoint_id = 0;
    uint16_t m_humidity_endpoint_id = 0;
};

} // namespace app
