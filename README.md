# Smart Door Lock System with Two-Factor Authentication & Security Alerts

An ESP32-based **Smart Door Lock System** featuring **Two-Factor Authentication (RFID + Keypad PIN)**, real-time **Security Alerts & Intruder Lockout**, a **Local Web Dashboard**, **Bluetooth (BLE) Wi-Fi Provisioning**, and **GitHub Releases Cloud OTA Updates**.

## Features
- **Two-Factor Authentication (2FA):** Factor 1 (`RFID-RC522`) + Factor 2 (`4×4 Membrane Keypad` masked PIN). Also supports switching to `RFID Only` or `PIN Only` from the dashboard.
- **Safe Solenoid Control:** Drives a `DC 12V Solenoid Electric Door Lock` through a `BC547` + `1kΩ` driver and `12V` relay module with `1N4007` flyback diode protection and a strict 4-second auto-relock timer.
- **Security Alerts & Lockout:** Logs every access attempt, unauthorized RFID scan, and wrong PIN. Three consecutive failures trigger a pulsing buzzer alarm, a 30-second lockout, and a live red Security Alert banner on the Web Dashboard.
- **One-Click RFID Card Enrollment:** Scan any new RFID card (or click **Scan New Card**) and add it permanently to ESP32 NVS memory with one click on the dashboard.
- **Bluetooth (BLE) Wi-Fi Provisioning (`NimBLE`):** First-time or on-demand Bluetooth Wi-Fi setup (`SmartDoorLock-Setup`) using `web/ble-wifi-setup.html` (Web Bluetooth in Chrome/Edge) or any BLE app (`nRF Connect`).
- **Cloud OTA Updates (GitHub Releases) + Local Web OTA:** Check and install new firmware `.bin` releases over HTTPS directly from GitHub Releases, or upload a `.bin` wirelessly from the dashboard.

## Repository Structure
- `SmartDoorLock/SmartDoorLock.ino` — Complete ESP32 firmware (`v1.1.0`)
- `PINOUT.md` — Verified hardware wiring, transistor driver circuit, and conflict-free ESP32 pin map
- `web/ble-wifi-setup.html` — Standalone Web Bluetooth Wi-Fi setup page for phones/laptops
- `firmware/version.json` — Cloud OTA manifest checked by the ESP32
- `scripts/build_release.sh` — Builds OTA-ready `firmware/SmartDoorLock.bin` (`2MB × 2` OTA partitions)

## Hardware Requirements
- NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin, 4MB Flash)
- DC 12V Solenoid Electric Door Lock + 12V 2A DC Power Supply + `1N4007` Flyback Diode
- 1-Channel 12V Relay Module (`JQC3F-12VDC-C`, Active-LOW `2TY`) + `BC547` NPN Transistor + `1kΩ` Resistor
- RFID-RC522 (`HW-126`) + MIFARE 1KB Cards/Keyfobs
- 4×4 Membrane Matrix Keypad
- 16×2 I2C LCD Display (`0x27`)
- 5V Buzzer

See [PINOUT.md](PINOUT.md) for the complete wiring table.

## Build & Upload (`arduino-cli`)
Install required libraries:
```bash
arduino-cli lib install "MFRC522" "LiquidCrystal I2C" "NimBLE-Arduino"
```

Compile and flash with `2MB × 2` OTA partition (`no_fs`):
```bash
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=no_fs SmartDoorLock
arduino-cli upload -p /dev/cu.usbserial-0001 --fqbn esp32:esp32:esp32:PartitionScheme=no_fs SmartDoorLock
```

## Publishing a Cloud OTA Update
1. Increment `FW_VERSION` in `SmartDoorLock/SmartDoorLock.ino` and update `firmware/version.json`.
2. Run `./scripts/build_release.sh` to generate `firmware/SmartDoorLock.bin`.
3. Create a matching GitHub Release (e.g., `v1.2.0`) and attach `firmware/SmartDoorLock.bin`.
4. Push `firmware/version.json` to `main` — devices can now click **Check GitHub Update → Install** (or auto-update on boot).
