# ESP32-S3 + SCD30 Matter Air Quality Sensor for Google Home

Clean-architecture `esp-matter` firmware and a 3D-printable thermally isolated enclosure for building a **Matter-over-Wi-Fi** CO₂, Temperature, Humidity, and Air Quality monitor using an **ESP32-S3** and a **Sensirion SCD30** sensor — verified working in **Google Home**.

![3D Printable Enclosure Preview](case/scd30_esp32s3_assembly_views.png)

## Features

- **Full Google Home Matter support:** Exposes **CO₂ (ppm)**, **Air Quality index**, **Temperature (°C)**, and **Relative Humidity (%)** so all four metrics appear and update reliably in Google Home.
- **Fixes the `esp-matter` code-driven cluster bug:** In modern `esp-matter` (`CONFIG_ESP_MATTER_ENABLE_DATA_MODEL=y`), `TemperatureMeasurement` (`0x0402`), `RelativeHumidityMeasurement` (`0x0405`), and `AirQuality` (`0x005B`) are served by code-driven `ServerClusterInterface` instances in `data_model::provider::registry()`, while `CarbonDioxideConcentrationMeasurement` (`0x040D`) uses the legacy attribute store. Calling `esp_matter::attribute::update()` alone leaves Temperature/Humidity at `null` and Air Quality at `Unknown`. This firmware updates the registered cluster objects directly (`SetMeasuredValue()` / `SetAirQuality()`) on the Matter thread and logs live readbacks.
- **Configurable Matter endpoint topology (`menuconfig`):**
  - **Single Composite Air Quality Sensor (default):** Endpoint 1 (`0x002C`) with Air Quality, CO₂, Temperature, and Humidity in one unified Google Home device card.
  - **Multi-Endpoint Node (optional toggle):** Endpoint 1 (`0x002C` Air Quality + CO₂), Endpoint 2 (`0x0302` Temperature Sensor), Endpoint 3 (`0x0307` Humidity Sensor).
- **Modern ESP-IDF v5.5 SCD30 I2C driver:** Built on `driver/i2c_master.h` at 50 kHz with 100 ms `scl_wait_us` clock-stretching tolerance, CRC-8 verification, deadband + heartbeat filtering, automatic bus recovery, and an optional simulated/mock sensor mode for testing without hardware.
- **3D-printable enclosure included:** Zero-support, M3-screwed desktop case with hexagonal honeycomb vents and an internal thermal baffle wall separating ESP32-S3 heat from the SCD30 (see [`case/README.md`](case/README.md)).

---

## Hardware & Wiring

