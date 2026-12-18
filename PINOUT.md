# Smart Door Lock System (2FA + Security Alerts) — Complete Pinout & Wiring Guide

**Controller:** NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin)

---

## 1. Master ESP32 Pinout Table (Zero Conflicts)

| Module | Module Pin | ESP32 Pin | Notes |
| :--- | :--- | :--- | :--- |
| **12V Relay (`2TY` Active-LOW) + `BC547`** | `Base (B)` via **`1kΩ`** | **`D26`** (`GPIO 26`) | `HIGH` = Unlock (max 4s), `LOW` = Lock |
| | `Collector (C)` → Relay `IN` | — | Protects ESP32 from 12V on `IN` |
| | `Emitter (E)` + Relay `GND` + `12V (-)` | **`GND`** | Common Ground |
| | Relay `VCC` | `12V Adapter (+)` | **Never connect 12V to ESP32!** |
| **12V Solenoid Door Lock** | Red (`+`) | Relay `NO` (`常开`) | `12V (+)` goes to Relay `COM` (`公共端`) |
| | Black (`-`) | `12V Adapter (-)` | Put **`1N4007`** across Red/Black (silver band → Red `+`) |
| **RFID-RC522 (`HW-126`)** | `SDA` (SS) | **`D5`** (`GPIO 5`) | Hardware VSPI |
| | `SCK` | **`D18`** (`GPIO 18`) | Hardware VSPI |
| | `MOSI` | **`D23`** (`GPIO 23`) | Hardware VSPI |
| | `MISO` | **`D19`** (`GPIO 19`) | Hardware VSPI |
| | `RST` | **`D4`** (`GPIO 4`) | Reset |
| | `3.3V` | **`3V3`** | **3.3V ONLY! Never 5V** |
| | `GND` | **`GND`** | Ground |
| | `IRQ` | *(Not connected)* | Leave open |
| **4×4 Membrane Keypad** *(front upright, left→right)* | `Pin 1` (Row 1: `1 2 3 A`) | **`D13`** (`GPIO 13`) | |
| | `Pin 2` (Row 2: `4 5 6 B`) | **`D14`** (`GPIO 14`) | |
| | `Pin 3` (Row 3: `7 8 9 C`) | **`D27`** (`GPIO 27`) | |
| | `Pin 4` (Row 4: `* 0 # D`) | **`D25`** (`GPIO 25`) | |
| | `Pin 5` (Col 1: `1 4 7 *`) | **`D33`** (`GPIO 33`) | |
| | `Pin 6` (Col 2: `2 5 8 0`) | **`D32`** (`GPIO 32`) | |
| | `Pin 7` (Col 3: `3 6 9 #`) | **`RX2`** (`GPIO 16`) | Moved off `D19` for RFID SPI |
| | `Pin 8` (Col 4: `A B C D`) | **`TX2`** (`GPIO 17`) | Moved off `D18` for RFID SPI |
| **16×2 I2C LCD (`0x27`)** | `SDA` | **`D21`** (`GPIO 21`) | Hardware I2C |
| | `SCL` | **`D22`** (`GPIO 22`) | Hardware I2C |
| | `VCC` | **`VIN`** (`5V`) | 5V from USB for crisp contrast |
| | `GND` | **`GND`** | Ground |
| **5V Buzzer** | `+` (Long leg) | **`D15`** (`GPIO 15`) | Direct or via `2N2222`/`BC547` + `1kΩ` to `VIN` |
| | `-` (Short leg) | **`GND`** | Ground |
| **Status LED (Onboard)** | Built-in Blue LED | **`D2`** (`GPIO 2`) | Unlock / Alert indicator |

---

## 2. Default Credentials & Controls

- **Wi-Fi SSID:** `zantech` | **Password:** `88888888`
- **Local Web Dashboard:** `http://<ESP32_IP>` or `http://smartlock.local`
- **Fallback AP (if `zantech` is off):** SSID `SmartDoorLock-AP` | Pass `88888888` | URL `http://192.168.4.1`
- **Default 2FA PIN:** `1234` *(changeable from Web Dashboard)*
- **Pre-authorized RFID Cards:**
  - `80:F8:AD:54` (`Owner Card 1`)
  - `40:25:B8:53` (`Admin Card 2`)
- **Keypad Keys:**
  - `0–9`: Enter PIN digits
  - `#`: Submit PIN
  - `*`: Clear typed PIN
  - `D`: Cancel PIN entry
  - `A` *(in Idle)*: Show ESP32 Wi-Fi IP Address on LCD
