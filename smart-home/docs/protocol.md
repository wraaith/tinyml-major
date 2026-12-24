# BLE UART Protocol (Nordic UART Service)

The firmware (`SmartHomeCtrl`) and Flutter app communicate over the standard Nordic UART Service (NUS) with `\n`-terminated ASCII lines chunked to 20 bytes.

## GATT UUIDs

| UUID | Role | Direction |
|---|---|---|
| `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` | NUS Service | — |
| `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` | RX Characteristic (Write) | Phone → Board |
| `6E400003-B5A3-F393-E0A9-E50E24DCCA9E` | TX Characteristic (Notify) | Board → Phone |

## Commands (Phone → Board)

| Command | Example | Description |
|---|---|---|
| `ON:<id>` | `ON:1` | Turn appliance `1–4` ON (`100%`) |
| `OFF:<id>` | `OFF:2` | Turn appliance `1–4` OFF (`0%`) |
| `TOGGLE:<id>` | `TOGGLE:1` | Toggle appliance `1–4` |
| `DIM:<id>,<pct>` | `DIM:1,50` | Set intensity `0–100%` (clamped to binary `0`/`100%` on non-PWM relays) |
| `SCENE:<id>` | `SCENE:2` | Activate scene (`1`=Away, `2`=Home, `3`=Night, `4`=Party) |
| `STATUS` | `STATUS` | Report all appliance states and `LOAD:` telemetry |
| `HELP` | `HELP` | Print supported commands |
| `EMERGENCY` (`STOP`, `PANIC`) | `EMERGENCY` | Shut off all appliances and enable safety lock |
| `RESET` (`CLEAR_EMERGENCY`, `CLEAR`) | `RESET` | Clear active emergency safety lock |

## Responses & Push Notifications (Board → Phone)

| Format | Meaning |
|---|---|
| `OK` | Command accepted and executed |
| `Appliance <id>: ON\|OFF (<pct>%) [<secs>s]` | Authoritative state update (runtime suffix included on `STATUS` when ON) |
| `LOAD:<currentMA>,<maxMA>,<EST\|SENSOR>` | Current draw and limit (`EST` = modeled draw, `SENSOR` = physical `ACS712`) |
| `ALERT: Safety shutoff on Appliance <id>` | Watchdog/load-shed shutoff notification |
| `EMERGENCY STOP ACTIVATED` | Emergency stop executed |
| `ALERT_CLEAR: Emergency lock cleared` | Emergency lock released via `RESET` |
| `ERROR: <reason>` | Rejected or failed command |
