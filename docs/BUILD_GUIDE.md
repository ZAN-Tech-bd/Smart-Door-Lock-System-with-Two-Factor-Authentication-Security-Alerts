# Step-by-Step Build, Wiring, Testing & Assembly Guide

This guide walks through building the complete **Smart Door Lock System with Two-Factor Authentication & Security Alerts** from bare components to the finished 3D-printed unit.

---

## Step 1: Verify the ESP32 Board
1. Inspect your **NodeMCU-ESP32 / DOIT ESP32 DEVKIT V1 (30-Pin)** (`CP2102` USB-to-UART bridge).
2. Connect via Micro-USB and confirm the serial port appears (e.g., `/dev/cu.usbserial-0001` on macOS or `COMx` on Windows).

| ESP32 Front | ESP32 Back |
| :---: | :---: |
| <img src="images/components/esp32-devkit-v1-front.jpg" width="320"/> | <img src="images/components/esp32-devkit-v1-back.jpg" width="320"/> |

---

## Step 2: Set Up 12V Power & Safe Solenoid Relay Driver

### 2.1 Tune the LM2596 Buck Converter First
- Connect your **12V 2A DC Adapter** (via the barrel jack) to `LM2596 IN+` / `IN-`.
- Measure `OUT+` / `OUT-` with a multimeter and turn the blue brass screw until it reads **exact `5.0V`**.
- Only after confirming `5.0V`, connect `OUT+` to ESP32 `VIN` and 16×2 LCD `VCC`.

### 2.2 Protect ESP32 from the 12V Active-LOW (`2TY`) Relay Module
Our `JQC3F-12VDC-C` relay module uses an `S8550` PNP transistor (marked **`2TY`**) without an optocoupler, meaning its `IN` pin sits near **`11.3V`** when `VCC = 12V`. **Never connect `IN` directly to an ESP32 `3.3V` GPIO!**

<p align="center">
  <img src="images/components/relay-12v-active-low-2ty.jpg" width="320" alt="12V Active-LOW 2TY Relay Module"/>
</p>

Instead, wire the **`BC547` + `1kΩ`** safe driver:
- **ESP32 `D26`** → **`1kΩ` resistor** → **`BC547` middle leg (`B`)**
- **`BC547` left leg (`C`)** → **Relay `IN`**
- **`BC547` right leg (`E`)** → **Common `GND`** (`ESP32 GND` + `Relay GND` + `12V (-)`)
- **`12V (+)`** → **Relay `VCC`** and **Relay `COM` (middle screw terminal `公共端`)**
- **Relay `NO` (top screw terminal `常开`)** → **Solenoid Red (`+`)**
- **Solenoid Black (`-`)** → **`12V (-)`**

### 2.3 Install the `1N4007` Flyback Diode
Wire a **`1N4007`** diode **in parallel** across the solenoid's Red and Black wires:
- **Silver band (Cathode)** → Solenoid **Red (`+`)**
- **Plain black side (Anode)** → Solenoid **Black (`-`)**

> Without this diode, the solenoid's Back-EMF spike at turn-off will reset/disconnect the ESP32! Also never energize a cabinet solenoid continuously for more than 5 seconds — our firmware enforces a strict **4-second auto-relock**.

---

## Step 3: Wire Keypad, RFID-RC522, I2C LCD & Buzzer

Follow the exact pin map in [PINOUT.md](../PINOUT.md):
- **4×4 Keypad** *(hold upright with `1 2 3 A` at top, ribbon at bottom, count pins left → right 1..8)*:
  - `Pin 1–4` → `D13, D14, D27, D25`
  - `Pin 5–8` → `D33, D32, RX2 (GPIO 16), TX2 (GPIO 17)`
- **RFID-RC522 (`HW-126`)**:
  - `SDA → D5`, `SCK → D18`, `MOSI → D23`, `MISO → D19`, `RST → D4`, `GND → GND`, **`3.3V → 3V3` (NEVER 5V!)**
- **16×2 I2C LCD (`0x27`)**:
  - `SDA → D21`, `SCL → D22`, `VCC → VIN (5V)`, `GND → GND`
  - *(If the screen lights up without visible characters, gently turn the blue contrast potentiometer on the back.)*
- **5V Buzzer**:
  - Peel off the white `REMOVE SEAL` sticker for full volume.
  - Long leg (`+`) → `D15`, Short leg (`-`) → `GND`.

| Breadboard & Power Assembly | Full Module Layout | Front Modules & Solenoid |
| :---: | :---: | :---: |
| <img src="images/assembly/breadboard-wiring-top.jpg" width="260"/> | <img src="images/assembly/breadboard-wiring-layout.jpg" width="260"/> | <img src="images/assembly/front-modules-and-solenoid.jpg" width="260"/> |

