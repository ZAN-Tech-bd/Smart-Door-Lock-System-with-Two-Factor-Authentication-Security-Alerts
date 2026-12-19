# Smart Door Lock System (2FA + Security Alerts) — Complete Pinout & Power Wiring

**Controller:** NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin)  
**Mode:** Standalone ESP32 Wi-Fi Hotspot (`SmartDoorLock` / `88888888` → `http://192.168.4.1`)

---

## 1. Power Distribution (Single 12V 2A Adapter)

```text
12V 2A DC Adapter (Barrel Jack)
 ├── (+) 12V ──┬──► Relay Module VCC
 │             ├──► Relay COM (公共端) ──► [NO (常开)] ──► Solenoid (+) Red
 │             └──► LM2596 Buck IN+ ──► [Tune OUT+ to 5.0V!] ──┬──► ESP32 VIN (5V)
 │                                                             └──► 16x2 I2C LCD VCC (5V)
 └── (-) GND ──┬──► Relay Module GND
               ├──► Solenoid (-) Black
               ├──► LM2596 Buck IN- / OUT-
               ├──► BC547 Emitter (E)
               └──► ESP32 GND (Common Ground!)
```

> **CRITICAL SAFETY CHECKS:**
> 1. **Tune LM2596 to `5.0V` with a multimeter BEFORE connecting ESP32 `VIN`!**
> 2. **Never connect `12V (+)` directly to ESP32 or to the `2TY` Relay `IN` pin.** The `JQC3F-12VDC-C` module with a `2TY` (`S8550` PNP) transistor is **12V Active-LOW** — its `IN` pin floats at `~11.3V` and MUST be isolated via the `BC547` + `1kΩ` driver below.
> 3. **Always place a `1N4007` flyback diode across the solenoid wires** (silver cathode band on Red `+`, plain black anode on Black `-`) to suppress inductive Back-EMF spikes when the lock turns off.
> 4. **Power `RFID-RC522` strictly from ESP32 `3V3`** — never from `5V`!

---

## 2. Master Conflict-Free ESP32 Pinout Table

| Module | Module Pin | ESP32 Pin | Notes |
| :--- | :--- | :--- | :--- |
| **12V Relay (`2TY`) + `BC547` Driver** | `BC547 Base (B)` via **`1kΩ`** | **`D26`** (`GPIO 26`) | `HIGH` = Unlock (max 4s), `LOW` = Lock |
| | `BC547 Collector (C)` → Relay `IN` | — | Safely sinks Relay `IN` to `GND` |
| | `BC547 Emitter (E)` + Relay `GND` + `12V (-)` | **`GND`** | Common Ground |
| | Relay `VCC` & `COM` (`公共端`) | `12V (+)` | Powered directly from 12V rail |
| **12V Solenoid Door Lock** | Red (`+`) | Relay `NO` (`常开`) | |
| | Black (`-`) | `12V (-)` | Place `1N4007` across Red/Black (silver band → Red `+`) |
| **RFID-RC522 (`HW-126`)** | `SDA` (SS) | **`D5`** (`GPIO 5`) | Hardware VSPI |
| | `SCK` | **`D18`** (`GPIO 18`) | Hardware VSPI |
| | `MOSI` | **`D23`** (`GPIO 23`) | Hardware VSPI |
| | `MISO` | **`D19`** (`GPIO 19`) | Hardware VSPI |
| | `RST` | **`D4`** (`GPIO 4`) | Reset |
| | `3.3V` | **`3V3`** | **3.3V ONLY** |
| | `GND` | **`GND`** | Ground |
| | `IRQ` | *(Not connected)* | Leave open |
| **4×4 Membrane Keypad** *(front upright, left→right)* | `Pin 1` (Row 1: `1 2 3 A`) | **`D13`** (`GPIO 13`) | Skip `D12` (boot strap pin) |
| | `Pin 2` (Row 2: `4 5 6 B`) | **`D14`** (`GPIO 14`) | |
| | `Pin 3` (Row 3: `7 8 9 C`) | **`D27`** (`GPIO 27`) | Skip `D26` (Relay) |
| | `Pin 4` (Row 4: `* 0 # D`) | **`D25`** (`GPIO 25`) | |
| | `Pin 5` (Col 1: `1 4 7 *`) | **`D33`** (`GPIO 33`) | |
| | `Pin 6` (Col 2: `2 5 8 0`) | **`D32`** (`GPIO 32`) | |
| | `Pin 7` (Col 3: `3 6 9 #`) | **`RX2`** (`GPIO 16`) | Keeps `D19` free for RFID SPI |
| | `Pin 8` (Col 4: `A B C D`) | **`TX2`** (`GPIO 17`) | Keeps `D18` free for RFID SPI |
| **16×2 I2C LCD (`0x27`)** | `SDA` | **`D21`** (`GPIO 21`) | Hardware I2C |
| | `SCL` | **`D22`** (`GPIO 22`) | Hardware I2C |
| | `VCC` | **`VIN`** (`5V`) | 5V from LM2596/USB for crisp contrast |
| | `GND` | **`GND`** | Ground |
| **5V Buzzer** | `+` (Long leg) | **`D15`** (`GPIO 15`) | Direct or via NPN transistor to `5V` |
| | `-` (Short leg) | **`GND`** | Ground |
| **Onboard Status LED** | Built-in Blue LED | **`D2`** (`GPIO 2`) | Unlock & alarm indicator |

---

## 3. `BC547` Transistor & `1N4007` Diode Reference

- **`BC547` (TO-92):** Flat printed face toward you, legs pointing down, left → right = **`C` (Collector) — `B` (Base) — `E` (Emitter)**.
- **`1N4007` Flyback Diode (across Solenoid):**
  ```text
  Relay NO (常开) ────────┬──────────► (+) Red Wire   ──┐
                          │                             │ 12V Solenoid
                        ┌─┴─┐ ◄── Silver band (top)     │ Door Lock
                        │ ▲ │     1N4007 Diode          │
                        └─┬─┘ ◄── Plain black (bottom)  │
                          │                             │
  12V Adapter (-) ────────┴──────────► (-) Black Wire ──┘
  ```

---

## 4. Default Credentials & Keypad Controls

- **Hotspot SSID:** `SmartDoorLock`
- **Hotspot Password:** `88888888`
- **Dashboard URL:** `http://192.168.4.1` *(or `http://smartlock.local`)*
- **Default 2FA PIN:** `1234` *(editable from Web Dashboard)*
- **Pre-authorized RFID Cards:** `80:F8:AD:54` (`Owner Card 1`), `40:25:B8:53` (`Admin Card 2`)
- **Keypad Keys:**
  - `0–9` — Enter PIN digits
  - `#` — Submit PIN
  - `*` — Clear entered PIN
  - `D` — Cancel PIN entry
  - `A` *(in Idle)* — Display Hotspot name & `192.168.4.1` on the 16×2 LCD
