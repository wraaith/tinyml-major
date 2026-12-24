# TinyML Smart Home Controller

Voice- and BLE-controlled 4-appliance smart home controller running on an **Arduino Nano 33 BLE Sense Rev2** with a **Flutter** companion app.

## Project Structure

- `smart-home/firmware/` — Modular Arduino firmware:
  - `firmware.ino` — Main superloop, BLE/Voice/Serial command routing, state push.
  - `ble_serial.h` — Non-blocking Nordic UART Service (NUS) TX/RX ring buffers.
  - `command_parser.h` — Line-based ASCII command tokenizer.
  - `safety_manager.h` — Load ceiling (`5000 mA`), AC RMS sensor hook (`USE_PHYSICAL_CURRENT_SENSOR`), greedy load shedding, 1-hour runtime limit, 5-minute cooldown, emergency lock/reset.
  - `appliance_controller.h` — Binary relay-safe GPIO control (`isPwmCapable = false` by default) and scene presets.
  - `tinyml/` — `exp-33` MFE + INT8 Edge Impulse KWS pipeline with two-word command stitching (`"light on"`, `"light off"`, `"fan on"`, `"fan off"`).
- `smart-home/mobile-app/` — Flutter BLE controller app (`flutter_blue_plus`, `provider`).
- `smart-home/docs/` — [protocol.md](smart-home/docs/protocol.md) and [wiring.md](smart-home/docs/wiring.md).
- `board_based_voice_data collector/` — Standalone on-board PDM audio capture sketch & Python recorder.
- `test_kws.py` / `run_kws_test.bat` — PC serial monitor helper for live voice/KWS debugging (`115200` baud).

## Quick Start

1. Copy `smart-home/firmware/tinyml/ei-exp-33-arduino-1.0.1-impulse-#3/exp-33_inferencing` into your Arduino `libraries/` folder.
2. Open `smart-home/firmware/firmware.ino`, install `ArduinoBLE` and the `Arduino Mbed OS Nano Boards` core, select **Arduino Nano 33 BLE**, and upload.
3. Run the live serial test console via `run_kws_test.bat` (or Serial Monitor at `115200` baud).
4. In `smart-home/mobile-app/`, run `flutter pub get` and `flutter run` on a physical Android device (or `flutter test` for widget/unit checks).