### Parts List
- **MCU:** ESP32-S3-DevKitC-1 (or N16R8 dual USB-C clone, 4 MB+ flash)
- **Sensor:** Sensirion SCD30 on an I2C carrier PCB (e.g. Adafruit PID 4867 / STEMMA QT breakout)
- **Cable:** 4-pin **JST-SH 1.0 mm (STEMMA QT / Qwiic) I2C cable** with female DuPont ends for the ESP32-S3 header pins *(or 4× female-to-female jumper wires if using the carrier's 6-pin solder header)*
- **Enclosure fasteners (optional):** 4× M3 × 8–10 mm screws + 4× M2.5 × 4–6 mm screws

### Default Pinout (4-Pin JST-SH / STEMMA QT I2C Connector)
All GPIOs are configurable in `idf.py menuconfig` → **SCD30 Matter Air Quality Sensor**:

| Signal | ESP32-S3 GPIO | SCD30 JST-SH Pin | Typical STEMMA QT / Qwiic Wire Color | Notes |
| :--- | :--- | :--- | :--- | :--- |
| **Ground** | `GND` | Pin 1 (`GND`) | Black | Common ground |
| **3.3 V** | `3V3` | Pin 2 (`VDD` / `3V3`) | Red | Do not exceed 3.3 V on I2C logic lines |
| **I2C SDA** | `GPIO 1` | Pin 3 (`SDA`) | Blue *(or Green)* | I2C address `0x61`, 50 kHz |
| **I2C SCL** | `GPIO 2` | Pin 4 (`SCL`) | Yellow | Clock stretching enabled (`100 ms`) |
| **Button** | `GPIO 0` (`BOOT`) | — | — | Hold 5 s = factory reset; 3× click = open commissioning window |

> **Tip:** Always verify your cable's wire colors against the JST-SH pin order (`GND / VDD / SDA / SCL`) printed on the SCD30 carrier PCB, as third-party cables occasionally swap blue/green. If using a bare SCD30 module without a carrier, leave `SEL` floating or tied to `GND` for I2C mode.

---

## Matter Data Model

| Cluster | Cluster ID | Update Mechanism | Range / Units |
| :--- | :--- | :--- | :--- |
| **Air Quality** | `0x005B` | `AirQualityCluster::SetAirQuality()` | `Good` (< 800 ppm) → `ExtremelyPoor` (≥ 3000 ppm) |
| **CO₂ Concentration** | `0x040D` | `esp_matter::attribute::update()` | `0 – 40,000 ppm` (`NumericMeasurement`) |
| **Temperature** | `0x0402` | `TemperatureMeasurementCluster::SetMeasuredValue()` | `-40.00 °C` to `+70.00 °C` (`0.01 °C`) |
| **Relative Humidity** | `0x0405` | `RelativeHumidityMeasurement::SetMeasuredValue()` | `0.00 %` to `100.00 %` (`0.01 %`) |

---

## Installation & Build Setup

Tested with **ESP-IDF v5.5.4** and **esp-matter (`main`, commit `870c44e`)** on Linux / Windows WSL2 (Ubuntu).

### 1. Install Prerequisites (Ubuntu / WSL2)
```bash
sudo apt-get update
sudo apt-get install -y git gcc g++ pkg-config libssl-dev libdbus-1-dev \
  libglib2.0-dev libavahi-client-dev ninja-build python3-venv python3-dev \
  python3-pip unzip libgirepository1.0-dev libcairo2-dev libreadline-dev cmake
```

### 2. Install ESP-IDF and `esp-matter`
```bash
mkdir -p ~/matter && cd ~/matter

# Clone and install ESP-IDF v5.5.4
git clone --recursive --branch v5.5.4 https://github.com/espressif/esp-idf.git
cd esp-idf && ./install.sh esp32s3 && cd ..

# Clone and install esp-matter
git clone --depth 1 https://github.com/espressif/esp-matter.git
cd esp-matter
git submodule update --init --depth 1
cd connectedhomeip/connectedhomeip
./scripts/checkout_submodules.py --platform esp32 linux --shallow
cd ../..
./install.sh
cd ..
```

### 3. Activate the Environment & Clone This Repository
```bash
cd ~/matter
source esp-idf/export.sh
source esp-matter/export.sh

git clone https://github.com/J0shua-code/CO2-sensor-for-esp32s-matter.git
cd CO2-sensor-for-esp32s-matter
```

### 4. Configure & Build
```bash
# Set target to ESP32-S3 (only needed once)
idf.py set-target esp32s3

# Optional: customize GPIOs, endpoint topology, temperature offset, or mock mode
idf.py menuconfig

# Build firmware (real SCD30 sensor mode by default)
idf.py build
```

#### Optional: Build in Simulated/Mock Sensor Mode (No SCD30 Required)
To test Google Home commissioning before wiring your SCD30:
```bash
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.mock" reconfigure build
```

> **WSL2 Tip:** If your repo lives on `/mnt/c/...` (especially in a folder path with spaces), pass a Linux ext4 build directory (`idf.py -B ~/matter/build_co2_sensor build`) for much faster builds and clean CMake/Ninja paths.

---

## Flashing & Monitoring

### Attach USB Device to WSL2 (Windows Users Only)
Using [usbipd-win](https://github.com/dorssel/usbipd-win) in an elevated Windows PowerShell:
```powershell
usbipd list
usbipd bind --busid <BUSID>     # One-time per device (look for 303a:1001)
usbipd attach --wsl --busid <BUSID>
```

### Erase Flash, Flash & Monitor
```bash
idf.py -p /dev/ttyACM0 erase-flash flash monitor
```
*(Exit the serial monitor with `Ctrl+]`.)*

On boot you should see:
```text
I (353)  matter_device: Topology: SINGLE COMPOSITE Air Quality Sensor (EP 1: AQ + CO2 + Temp + RH)
I (963)  chip[SVR]: SetupQRCode: [MT:Y.K9042C00KA0648G00]
I (963)  chip[SVR]: Manual pairing code: [34970112332]
I (2463) scd30: SCD30 detected! Firmware version: ...
I (7500) matter_device: Matter readback -> CO2=681.9 ppm | AQ=Good | Temp=23.61 C | RH=52.96 %
```

---

## Google Home Setup & Commissioning

Because this firmware uses Matter development test credentials, register a free test integration in the **Google Home Developer Console** first:

1. Open the **[Google Home Developer Console](https://console.home.google.com/)** signed into the **same Google account** used in your Google Home app.
2. Create or select a project → go to **Matter → + Add integration**.
3. Configure the integration with the firmware's default identifiers:
   - **Device type:** `Air Quality Sensor`
   - **Vendor ID (VID):** `0xFFF1` *(Test VID)*
   - **Product ID (PID):** `0x8000`
4. Click **Save & continue** (certification submission is not required for personal testing).
5. Ensure a Matter-compatible Google Home hub (e.g. Nest Hub 2nd Gen, Nest Mini, Nest Wifi Pro, Google TV Streamer) is online on your 2.4 GHz Wi-Fi network.
6. In the **Google Home app**: **Devices → + Add → Matter-enabled device** → scan the QR code URL printed in serial logs or enter the manual pairing code **`34970112332`**, then accept the uncertified test device prompt.

### Button Controls
- **Hold `BOOT` (GPIO 0) for 5 seconds:** Matter factory reset (clears Wi-Fi credentials & fabrics).
- **Triple-click `BOOT` (GPIO 0):** Opens a 300-second basic commissioning window for multi-admin sharing or `chip-tool` inspection.

---

## Project Structure

```text
.
├── CMakeLists.txt              # Top-level ESP-IDF + esp-matter project config
├── partitions.csv              # 4 MB dual-OTA Matter partition table
├── sdkconfig.defaults          # Default ESP32-S3 + Matter configuration (real SCD30)
├── sdkconfig.defaults.mock     # Optional overlay for mock/simulated sensor mode
├── LICENSE                     # MIT License
├── main/
│   ├── CMakeLists.txt
│   ├── Kconfig.projbuild       # menuconfig options (pins, topology, ASC, offsets, mock mode)
│   ├── app_main.cpp            # NVS init, Matter lifecycle & commissioning events
│   ├── matter_device.h/.cpp    # Endpoint/cluster setup & code-driven cluster update bridge
│   ├── scd30_driver.h/.cpp     # Sensirion SCD30 driver on ESP-IDF v5.5 driver/i2c_master.h
│   ├── sensor_task.h/.cpp      # FreeRTOS polling, deadband/heartbeat filter & recovery
│   └── app_button.h/.cpp       # Debounced GPIO 0 factory reset & commissioning button
└── case/
    ├── README.md               # Print settings, fastener BOM & assembly instructions
    ├── generate_case.py        # Parametric FreeCAD generator script
    ├── scd30_esp32s3_base.stl  # Print-ready enclosure base
    ├── scd30_esp32s3_lid.stl   # Print-ready hex-vented lid
    ├── scd30_esp32s3_*.step    # Editable STEP files (assembly, base, lid)
    └── scd30_esp32s3_assembly.FCStd
```

---

## Troubleshooting

- **Temperature / Humidity not updating in Google Home:** Confirm in serial logs that `Matter readback -> ...` shows non-null values. If you previously paired an older firmware with different endpoints, remove the device from Google Home, hold `BOOT` for 5 seconds to factory reset, and pair fresh.
- **SCD30 I2C timeout or `ESP_ERR_INVALID_CRC`:** Double-check `SDA = GPIO 1`, `SCL = GPIO 2`, `3V3`, `GND`, and ensure the SCD30 `SEL` pin is floating or tied to `GND`. Keep wires short (`≤ 15 cm`).
- **Temperature reads 1–2 °C high inside an enclosed case:** Set **Temperature Offset** in `idf.py menuconfig` → **SCD30 Matter Air Quality Sensor → SCD30 Sensor Settings** (units of `0.01 °C`, e.g. `150` subtracts `1.50 °C`).

## License

Released under the [MIT License](LICENSE).
