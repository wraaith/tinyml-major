# SmartHome BLE — Flutter App

Mobile companion app for the Arduino Nano 33 BLE Sense Rev2 smart home controller (`smart-home/firmware/`).

## Features

- BLE discovery and auto-reconnect over Nordic UART Service (`SmartHomeCtrl`).
- Real-time 2×2 appliance controls, scene presets (`Away`, `Home`, `Night`, `Party`), and live `LOAD:` / `EST` load bar.
- Confirmed Emergency Stop, firmware-synced `Reset` lock control, and proactive safety-alert banners.
- Collapsible BLE console with quick commands (`STATUS`, `HELP`, etc.).
- Offline **Demo Mode** for UI preview without hardware.

## Setup & Run

```powershell
cd smart-home/mobile-app
flutter pub get
flutter test
flutter run
```

> BLE scanning/control requires a physical Android/iOS device (emulators do not expose BLE). Android BLE permissions are already configured in `android/app/src/main/AndroidManifest.xml`.
