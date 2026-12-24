/*
 * Voice Model Configuration
 * Central header defining all model parameters for the TinyML voice model.
 *
 * Current Active Model:
 *   Project: exp-33 (ID: 1199994)
 *   Source:  ei-exp-33-arduino-1.0.1-impulse-#3
 *   Impulse: #3
 *   Target:  Arduino Nano 33 BLE Sense (Rev2 compatible)
 *   Quantization: Full INT8
 *   DSP: MFE (40 Mel filters, 256-pt FFT, 20ms frame / 10ms stride, 1.0s window)
 *   Labels (7): "background_noise", "fan", "light", "off", "on", "random", "silence"
 *
 * Command Stitching (4 distinct control commands from 4 spoken words):
 *   "light" + "on"  -> Appliance 1 (Light, Pin 2) ON
 *   "light" + "off" -> Appliance 1 (Light, Pin 2) OFF
 *   "fan"   + "on"  -> Appliance 2 (Fan,   Pin 3) ON
 *   "fan"   + "off" -> Appliance 2 (Fan,   Pin 3) OFF
 *   "background_noise", "random", "silence" -> Rejection / differentiation classes
 */

#ifndef VOICE_MODEL_H
#define VOICE_MODEL_H

// ============================================================================
// MODEL INTEGRATION TOGGLE
// ============================================================================
#define TINYML_MODEL_ENABLED       1

// ============================================================================
// MODEL IDENTITY
// ============================================================================

#define VM_PROJECT_ID              1199994
#define VM_PROJECT_NAME            "exp-33"
#define VM_IMPULSE_ID              3
#define VM_DEPLOY_VERSION          1

// ============================================================================
// AUDIO / SAMPLING PARAMETERS
// ============================================================================

#define VM_SAMPLE_RATE_HZ          16000       // PDM sample rate (16 kHz standard)
#define VM_SAMPLE_LENGTH_MS        1000        // 16000 samples @ 16 kHz = 1.0 s window
#define VM_RAW_SAMPLE_COUNT        16000       // Total samples per inference window
#define VM_RAW_SAMPLES_PER_FRAME   1           // Mono
#define VM_INTERVAL_MS             0.0625f     // 1 / 16000

// Continuous-inference slicing
#define VM_SLICES_PER_WINDOW       4           // 4 slices -> 250 ms per slice
#define VM_SLICE_SIZE              (VM_RAW_SAMPLE_COUNT / VM_SLICES_PER_WINDOW)

// ============================================================================
// DSP (MFE — Mel-Frequency Energy) PARAMETERS
// ============================================================================

#define VM_DSP_TYPE                "MFE"
#define VM_DSP_BLOCK_ID            8
#define VM_NN_INPUT_FRAME_SIZE     3960        // MFE output features fed to NN (99 x 40)
#define VM_FRAME_LENGTH            0.02f       // 20 ms
#define VM_FRAME_STRIDE            0.01f       // 10 ms
#define VM_NUM_FILTERS             40          // Number of Mel filters
#define VM_FFT_LENGTH              256         // 256-point FFT
#define VM_NUM_FRAMES              99          // floor((16000 - 320) / 160) + 1 = 99
#define VM_WIN_SIZE                101         // Internal EI DSP config window parameter
#define VM_NOISE_FLOOR_DB          (-52)       // MFE noise floor clipping (dB)

// ============================================================================
// NEURAL NETWORK & QUANTIZATION
// ============================================================================

#define VM_QUANTIZED               1           // INT8 quantization enabled
#define VM_COMPILED                1           // EON Compiler used
#define VM_TFLITE_ARENA_SIZE       162284      // From model_metadata.h (173472 w/ CMSIS-NN, 126432 w/o)
#define VM_INPUT_DATATYPE_INT8     1
#define VM_OUTPUT_DATATYPE_INT8    1

// INT8 input/output quantization parameters (from model_variables.h & compiled model)
#define VM_INPUT_ZERO_POINT        (-128)
#define VM_INPUT_SCALE             0.0038449755f
#define VM_OUTPUT_ZERO_POINT       (-128)
#define VM_OUTPUT_SCALE            0.00390625f // 1/256

// ============================================================================
// CLASSIFICATION LABELS (Exact match to ei_classifier_inferencing_categories)
// ============================================================================

#define VM_LABEL_COUNT             7
#define VM_NN_OUTPUT_COUNT         7

// Label indices (0-indexed matching exp-33 model output order)
#define VM_LABEL_BACKGROUND_NOISE  0
#define VM_LABEL_FAN               1
#define VM_LABEL_LIGHT             2
#define VM_LABEL_OFF               3
#define VM_LABEL_ON                4
#define VM_LABEL_RANDOM            5
#define VM_LABEL_SILENCE           6

static const char* VM_LABELS[VM_LABEL_COUNT] = {
    "background_noise",
    "fan",
    "light",
    "off",
    "on",
    "random",
    "silence"
};

// ============================================================================
// WORD DETECTION & TWO-WORD COMMAND STITCHING THRESHOLDS
// ============================================================================

#define VM_CONFIDENCE_THRESHOLD    0.60f       // Per-word confidence gate (tunable 45%-95% via +/-)
#define VM_MIN_SEPARATION_MARGIN   0.15f       // Winner must outscore runner-up command word by 15%
#define VM_MAX_NON_CMD_SUM         0.45f       // background_noise + random + silence <= 45%
#define VM_RANDOM_CANCEL_THRESHOLD 0.75f       // Strong "random" speech cancels a pending device word
#define VM_MIN_SPEECH_PEAK         2000        // Minimum rolling VAD energy floor (adaptive floor raises above room noise)

// Timing / Debounce / Stitching Window
#define VM_SAME_WORD_COOLDOWN_MS   900         // Suppress duplicate firing of the same word across slices
#define VM_WORD_SWITCH_COOLDOWN_MS 200         // Minimum gap before latching a different word (e.g. light -> on)
#define VM_STITCH_TIMEOUT_MS       10000       // Max pause between device & action word (from utterance start; ~8s after prompt)
#define VM_INFERENCE_COOLDOWN_MS   1200        // Post-command lockout after emitting a stitched command

// Microphone hardware gain (nRF52840 PDM: 40 = 0 dB, 0.5 dB/step; tunable live via G/g)
#define VM_PDM_GAIN                68          // +14 dB (-6 dB vs 80 to prevent hard-clipping 32767 and preserve f/t consonants)

#endif // VOICE_MODEL_H
