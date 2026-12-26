# 3D-Printable Enclosure (`ESP32-S3-DevKitC-1` + `SCD30 I2C Carrier`)

![Enclosure 4-view render](scd30_esp32s3_assembly_views.png)

A two-piece, zero-support, thermally isolated desktop enclosure designed in FreeCAD (`OpenCASCADE`) following Sensirion's official **SCD30 Design-In Guidelines**.

## Files

| File | Purpose |
| :--- | :--- |
| `scd30_esp32s3_base.stl` | **Print-ready** lower housing (`92.0 × 76.0 × 26.8 mm`, sits flat on `Z = 0`) |
| `scd30_esp32s3_lid.stl` | **Print-ready** top lid with staggered hexagonal honeycomb vents (pre-flipped onto `Z = 0`) |
| `scd30_esp32s3_assembly.step` | Full 2-part assembly in ISO STEP format |
| `scd30_esp32s3_base.step` / `scd30_esp32s3_lid.step` | Individual editable STEP bodies |
| `scd30_esp32s3_assembly.FCStd` | Native FreeCAD document |
| `generate_case.py` | Parametric FreeCAD Python source (edit any dimension at the top and re-run) |

## Design Highlights

- **Thermal isolation:** A full-height `3.0 mm` internal thermal partition wall + matching lid seal rib separates ESP32-S3 heat from the SCD30 sensor chamber, leaving only a small `8 mm` drop-in wire notch at the cable end.
- **SCD30 carrier mount (Adafruit PID 4867 / STEMMA QT layout):** 4× `5.0 mm` standoffs at exact `45.72 × 20.32 mm` (`1.8" × 0.8"`) pitch with `2.2 mm` self-tapping pilot holes for M2.5 screws; zero contact with the delicate black NDIR optical cell.
- **ESP32-S3-DevKitC-1 / N16R8 bay (with soldered 2×22 headers):** Central inter-header support rib + pin-free end ledges provide `14.0 mm` of under-board vertical clearance for downward male pins and female DuPont jumper wires. Fits both `25.4 mm` official boards and `28.0 mm` N16R8 clones.
- **I/O & airflow:** Wide `22.0 × 9.2 mm` dual USB-C cutout, `BOOT` / `RST` pinhole access in the lid, 3-sided diffusion vents around the SCD30, rear + top honeycomb heat exhaust over the ESP32-S3, and two lid hold-down pads clear of the 18 mm WROOM RF shield.

## Fastener BOM

- **4× M3 × 8–10 mm** pan-head or socket-head screws (lid to base; `3.4 mm` clearance + `6.2 mm` counterbore in lid, `2.9 mm` self-tapping pilot in base)
- **4× M2.5 × 4–6 mm** screws (SCD30 carrier PCB to internal standoffs)

## Recommended Print Settings

- **Material:** PLA or PETG
- **Layer height:** `0.20 mm`
- **Walls / Perimeters:** 3–4 (walls are `2.4 mm` thick)
- **Infill:** 20% gyroid or grid
- **Supports:** **OFF** (both parts are oriented flat for support-free printing)

## Assembly Order

1. Mount the SCD30 carrier PCB onto the 4 front-chamber standoffs using 4× M2.5 screws, with the dual 4-pin JST-SH (STEMMA QT / Qwiic) I2C connectors facing the right-hand wire notch (`16 mm` bend clearance provided).
2. Plug your 4-pin JST-SH I2C cable into one of the SCD30 carrier's I2C ports, route the cable cleanly through the open top notch in the internal thermal baffle wall, and connect its female DuPont ends to the ESP32-S3 (`3V3`, `GND`, `SDA -> GPIO 1`, `SCL -> GPIO 2`).
3. Seat the ESP32-S3 onto the rear cradle with its dual USB-C ports aligned to the left-wall cutout.
4. Seat the lid (alignment lips snap around the inner perimeter) and secure with 4× M3 corner screws.

## Regenerating Custom Dimensions

Edit the dimension constants at the top of `generate_case.py` and run with FreeCAD headless (`freecadcmd`):

```bash
freecadcmd -c "import FreeCAD; doc = FreeCAD.newDocument(); work_dir = '.'; exec(open('generate_case.py').read())"
```
