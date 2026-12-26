#include "matter_device.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <esp_log.h>
#include <esp_matter.h>
#include <esp_matter_core.h>
#include <sdkconfig.h>

#include <app/clusters/air-quality-server/AirQualityCluster.h>
#include <app/clusters/relative-humidity-measurement-server/RelativeHumidityMeasurementCluster.h>
#include <app/clusters/temperature-measurement-server/TemperatureMeasurementCluster.h>
#include <app/server/CommissioningWindowManager.h>
#include <app/server/Server.h>
#include <clusters/AirQuality/ClusterId.h>
#include <clusters/AirQuality/Enums.h>
#include <clusters/CarbonDioxideConcentrationMeasurement/Attributes.h>
#include <clusters/CarbonDioxideConcentrationMeasurement/ClusterId.h>
#include <clusters/CarbonDioxideConcentrationMeasurement/Enums.h>
#include <clusters/RelativeHumidityMeasurement/ClusterId.h>
#include <clusters/TemperatureMeasurement/ClusterId.h>
#include <data_model_provider/clusters/relative_humidity_measurement/integration.h>
#include <data_model_provider/esp_matter_data_model_provider.h>
#include <platform/CHIPDeviceLayer.h>

namespace app {

namespace {

constexpr const char *TAG = "matter_device";

// SCD30 measurement ranges in Matter units
constexpr int16_t kTempMinCentiC = -4000;  // -40.00 C
constexpr int16_t kTempMaxCentiC = 7000;   // +70.00 C
constexpr uint16_t kRhMinCentiPct = 0;     //   0.00 %
constexpr uint16_t kRhMaxCentiPct = 10000; // 100.00 %
constexpr float kCo2MinPpm = 0.0f;
constexpr float kCo2MaxPpm = 40000.0f;

chip::app::Clusters::AirQuality::AirQualityEnum Co2ToAirQuality(float co2_ppm)
{
    using chip::app::Clusters::AirQuality::AirQualityEnum;
    if (co2_ppm < 800.0f) {
        return AirQualityEnum::kGood;
    }
    if (co2_ppm < 1000.0f) {
        return AirQualityEnum::kFair;
    }
    if (co2_ppm < 1500.0f) {
        return AirQualityEnum::kModerate;
    }
    if (co2_ppm < 2000.0f) {
        return AirQualityEnum::kPoor;
    }
    if (co2_ppm < 3000.0f) {
        return AirQualityEnum::kVeryPoor;
    }
    return AirQualityEnum::kExtremelyPoor;
}

const char *AirQualityName(chip::app::Clusters::AirQuality::AirQualityEnum aq)
{
    using chip::app::Clusters::AirQuality::AirQualityEnum;
    switch (aq) {
    case AirQualityEnum::kGood:          return "Good";
    case AirQualityEnum::kFair:          return "Fair";
    case AirQualityEnum::kModerate:      return "Moderate";
    case AirQualityEnum::kPoor:          return "Poor";
    case AirQualityEnum::kVeryPoor:      return "VeryPoor";
    case AirQualityEnum::kExtremelyPoor: return "ExtremelyPoor";
    default:                             return "Unknown";
    }
}

esp_err_t OnAttributeUpdate(esp_matter::attribute::callback_type_t type,
                            uint16_t endpoint_id,
                            uint32_t cluster_id,
                            uint32_t attribute_id,
                            esp_matter_attr_val_t *val,
                            void *priv_data)
{
    (void)type;
    (void)endpoint_id;
    (void)cluster_id;
    (void)attribute_id;
    (void)val;
    (void)priv_data;
    return ESP_OK;
}

esp_err_t OnIdentification(esp_matter::identification::callback_type_t type,
                           uint16_t endpoint_id,
                           uint8_t effect_id,
                           uint8_t effect_variant,
                           void *priv_data)
{
    (void)priv_data;
    ESP_LOGI(TAG, "Identify callback: type=%u ep=%u effect=%u variant=%u",
             type, endpoint_id, effect_id, effect_variant);
    return ESP_OK;
}

esp_err_t ConfigureAirQualityAndCo2Clusters(esp_matter::endpoint_t *ep)
{
    using namespace esp_matter;

    // Enable all optional AirQuality enum features BEFORE esp_matter::start() so that
    // ESPMatterAirQualityClusterServerInitCallback constructs AirQualityCluster with full features.
    cluster_t *aq_cluster = cluster::get(ep, chip::app::Clusters::AirQuality::Id);
    if (aq_cluster == nullptr) {
        ESP_LOGE(TAG, "AirQuality cluster missing on endpoint");
        return ESP_FAIL;
    }
    cluster::air_quality::feature::fair::add(aq_cluster);
    cluster::air_quality::feature::moderate::add(aq_cluster);
    cluster::air_quality::feature::very_poor::add(aq_cluster);
    cluster::air_quality::feature::extremely_poor::add(aq_cluster);

    // Add Carbon Dioxide Concentration Measurement cluster (0x040D) with NumericMeasurement feature
    cluster::carbon_dioxide_concentration_measurement::config_t co2_cfg;
    co2_cfg.measurement_medium = chip::to_underlying(
        chip::app::Clusters::CarbonDioxideConcentrationMeasurement::MeasurementMediumEnum::kAir);
    co2_cfg.feature_flags = cluster::concentration_measurement::feature::numeric_measurement::get_id();
    co2_cfg.features.numeric_measurement.measured_value = nullable<float>(); // null until first reading
    co2_cfg.features.numeric_measurement.min_measured_value = nullable<float>(kCo2MinPpm);
    co2_cfg.features.numeric_measurement.max_measured_value = nullable<float>(kCo2MaxPpm);
    co2_cfg.features.numeric_measurement.measurement_unit = chip::to_underlying(
        chip::app::Clusters::CarbonDioxideConcentrationMeasurement::MeasurementUnitEnum::kPpm);

    cluster_t *co2_cluster = cluster::carbon_dioxide_concentration_measurement::create(
        ep, &co2_cfg, CLUSTER_FLAG_SERVER);
    if (co2_cluster == nullptr) {
        ESP_LOGE(TAG, "Failed to create CarbonDioxideConcentrationMeasurement cluster");
        return ESP_FAIL;
    }

    return ESP_OK;
}

} // namespace

MatterDevice &MatterDevice::Instance()
{
    static MatterDevice instance;
    return instance;
}

esp_err_t MatterDevice::InitDataModel()
{
    using namespace esp_matter;

    node::config_t node_cfg;
    std::snprintf(node_cfg.root_node.basic_information.node_label,
                  sizeof(node_cfg.root_node.basic_information.node_label),
                  "%s", CONFIG_SCD30_DEVICE_NAME);

    node_t *node = node::create(&node_cfg, OnAttributeUpdate, OnIdentification);
    if (node == nullptr) {
        ESP_LOGE(TAG, "Failed to create Matter root node");
        return ESP_FAIL;
    }

    // Endpoint 1: Air Quality Sensor (0x002C)
    endpoint::air_quality_sensor::config_t aq_ep_cfg;
    endpoint_t *aq_ep = endpoint::air_quality_sensor::create(node, &aq_ep_cfg, ENDPOINT_FLAG_NONE, nullptr);
    if (aq_ep == nullptr) {
        ESP_LOGE(TAG, "Failed to create Air Quality Sensor endpoint");
        return ESP_FAIL;
    }

    esp_err_t err = ConfigureAirQualityAndCo2Clusters(aq_ep);
    if (err != ESP_OK) {
        return err;
    }
    m_aq_endpoint_id = endpoint::get_id(aq_ep);

#if defined(CONFIG_SCD30_MATTER_SINGLE_ENDPOINT)
    // Single composite Air Quality Sensor endpoint: attach Temperature & Relative Humidity clusters on EP 1.
    // Setting min/max in config_t ensures ESPMatter*ClusterServerInitCallback loads valid bounds at startup.
    cluster::temperature_measurement::config_t temp_cfg;
    temp_cfg.min_measured_value = nullable<int16_t>(kTempMinCentiC);
    temp_cfg.max_measured_value = nullable<int16_t>(kTempMaxCentiC);
    if (cluster::temperature_measurement::create(aq_ep, &temp_cfg, CLUSTER_FLAG_SERVER) == nullptr) {
        ESP_LOGE(TAG, "Failed to attach TemperatureMeasurement cluster to EP %u", m_aq_endpoint_id);
        return ESP_FAIL;
    }

    cluster::relative_humidity_measurement::config_t rh_cfg;
    rh_cfg.min_measured_value = nullable<uint16_t>(kRhMinCentiPct);
    rh_cfg.max_measured_value = nullable<uint16_t>(kRhMaxCentiPct);
    if (cluster::relative_humidity_measurement::create(aq_ep, &rh_cfg, CLUSTER_FLAG_SERVER) == nullptr) {
        ESP_LOGE(TAG, "Failed to attach RelativeHumidityMeasurement cluster to EP %u", m_aq_endpoint_id);
        return ESP_FAIL;
    }

    m_temp_endpoint_id = m_aq_endpoint_id;
    m_humidity_endpoint_id = m_aq_endpoint_id;
    ESP_LOGI(TAG, "Topology: SINGLE COMPOSITE Air Quality Sensor (EP %u: AQ + CO2 + Temp + RH)",
             m_aq_endpoint_id);
#else
    // Multi-endpoint topology: EP 1 Air Quality (+ CO2), EP 2 Temperature Sensor, EP 3 Humidity Sensor
    endpoint::temperature_sensor::config_t temp_ep_cfg;
    temp_ep_cfg.temperature_measurement.min_measured_value = nullable<int16_t>(kTempMinCentiC);
    temp_ep_cfg.temperature_measurement.max_measured_value = nullable<int16_t>(kTempMaxCentiC);
    endpoint_t *temp_ep = endpoint::temperature_sensor::create(node, &temp_ep_cfg, ENDPOINT_FLAG_NONE, nullptr);
    if (temp_ep == nullptr) {
        ESP_LOGE(TAG, "Failed to create Temperature Sensor endpoint");
        return ESP_FAIL;
    }
    m_temp_endpoint_id = endpoint::get_id(temp_ep);

    endpoint::humidity_sensor::config_t rh_ep_cfg;
    rh_ep_cfg.relative_humidity_measurement.min_measured_value = nullable<uint16_t>(kRhMinCentiPct);
    rh_ep_cfg.relative_humidity_measurement.max_measured_value = nullable<uint16_t>(kRhMaxCentiPct);
    endpoint_t *rh_ep = endpoint::humidity_sensor::create(node, &rh_ep_cfg, ENDPOINT_FLAG_NONE, nullptr);
    if (rh_ep == nullptr) {
        ESP_LOGE(TAG, "Failed to create Humidity Sensor endpoint");
        return ESP_FAIL;
    }
    m_humidity_endpoint_id = endpoint::get_id(rh_ep);

    ESP_LOGI(TAG, "Topology: MULTI-ENDPOINT (AQ/CO2=EP %u, Temp=EP %u, RH=EP %u)",
             m_aq_endpoint_id, m_temp_endpoint_id, m_humidity_endpoint_id);
#endif

    return ESP_OK;
}

void MatterDevice::UpdateMeasurements(float co2_ppm, float temp_c, float humidity_rh)
{
    chip::DeviceLayer::SystemLayer().ScheduleLambda([this, co2_ppm, temp_c, humidity_rh]() {
        ApplyMeasurementsOnMatterThread(co2_ppm, temp_c, humidity_rh);
    });
}

void MatterDevice::ClearMeasurements()
{
    chip::DeviceLayer::SystemLayer().ScheduleLambda([this]() {
        ClearMeasurementsOnMatterThread();
    });
}

void MatterDevice::OpenCommissioningWindow()
{
    chip::DeviceLayer::SystemLayer().ScheduleLambda([]() {
        auto &commission_mgr = chip::Server::GetInstance().GetCommissioningWindowManager();
        if (commission_mgr.IsCommissioningWindowOpen()) {
            ESP_LOGI(TAG, "Commissioning window is already open");
            return;
        }
        CHIP_ERROR err = commission_mgr.OpenBasicCommissioningWindow(
            chip::System::Clock::Seconds16(300),
            chip::CommissioningWindowAdvertisement::kAllSupported);
        if (err == CHIP_NO_ERROR) {
            ESP_LOGI(TAG, "Opened basic commissioning window for 300 s");
        } else {
            ESP_LOGE(TAG, "Failed to open commissioning window: %" CHIP_ERROR_FORMAT, err.Format());
        }
    });
}

void MatterDevice::ApplyMeasurementsOnMatterThread(float co2_ppm, float temp_c, float humidity_rh)
{
    using namespace chip::app;
    using namespace chip::app::Clusters;

    auto &registry = esp_matter::data_model::provider::get_instance().registry();

    // 1. Temperature Measurement (0x0402) — code-driven TemperatureMeasurementCluster
    const int32_t temp_raw = static_cast<int32_t>(std::lround(temp_c * 100.0f));
    const int16_t temp_centi_c = static_cast<int16_t>(
        std::clamp<int32_t>(temp_raw, kTempMinCentiC, kTempMaxCentiC));

    if (auto *base = registry.Get(ConcreteClusterPath(m_temp_endpoint_id, TemperatureMeasurement::Id));
        base != nullptr) {
        auto *temp_cluster = static_cast<TemperatureMeasurementCluster *>(base);
        CHIP_ERROR err = temp_cluster->SetMeasuredValue(DataModel::MakeNullable<int16_t>(temp_centi_c));
        if (err != CHIP_NO_ERROR) {
            ESP_LOGW(TAG, "TemperatureMeasurementCluster::SetMeasuredValue(%d) failed: %" CHIP_ERROR_FORMAT,
                     temp_centi_c, err.Format());
        }
    } else {
        ESP_LOGE(TAG, "TemperatureMeasurementCluster not registered on EP %u", m_temp_endpoint_id);
    }

    // 2. Relative Humidity Measurement (0x0405) — code-driven RelativeHumidityMeasurementCluster
    const int32_t rh_raw = static_cast<int32_t>(std::lround(humidity_rh * 100.0f));
    const uint16_t rh_centi_pct = static_cast<uint16_t>(
        std::clamp<int32_t>(rh_raw, kRhMinCentiPct, kRhMaxCentiPct));

    CHIP_ERROR rh_err = RelativeHumidityMeasurement::SetMeasuredValue(
        m_humidity_endpoint_id, DataModel::MakeNullable<uint16_t>(rh_centi_pct));
    if (rh_err != CHIP_NO_ERROR) {
        ESP_LOGW(TAG, "RelativeHumidityMeasurement::SetMeasuredValue(%u) failed: %" CHIP_ERROR_FORMAT,
                 rh_centi_pct, rh_err.Format());
    }

    // 3. Air Quality (0x005B) — code-driven AirQualityCluster
    const float co2_clamped = std::clamp(co2_ppm, kCo2MinPpm, kCo2MaxPpm);
    const auto aq_enum = Co2ToAirQuality(co2_clamped);
    if (auto *base = registry.Get(ConcreteClusterPath(m_aq_endpoint_id, AirQuality::Id));
        base != nullptr) {
        auto *aq_cluster = static_cast<AirQualityCluster *>(base);
        auto status = aq_cluster->SetAirQuality(aq_enum);
        if (status != chip::Protocols::InteractionModel::Status::Success) {
            ESP_LOGW(TAG, "AirQualityCluster::SetAirQuality(%u) failed (status=0x%02X)",
                     static_cast<unsigned>(aq_enum), static_cast<unsigned>(status));
        }
    } else {
        ESP_LOGE(TAG, "AirQualityCluster not registered on EP %u", m_aq_endpoint_id);
    }

    // 4. CO2 Concentration Measurement (0x040D) — esp-matter attribute-backed cluster
    esp_matter_attr_val_t co2_val = esp_matter_nullable_float(co2_clamped);
    esp_err_t co2_err = esp_matter::attribute::update(
        m_aq_endpoint_id,
        CarbonDioxideConcentrationMeasurement::Id,
        CarbonDioxideConcentrationMeasurement::Attributes::MeasuredValue::Id,
        &co2_val);
    if (co2_err != ESP_OK) {
        ESP_LOGW(TAG, "CO2 attribute::update failed: %s", esp_err_to_name(co2_err));
    }

    LogClusterReadbackOnMatterThread();
}

void MatterDevice::ClearMeasurementsOnMatterThread()
{
    using namespace chip::app;
    using namespace chip::app::Clusters;

    auto &registry = esp_matter::data_model::provider::get_instance().registry();

    if (auto *base = registry.Get(ConcreteClusterPath(m_temp_endpoint_id, TemperatureMeasurement::Id));
        base != nullptr) {
        CHIP_ERROR err = static_cast<TemperatureMeasurementCluster *>(base)->SetMeasuredValue(DataModel::NullNullable);
        if (err != CHIP_NO_ERROR) {
            ESP_LOGW(TAG, "Failed to clear TemperatureMeasurement: %" CHIP_ERROR_FORMAT, err.Format());
        }
    }

    CHIP_ERROR rh_err = RelativeHumidityMeasurement::SetMeasuredValue(m_humidity_endpoint_id, DataModel::NullNullable);
    if (rh_err != CHIP_NO_ERROR) {
        ESP_LOGW(TAG, "Failed to clear RelativeHumidityMeasurement: %" CHIP_ERROR_FORMAT, rh_err.Format());
    }

    if (auto *base = registry.Get(ConcreteClusterPath(m_aq_endpoint_id, AirQuality::Id));
        base != nullptr) {
        static_cast<AirQualityCluster *>(base)->SetAirQuality(AirQuality::AirQualityEnum::kUnknown);
    }

    esp_matter_attr_val_t co2_null = esp_matter_nullable_float(nullable<float>());
    esp_matter::attribute::update(
        m_aq_endpoint_id,
        CarbonDioxideConcentrationMeasurement::Id,
        CarbonDioxideConcentrationMeasurement::Attributes::MeasuredValue::Id,
        &co2_null);
}

void MatterDevice::LogClusterReadbackOnMatterThread()
{
    using namespace chip::app;
    using namespace chip::app::Clusters;

    auto &registry = esp_matter::data_model::provider::get_instance().registry();

    // Read back directly from the live cluster objects that Matter controllers query
    char temp_str[24] = "missing";
    if (auto *base = registry.Get(ConcreteClusterPath(m_temp_endpoint_id, TemperatureMeasurement::Id));
        base != nullptr) {
        auto val = static_cast<TemperatureMeasurementCluster *>(base)->GetMeasuredValue();
        if (val.IsNull()) {
            std::snprintf(temp_str, sizeof(temp_str), "null");
        } else {
            std::snprintf(temp_str, sizeof(temp_str), "%.2f C", val.Value() / 100.0f);
        }
    }

    char rh_str[24] = "missing";
    if (auto *rh_cluster = RelativeHumidityMeasurement::FindClusterOnEndpoint(m_humidity_endpoint_id);
        rh_cluster != nullptr) {
        auto val = rh_cluster->GetMeasuredValue();
        if (val.IsNull()) {
            std::snprintf(rh_str, sizeof(rh_str), "null");
        } else {
            std::snprintf(rh_str, sizeof(rh_str), "%.2f %%", val.Value() / 100.0f);
        }
    }

    const char *aq_str = "missing";
    if (auto *base = registry.Get(ConcreteClusterPath(m_aq_endpoint_id, AirQuality::Id));
        base != nullptr) {
        aq_str = AirQualityName(static_cast<AirQualityCluster *>(base)->GetAirQuality());
    }

    char co2_str[24] = "missing";
    if (auto *attr = esp_matter::attribute::get(
            m_aq_endpoint_id,
            CarbonDioxideConcentrationMeasurement::Id,
            CarbonDioxideConcentrationMeasurement::Attributes::MeasuredValue::Id);
        attr != nullptr) {
        esp_matter_attr_val_t val = esp_matter_invalid(nullptr);
        if (esp_matter::attribute::get_val(attr, &val) == ESP_OK) {
            if (val.is_null()) {
                std::snprintf(co2_str, sizeof(co2_str), "null");
            } else {
                std::snprintf(co2_str, sizeof(co2_str), "%.1f ppm", val.val.f);
            }
        }
    }

    ESP_LOGI(TAG, "Matter readback -> CO2=%s | AQ=%s | Temp=%s | RH=%s",
             co2_str, aq_str, temp_str, rh_str);
}

} // namespace app