---

## Step 4: Compile & Flash the Firmware

### Using `arduino-cli`
```bash
arduino-cli core install esp32:esp32
arduino-cli lib install "MFRC522" "LiquidCrystal I2C"

arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 SmartDoorLock
arduino-cli upload -p /dev/cu.usbserial-0001 --fqbn esp32:esp32:esp32doit-devkit-v1 SmartDoorLock
```

### Using Arduino IDE
1. Install **ESP32 by Espressif Systems** from Boards Manager and select **DOIT ESP32 DEVKIT V1**.
2. Install **MFRC522** (by GithubCommunity) and **LiquidCrystal I2C** (by Frank de Brabander) from Library Manager.
3. Open `SmartDoorLock/SmartDoorLock.ino`, select your serial port, and click **Upload**.

---

## Step 5: 3D Print & Assemble the Enclosure

1. Generate the 2-piece enclosure (`Main_Housing` + `Front_Faceplate`) in Autodesk Fusion 360 using [cad/README.md](../cad/README.md).
2. Print both pieces flat in PLA or PETG (no complex supports required).
3. Mount the internal modules into their dedicated bays inside `Main_Housing`:
   - Solenoid lock aligned to the side latch exit slot (fastened with screws on the flange bosses)
   - Dual mini breadboards + ESP32 + Buzzer in the main bay (behind the flat keypad)
   - LM2596 buck converter + 12V relay in their upper cradles
   - 12V DC barrel jack seated in the bottom-right cradle
4. Mount the 16×2 LCD (4× M3 screws), slide RFID-RC522 into the `1.5 mm` thin internal tap pocket, and stick the 4×4 membrane keypad into the front recess feeding its ribbon cable through the bottom slot.
5. Close `Front_Faceplate` onto `Main_Housing` with 4× M3 corner screws and mount onto the door!

| Side Latch Alignment | Clean Front Finish | Mounted on Door |
| :---: | :---: | :---: |
| <img src="images/final/smart-door-lock-side-latch-view.jpg" width="260"/> | <img src="images/final/smart-door-lock-front-view.jpg" width="260"/> | <img src="images/final/smart-door-lock-mounted-on-door.jpg" width="260"/> |

| Powered-On Standing Test | Workbench Setup & LCD Verification |
| :---: | :---: |
| <img src="images/final/smart-door-lock-powered-on.jpg" width="380"/> | <img src="images/final/smart-door-lock-workbench-setup.jpg" width="320"/> |

---

## Step 6: Using the Local Hotspot Dashboard & 2FA

1. Power on the unit with the 12V adapter — the LCD boots to `Smart Door Lock / Tap RFID Card...`.
2. On your phone or laptop, connect to Wi-Fi:
   - **SSID:** `SmartDoorLock`
   - **Password:** `88888888`
3. Your phone will automatically pop up the Captive Portal (`Sign in to SmartDoorLock — 192.168.4.1`), or open **`http://192.168.4.1`** in any browser.
4. **Enroll a New RFID Card:** Tap any new card on the reader (or click **Scan New Card**) → click **`+ Add Card`** in the green banner!
5. **Two-Factor Unlock:** Tap an authorized card → enter PIN (`1234` default) + `#` → door unlocks for 4 seconds!
6. **Security Alerts:** Three consecutive invalid cards or wrong PINs trigger the buzzer siren, a 30-second lockout, and a live red **SECURITY ALERT** banner on the dashboard (click **Clear & Silence** to reset).

<p align="center">
  <img src="images/final/mobile-hotspot-dashboard-ui.jpg" width="280" alt="Mobile Captive Portal Dashboard Screenshot"/>
</p>

---

## Troubleshooting Quick Reference
- **`RFID: ERR` (`0xFF` or `0x00`):** Re-seat SPI jumper wires (`D5, D18, D19, D23, D4`) and confirm `3.3V` power on RC522, then press ESP32 `EN`.
- **LCD lit but blank:** Gently rotate the blue contrast trimmer on the back of the I2C module and ensure `VCC` is receiving `5V` (`VIN`).
- **ESP32 resets when solenoid turns OFF:** Check that the `1N4007` flyback diode is wired directly across the solenoid Red (`+`, silver band) and Black (`-`) terminals.
- **Keypad not responding:** Verify `Pin 7` and `Pin 8` are on `RX2 (16)` and `TX2 (17)` (not `D19`/`D18`) and that the ESP32 is seated firmly into both mini breadboards.
