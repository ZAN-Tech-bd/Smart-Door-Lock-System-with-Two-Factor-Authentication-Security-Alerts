# Smart Door Lock System with Two-Factor Authentication & Security Alerts

<p align="center">
  <img src="docs/images/final/smart-door-lock-production-showcase.jpg" alt="ZAN Tech Smart Door Lock System Production Showcase" width="100%"/>
</p>

An ESP32-based **Smart Door Lock System** featuring **Two-Factor Authentication (RFID + 4×4 Keypad PIN)**, **Security Alerts & 3-Strike Intruder Lockout**, a **100% Offline Standalone Wi-Fi Hotspot Dashboard (Captive Portal)**, **One-Click RFID Card Enrollment**, and a custom **3D-Printed Enclosure** designed in Autodesk Fusion 360.

---

## Final Product Showcase

| Powered-On Live Unit (`Smart Door Lock`) | Mounted on Door |
| :---: | :---: |
| <img src="docs/images/final/smart-door-lock-powered-on.jpg" alt="Smart Door Lock Powered On" width="420"/> | <img src="docs/images/final/smart-door-lock-mounted-on-door.jpg" alt="Smart Door Lock Mounted on Door" width="420"/> |

| Side View (Solenoid Latch Bolt) | Front View (3D-Printed Enclosure) |
| :---: | :---: |
| <img src="docs/images/final/smart-door-lock-side-latch-view.jpg" alt="Smart Door Lock Side View" width="420"/> | <img src="docs/images/final/smart-door-lock-front-view.jpg" alt="Smart Door Lock Front View" width="420"/> |

| Workbench Setup & Testing | Live Mobile Hotspot Dashboard (`192.168.4.1`) |
| :---: | :---: |
| <img src="docs/images/final/smart-door-lock-workbench-setup.jpg" alt="Smart Door Lock Workbench Setup" width="380"/> | <img src="docs/images/final/mobile-hotspot-dashboard-ui.jpg" alt="Mobile Captive Portal Dashboard" width="260"/> |

---

## Key Features
- **Two-Factor Authentication (2FA):** Requires **Factor 1 (Authorized RFID Card)** followed by **Factor 2 (Masked Keypad PIN)** within 20 seconds to unlock. Also supports switching to `RFID Only` or `PIN Only` from the dashboard.
- **Standalone Wi-Fi Hotspot + Captive Portal (Zero Internet Needed):** ESP32 creates its own Wi-Fi hotspot (`SmartDoorLock` / `88888888`). Connecting any phone or laptop automatically opens the local web dashboard at `http://192.168.4.1` (or `http://smartlock.local`).
- **One-Click New RFID Card Enrollment:** Tap any unregistered RFID card (or click **Scan New Card**) to display a highlighted **New RFID Card Detected → `+ Add Card`** card right on the dashboard. All cards and PIN changes are stored persistently in ESP32 NVS (`Preferences`).
- **Security Alerts & Intruder Lockout:** Every access attempt is logged in real time. Three consecutive unauthorized card scans or wrong PIN entries trigger a **10-second pulsing buzzer alarm**, a **30-second lockout**, and a live flashing **SECURITY ALERT** banner on the web dashboard.
- **Safe 12V Solenoid Control:** Drives a DC 12V cabinet solenoid door lock via a `BC547` + `1kΩ` transistor driver, 12V relay module, `1N4007` flyback diode (preventing Back-EMF USB/ESP32 resets), and a strict **4-second auto-relock timer** to protect the solenoid coil.
- **Custom Parametric 3D Enclosure (Fusion 360):** Two-piece 3D-printable enclosure (`168 × 166 × 61 mm`) with flush LCD window, keypad recess + ribbon slot, internal `1.5 mm` thin RFID tap pocket (no metal behind antenna), acoustic buzzer grill, and side solenoid latch exit slot.

---

## Hardware Components (BOM)

