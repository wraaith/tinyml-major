# TinyML Voice Model Integration (Active: exp-33 — Two-Word Command Stitching)

This directory manages the on-device keyword-spotting (KWS) pipeline for the Smart Home Appliance Controller (Arduino Nano 33 BLE Sense Rev2).

---

## Architecture Overview

```
[ PDM Microphone (16 kHz mono) ]
             │
      audio_capture.h (Ping-pong double buffer / 250 ms slices)
             │
     voice_recognizer.h (exp-33 MFE + INT8 NN + 6-gate word filter)
             │
      command_mapper.h (CommandStitcher FSM: Device -> Action within 2.5s)
             │
        firmware.ino (Explicit 4 commands -> SafetyManager -> ApplianceController / BLE)
```

---

## Active Model Specifications

| Parameter | Value |
|---|---|
| **Model Name** | `exp-33` (Edge Impulse Project `1199994`, Impulse `#3`) |
| **Inferencing Header** | `<exp-33_inferencing.h>` |
| **Quantization** | Full INT8 (input & output) |
| **Sample Rate** | 16,000 Hz (mono) |
| **Inference Window** | 1,000 ms (16,000 samples) |
| **Slices Per Window** | 4 (250 ms per continuous slice) |
| **DSP** | MFE (40 Mel filters, 256-pt FFT, 20 ms frame / 10 ms stride, `-52 dB` noise floor, `3,960` features) |
| **NN Ops** | MobileNetV2-style (`CONV_2D`, `DEPTHWISE_CONV_2D`, `ADD`, `MEAN`, `FULLY_CONNECTED`, `SOFTMAX`, `RESHAPE`) — 66 nodes |
| **Metadata Arena Size** | `162,284` bytes (`173,472` bytes compiled w/ CMSIS-NN; `126,432` bytes w/o CMSIS-NN) |

> **RAM Warning (Nano 33 BLE Sense Rev2 — 256 KB SRAM):** `exp-33`'s MobileNetV2 tensor arena (`162–173 KB`) is very large alongside Mbed OS + `ArduinoBLE` globals (~`71 KB`), `AudioCapture` (`20 KB`), and continuous MFE buffers (`2 × 15.8 KB`). `EIDSP_QUANTIZE_FILTERBANK` is set to `1` to save ~10 KB, and `voice_recognizer.h` logs explicit out-of-memory error codes if `run_classifier_continuous()` fails to allocate the arena. If it fails on hardware, re-export `exp-33` with a smaller 1D-CNN architecture or disable CMSIS-NN (`-DEI_CLASSIFIER_TFLITE_ENABLE_CMSIS_NN=0`).

---

## Classification Labels (7 Classes)

| Index | Label | Role |
|---|---|---|
| `0` | `"background_noise"` | Differentiation / ignored |
| `1` | `"fan"` | Device word (`Appliance 2`, Pin 3) |
| `2` | `"light"` | Device word (`Appliance 1`, Pin 2) |
| `3` | `"off"` | Action word (`CMD_OFF`) |
| `4` | `"on"` | Action word (`CMD_ON`) |
| `5` | `"random"` | Differentiation / ignored (cancels pending device if `>= 75%`) |
| `6` | `"silence"` | Differentiation / ignored |

## Stitched Control Commands (4 Distinct Commands)

| Spoken Sequence | Mapped Action | Target |
|---|---|---|
| `"light"` → `"on"` | `CMD_ON` (`100%`) | Appliance 1 (Light, Pin 2) |
| `"light"` → `"off"` | `CMD_OFF` (`0%`) | Appliance 1 (Light, Pin 2) |
| `"fan"` → `"on"` | `CMD_ON` (`100%`) | Appliance 2 (Fan, Pin 3) |
| `"fan"` → `"off"` | `CMD_OFF` (`0%`) | Appliance 2 (Fan, Pin 3) |

### Stitching Rules
1. **Device first**: `"light"` or `"fan"` transitions the FSM from `STITCH_IDLE` to `STITCH_WAIT_ACTION`.
2. **Action completes command**: `"on"` or `"off"` within `2,500 ms` (`VM_STITCH_TIMEOUT_MS`) stitches the pair into one of the 4 explicit commands and starts a `1,200 ms` post-command lockout.
3. **Orphan actions ignored**: Standalone `"on"` or `"off"` with no pending device is ignored.
4. **Device override**: Saying a different device word (e.g., `"light"` → `"fan"` → `"on"`) switches the pending target to `"fan"`.
5. **Cancellation & Timeout**: Strong `"random"` speech (`>= 75%`) or exceeding `2,500 ms` clears the pending device back to `STITCH_IDLE`.

---

## Installing the Arduino Library

Copy `smart-home/firmware/tinyml/ei-exp-33-arduino-1.0.1-impulse-#3/exp-33_inferencing` into:
`Documents/Arduino/libraries/`
(or install via Arduino IDE **Sketch → Include Library → Add .ZIP Library...** if you have the exported `.zip`).
