# Hardware Wiring (Arduino Nano 33 BLE Sense Rev2)

## Pin Assignments

| Pin | Function | Modeled Draw (`CURRENT_DRAW_MA`) | Driver Type |
|---|---|---|---|
| `D2` | Appliance 1 — Light | `500 mA` | Relay (`isPwmCapable = false`, binary HIGH/LOW) |
| `D3` | Appliance 2 — Fan | `800 mA` | Relay (`isPwmCapable = false`, binary HIGH/LOW) |
| `D4` | Appliance 3 — Heater | `1500 mA` | Relay (`isPwmCapable = false`, binary HIGH/LOW) |
| `D5` | Appliance 4 — Pump | `1000 mA` | Relay (`isPwmCapable = false`, binary HIGH/LOW) |
| `A0` | Optional `ACS712-05B` current sensor | — | Enabled via `#define USE_PHYSICAL_CURRENT_SENSOR 1` in `safety_manager.h` |
| Onboard PDM | ST MP34DT06J digital mic (`16 kHz`) | — | Internal |

## Relay & Mains Safety Checklist

- Power relay coils from a separate `5V` supply (`JD-VCC` jumper removed), not from the Nano's `3.3V` pin.
- Keep `isPwmCapable = false` for all mechanical relays; only set `true` when driving a MOSFET/SSR dimming channel.
- Add flyback diodes on coils, RC snubbers or `275V` MOVs on inductive AC loads (Fan/Pump), an inline fuse on AC Live, and a flame-retardant enclosure with proper creepage clearance.
- Default `USE_PHYSICAL_CURRENT_SENSOR` is `0` (modeled-load bench mode). Wire an `ACS712-05B` (`185 mV/A` centered at `1.65V` via divider/reference compatible with `3.3V` ADC) before setting it to `1`.