| Component | Specification | Photo |
| :--- | :--- | :---: |
| **Microcontroller** | NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin) | <img src="docs/images/components/esp32-devkit-v1-front.jpg" width="140"/> |
| **Electric Lock** | DC 12V Solenoid Electric Door Lock (`~54×42×28.5 mm`) | <img src="docs/images/assembly/front-modules-and-solenoid.jpg" width="140"/> |
| **Relay + Driver** | 1-Ch 12V Relay (`JQC3F-12VDC-C`, Active-LOW `2TY`) + `BC547` + `1kΩ` + `1N4007` | <img src="docs/images/components/relay-12v-active-low-2ty.jpg" width="140"/> |
| **RFID Reader** | RFID-RC522 (`HW-126`, 13.56 MHz, `3.3V` ONLY) + MIFARE 1KB Cards | <img src="docs/images/components/rfid-rc522-module.jpg" width="140"/> |
| **Keypad** | 4×4 Membrane Matrix Keypad | <img src="docs/images/components/keypad-4x4-membrane.jpg" width="140"/> |
| **Display** | 16×2 I2C LCD (`1602A` + PCF8574 backpack, `0x27`) | <img src="docs/images/assembly/breadboard-wiring-top.jpg" width="140"/> |
| **Alarm Buzzer** | 5V Electromagnetic Buzzer | <img src="docs/images/components/buzzer-5v.jpg" width="140"/> |
| **Power Supply** | 12V 2A DC Adapter + DC Barrel Jack + `LM2596` Buck Converter (`12V → 5.0V`) | — |
| **Prototyping** | 2× 170-Pin Mini Breadboards + Jumper Wires | — |

---

## Repository Structure

```text
Smart-Door-Lock-System-with-Two-Factor-Authentication-Security-Alerts/
├── SmartDoorLock/
│   └── SmartDoorLock.ino          # Complete ESP32 Standalone Hotspot 2FA Firmware
├── cad/
│   ├── README.md                  # Fusion 360 3D enclosure generation & printing guide
│   └── SmartDoorLockEnclosure/
│       ├── SmartDoorLockEnclosure.py
│       ├── SmartDoorLockEnclosure.manifest
│       └── ScriptIcon.svg
├── docs/
│   ├── BUILD_GUIDE.md             # Full step-by-step wiring, safety, firmware & assembly guide
│   ├── images/
│   │   ├── components/            # Individual hardware component photos
│   │   ├── assembly/              # Breadboard & wiring progress photos
│   │   └── final/                 # Final 3D-printed product & mobile dashboard screenshots
│   └── videos/                    # Live hardware demonstration clips (demo-01..07.mp4)
├── PINOUT.md                      # Complete conflict-free ESP32 GPIO pinout & power wiring
└── README.md                      # Project overview
```

---

## Quick Start

1. **Wire the hardware** following [PINOUT.md](PINOUT.md) and the full [Step-by-Step Build Guide](docs/BUILD_GUIDE.md).
2. **Install Arduino libraries:**
   ```bash
   arduino-cli lib install "MFRC522" "LiquidCrystal I2C"
   ```
3. **Compile & upload to ESP32:**
   ```bash
   arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 SmartDoorLock
   arduino-cli upload -p /dev/cu.usbserial-0001 --fqbn esp32:esp32:esp32doit-devkit-v1 SmartDoorLock
   ```
4. **Connect to the ESP32 Hotspot:**
   - **Wi-Fi SSID:** `SmartDoorLock`
   - **Password:** `88888888`
   - **Dashboard URL:** `http://192.168.4.1` *(or `http://smartlock.local` — opens automatically via Captive Portal on most phones)*
5. **Test 2FA Unlock:**
   - Tap an authorized RFID card → LCD displays `Card Verified! / PIN (20s) #=OK`
   - Enter default PIN **`1234`** and press **`#`** → Solenoid unlocks for **4 seconds** and auto-locks!
   - Press **`A`** on the keypad in Idle mode to view the Hotspot name and IP on the LCD.

---

## Demo Videos
Short demonstration clips of the assembled 3D-printed lock and live dashboard are available in [`docs/videos/`](docs/videos/):
- [demo-01.mp4](docs/videos/demo-01.mp4) • [demo-02.mp4](docs/videos/demo-02.mp4) • [demo-03.mp4](docs/videos/demo-03.mp4) • [demo-04.mp4](docs/videos/demo-04.mp4) • [demo-05.mp4](docs/videos/demo-05.mp4) • [demo-06.mp4](docs/videos/demo-06.mp4) • [demo-07.mp4](docs/videos/demo-07.mp4)

---

## Documentation Links
- **Complete Pinout & Safety Circuit:** [PINOUT.md](PINOUT.md)
- **Step-by-Step Build, Wiring & Testing Guide:** [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md)
- **3D Enclosure CAD Guide (Fusion 360):** [cad/README.md](cad/README.md)
