# 3D Enclosure CAD (Autodesk Fusion 360)

This folder contains a fully parametric Autodesk Fusion 360 Python script that generates the 2-piece **Smart Door Lock Enclosure** (`168 × 166 × 61 mm`).

## Included Files
- `SmartDoorLockEnclosure/SmartDoorLockEnclosure.py` — Parametric Fusion 360 Python script
- `SmartDoorLockEnclosure/SmartDoorLockEnclosure.manifest` — Fusion 360 script manifest
- `SmartDoorLockEnclosure/ScriptIcon.svg` — Toolbar icon

## How to Generate in Autodesk Fusion 360
1. Copy the `SmartDoorLockEnclosure` folder into your Fusion 360 Scripts directory:
   - **macOS:** `~/Library/Application Support/Autodesk/Autodesk Fusion 360/API/Scripts/`
   - **Windows:** `%APPDATA%\Autodesk\Autodesk Fusion 360\API\Scripts\`
2. Open **Autodesk Fusion** and press **`Shift + S`** (`UTILITIES → ADD-INS → Scripts and Add-Ins`).
3. Under **My Scripts**, select **`SmartDoorLockEnclosure`** (or click **`+`** to add the folder) and click **`Run`**.
4. Two separate components are generated:
   - **`Main_Housing`** — Solenoid bay + side latch exit slot, dual mini-breadboard/ESP32 bay, LM2596 buck bay, 12V relay bay, bottom DC barrel jack cradle, left Micro-USB service cutout, top vents, and 4× door-mounting holes.
   - **`Front_Faceplate`** — Flush 16×2 LCD window + 4× M3 standoffs, 4×4 keypad recess + ribbon slot, `1.5 mm` thin RFID-RC522 internal pocket (metal-free RF zone), buzzer acoustic grill slots, alignment rails, and 4× countersunk M3 corner holes.
5. Right-click each component in the Browser → **`Save As Mesh`** → export **`.STL`** or **`.3MF`** for 3D printing.

## Recommended 3D Print Settings
- **Material:** PLA or PETG
- **Layer Height:** `0.20 mm`
- **Walls / Perimeters:** `3`
- **Infill:** `20%` Gyroid or Grid
- **Orientation:** Print `Main_Housing` back-down and `Front_Faceplate` face-down (minimal/no supports needed).

## 3D-Printed & Assembled Enclosure Gallery

| Side View (Solenoid Latch Protrusion) | Front View (Flush LCD, Keypad & Grill) |
| :---: | :---: |
| <img src="../docs/images/final/smart-door-lock-side-latch-view.jpg" width="400"/> | <img src="../docs/images/final/smart-door-lock-front-view.jpg" width="400"/> |

| Powered-On Final Setup | Workbench Testing View |
| :---: | :---: |
| <img src="../docs/images/final/smart-door-lock-powered-on.jpg" width="400"/> | <img src="../docs/images/final/smart-door-lock-workbench-setup.jpg" width="340"/> |
