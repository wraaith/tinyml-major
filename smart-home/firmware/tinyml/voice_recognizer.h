/*
 * Voice Recognizer Module
 * Orchestrates continuous audio capture -> Edge Impulse inference ->
 * 6-gate word filtering -> two-word command stitching -> ParsedCommand output.
 *
 * Current Active Model: exp-33 (Edge Impulse Project 1199994, Impulse #3)
 *   - 16 kHz mono, 1.0s window (4 slices x 250 ms), MFE (40 filters, 256 FFT)
 *   - 7 classes: background_noise, fan, light, off, on, random, silence
 *   - Stitches 4 distinct commands: light on, light off, fan on, fan off
 *
 * Hardware: Arduino Nano 33 BLE Sense (PDM microphone)
 */

#ifndef VOICE_RECOGNIZER_H
#define VOICE_RECOGNIZER_H

#include <Arduino.h>
#include <stdarg.h>
#include <malloc.h>
#include "voice_model.h"

#if TINYML_MODEL_ENABLED
    // Edge Impulse SDK settings — must be defined before inferencing header
    // EIDSP_QUANTIZE_FILTERBANK=1 saves ~10 KB RAM (important for exp-33's arena)
    #define EIDSP_QUANTIZE_FILTERBANK              1
    #define EI_CLASSIFIER_SLICES_PER_MODEL_WINDOW  VM_SLICES_PER_WINDOW

    #include <exp-33_inferencing.h>

    // Static tensor_arena scratch & cooperative yield helpers (defined in tflite_learn_1199994_9_compiled.cpp)
    typedef void (*ei_nn_yield_fn_t)(void);
    extern "C" uint8_t* ei_get_static_tensor_arena(void);
    extern "C" size_t   ei_get_static_tensor_arena_size(void);
    extern "C" void     ei_set_nn_yield_cb(ei_nn_yield_fn_t cb);
#endif

#include "audio_capture.h"
#include "command_mapper.h"

#if TINYML_MODEL_ENABLED

// ============================================================================
// ACTIVE TINYML VOICE RECOGNIZER (EXP-33 + TWO-WORD COMMAND STITCHER)
// ============================================================================

class VoiceRecognizer {
private:
    AudioCapture    audioCapture;
    CommandStitcher stitcher;
    bool            initialized;

    // Adjustable per-word confidence threshold (defaults to VM_CONFIDENCE_THRESHOLD)
    float           confidenceThreshold;

    // Post-command lockout (prevents trailing activations after a stitched command)
    unsigned long   lastCommandTime;
    bool            hasEmittedCommand;

    // Per-word debounce (blocks duplicate hits of the same word across rolling slices
    // while allowing rapid switching from device word -> action word)
    int             lastWordLabel;
    unsigned long   lastWordTime;
    bool            hasHeardWord;

    // Diagnostics rate-limiting
    unsigned long   lastHeardTime;

    // Result accumulation — low-SRAM quantized MFE ring buffer (3,960 B vs 31,680 B float)
    int8_t          featureRing[VM_NN_INPUT_FRAME_SIZE];
    size_t          featuresFilled;

    // Rolling VAD peak tracking across all window slices (4 slices = 1.0s)
    int16_t         recentPeaks[VM_SLICES_PER_WINDOW];
    int             peakIndex;

    // Latest ready stitched command
    bool            commandReady;
    ParsedCommand   pendingCommand;

    // Debug flag
    bool            debugMode;

    void clearPeaks() {
        peakIndex = 0;
        for (int i = 0; i < VM_SLICES_PER_WINDOW; i++) {
            recentPeaks[i] = 0;
        }
    }

    void resetFeatureState() {
        ei_dsp_clear_continuous_audio_state();
        featuresFilled = 0;
        memset(featureRing, VM_INPUT_ZERO_POINT, sizeof(featureRing));
    }

    static void safeAlignedFree(void* ptr) {
        if (ptr) {
            ei_aligned_free(ptr);
        }
    }

    static size_t probeMaxContiguousHeap() {
        size_t lo = 0;
        size_t hi = 196608;
        while (lo + 256 < hi) {
            size_t mid = (lo + hi) / 2;
            void* p = malloc(mid);
            if (p) {
                free(p);
                lo = mid;
            } else {
                hi = mid;
            }
        }
        return lo;
    }

    static void printHeapStats(const char* tag) {
        struct mallinfo mi = mallinfo();
        size_t maxBlk = probeMaxContiguousHeap();
        Serial.print("[Heap ");
        Serial.print(tag);
        Serial.print("] maxBlock=");
        Serial.print((unsigned long)maxBlk);
        Serial.print(" B | arena=");
        Serial.print((unsigned long)mi.arena);
        Serial.print(" | used=");
        Serial.print((unsigned long)mi.uordblks);
        Serial.print(" | free=");
        Serial.print((unsigned long)mi.fordblks);
        Serial.println(" B");
    }

    // Element-wise MFE normalization matching speechpy::processing::mfe_normalization()
    // followed immediately by INT8 input quantization matching compiled model quant0.
    static int8_t normalizeAndQuantizeMfe(float rawVal) {
        const float noise = static_cast<float>(VM_NOISE_FLOOR_DB * -1);
        const float noiseScale = 1.0f / (noise + 12.0f);

        float f = rawVal;
        if (f < 1e-30f) f = 1e-30f;
        f = numpy::log10(f) * 10.0f;
        f = (f + noise) * noiseScale;
        f = roundf(f * 256.0f) / 256.0f;
        if (f < 0.0f) f = 0.0f;
        else if (f > 1.0f) f = 1.0f;

        int32_t q = static_cast<int32_t>(lrintf(f / VM_INPUT_SCALE)) + VM_INPUT_ZERO_POINT;
        if (q < -128) q = -128;
        else if (q > 127) q = 127;
        return static_cast<int8_t>(q);
    }

    // Low-SRAM continuous inference:
    // Extracts only the newest slice's MFE frames into a temporary buffer, normalizes &
    // quantizes straight into the 3,960 B int8 feature ring, frees the temporary buffer,
    // and then runs EON-compiled TFLite directly — avoiding run_classifier_continuous()'s
    // two simultaneous 15,840 B float feature matrices (~28 KB saved).
    bool runLowMemInference(signal_t* signal,
                            int16_t vadPeak,
                            float outScores[VM_LABEL_COUNT],
                            bool& windowReady,
                            uint32_t& dspMs,
                            uint32_t& nnMs,
                            const char*& errMsg) {
        windowReady = false;
        dspMs = 0;
        nnMs = 0;
        errMsg = nullptr;

        uint32_t dspStartUs = micros();

        // 250 ms slice @ 16 kHz (20 ms frame / 10 ms stride) yields 24-25 frames (plus overlap margin)
        static constexpr size_t MAX_SLICE_FRAMES = 28;
        static constexpr size_t SLICE_BUF_LEN = MAX_SLICE_FRAMES * VM_NUM_FILTERS;

        // Borrow the idle static tensor_arena (cleared by memset in tflite_learn_1199994_9_init())
        // to avoid allocating 4,480 B on the tight heap during MFE extraction.
        const size_t sliceBufBytes = SLICE_BUF_LEN * sizeof(float);
        bool borrowedArena = false;
        float* sliceBuf = nullptr;
        uint8_t* staticArena = ei_get_static_tensor_arena();
        if (staticArena && ei_get_static_tensor_arena_size() >= sliceBufBytes) {
            sliceBuf = reinterpret_cast<float*>(staticArena);
            memset(sliceBuf, 0, sliceBufBytes);
            borrowedArena = true;
        } else {
            sliceBuf = static_cast<float*>(ei_calloc(SLICE_BUF_LEN, sizeof(float)));
        }
        if (!sliceBuf) {
            errMsg = "Out of SRAM allocating MFE slice buffer";
            return false;
        }

        ei::matrix_t sliceMatrix(MAX_SLICE_FRAMES, VM_NUM_FILTERS, sliceBuf);
        matrix_size_t outSize = { 0, 0 };
        void* dspConfig = ei_default_impulse.impulse->dsp_blocks[0].config;

        int dspErr = extract_mfe_per_slice_features(
            signal, &sliceMatrix, dspConfig, VM_SAMPLE_RATE_HZ, &outSize
        );
        if (dspErr != EIDSP_OK) {
            if (!borrowedArena) ei_free(sliceBuf);
            errMsg = "extract_mfe_per_slice_features failed";
            return false;
        }

        size_t n = outSize.rows * outSize.cols;
        if (n > SLICE_BUF_LEN || n > VM_NN_INPUT_FRAME_SIZE) {
            if (!borrowedArena) ei_free(sliceBuf);
            errMsg = "MFE slice output exceeded ring capacity";
            return false;
        }

        if (n > 0) {
            // extract_mfe_run_slice() rolls output_matrix backward and writes newest frames at the tail
            const float* src = sliceBuf + (SLICE_BUF_LEN - n);
            if (n < VM_NN_INPUT_FRAME_SIZE) {
                memmove(featureRing, featureRing + n, VM_NN_INPUT_FRAME_SIZE - n);
            }
            size_t dstOffset = VM_NN_INPUT_FRAME_SIZE - n;
            for (size_t i = 0; i < n; i++) {
                featureRing[dstOffset + i] = normalizeAndQuantizeMfe(src[i]);
            }
            featuresFilled += n;
            if (featuresFilled > VM_NN_INPUT_FRAME_SIZE) {
                featuresFilled = VM_NN_INPUT_FRAME_SIZE;
            }
        }

        // Release temporary MFE buffer BEFORE initializing TFLite tensor arena
        if (!borrowedArena) ei_free(sliceBuf);
        dspMs = (micros() - dspStartUs) / 1000UL;

        if (featuresFilled < VM_NN_INPUT_FRAME_SIZE) {
            return true; // Still warming up initial 1.0 s window
        }

        // Keep rolling feature ring intact while ignoring short non-speech blips.
        // Skip invoking the ~2.1s MobileNetV2 NN during silence so BLE/Serial stay instant.
        if (vadPeak < VM_MIN_SPEECH_PEAK) {
            static unsigned long lastQuietLog = 0;
            unsigned long now = millis();
            if (debugMode && (now - lastQuietLog >= 1000UL)) {
                lastQuietLog = now;
                Serial.print("[VAD idle] Peak: ");
                Serial.print(vadPeak);
                Serial.print(" < ");
                Serial.print(VM_MIN_SPEECH_PEAK);
                Serial.print(" | DSP: ");
                Serial.print(dspMs);
                Serial.println("ms (BLE responsive)");
            } else if (!debugMode && (now - lastQuietLog >= 3000UL)) {
                lastQuietLog = now;
                Serial.println("[Listening...] (Say \"light on\", \"light off\", \"fan on\", or \"fan off\")");
            }
            return true;
        }

        windowReady = true;
        Serial.print("[TinyML] Speech detected (Peak ");
        Serial.print(vadPeak);
        Serial.println(") - inferring...");
        uint32_t nnStartUs = micros();

        TfLiteStatus status = tflite_learn_1199994_9_init(&ei_aligned_calloc);
        if (status != kTfLiteOk) {
            tflite_learn_1199994_9_reset(&safeAlignedFree);
            static unsigned long lastHeapLog = 0;
            unsigned long now = millis();
            if (now - lastHeapLog >= 5000UL) {
                lastHeapLog = now;
                printHeapStats("pre-arena OOM");
            }
            errMsg = "tflite_learn_1199994_9_init failed (out of SRAM for arena)";
            return false;
        }

        TfLiteTensor inputTensor = {};
        if (tflite_learn_1199994_9_input(0, &inputTensor) != kTfLiteOk ||
            !inputTensor.data.int8 ||
            inputTensor.bytes != VM_NN_INPUT_FRAME_SIZE) {
            tflite_learn_1199994_9_reset(&safeAlignedFree);
            errMsg = "tflite input tensor mismatch";
            return false;
        }

        memcpy(inputTensor.data.int8, featureRing, VM_NN_INPUT_FRAME_SIZE);

        if (tflite_learn_1199994_9_invoke() != kTfLiteOk) {
            tflite_learn_1199994_9_reset(&safeAlignedFree);
            errMsg = "tflite_learn_1199994_9_invoke failed";
            return false;
        }

        TfLiteTensor outputTensor = {};
        if (tflite_learn_1199994_9_output(0, &outputTensor) != kTfLiteOk ||
            !outputTensor.data.int8 ||
            outputTensor.bytes < VM_LABEL_COUNT) {
            tflite_learn_1199994_9_reset(&safeAlignedFree);
            errMsg = "tflite output tensor mismatch";
            return false;
        }

        float outScale = (outputTensor.params.scale > 0.0f)
            ? outputTensor.params.scale
            : VM_OUTPUT_SCALE;
        int32_t outZero = outputTensor.params.zero_point;

        for (int i = 0; i < VM_LABEL_COUNT; i++) {
            outScores[i] = (static_cast<int32_t>(outputTensor.data.int8[i]) - outZero) * outScale;
        }

        tflite_learn_1199994_9_reset(&safeAlignedFree);
        nnMs = (micros() - nnStartUs) / 1000UL;
        if (!debugMode) {
            int topIdx = 0;
            for (int i = 1; i < VM_LABEL_COUNT; i++) {
                if (outScores[i] > outScores[topIdx]) topIdx = i;
            }
            Serial.print("[TinyML] Done in ");
            Serial.print(nnMs);
            Serial.print("ms (DSP ");
            Serial.print(dspMs);
            Serial.print("ms) | top: \"");
            Serial.print(VM_LABELS[topIdx]);
            Serial.print("\" ");
            Serial.print((int)(outScores[topIdx] * 100));
            Serial.println("%");
        }
        return true;
    }

public:
    VoiceRecognizer()
        : initialized(false)
        , confidenceThreshold(VM_CONFIDENCE_THRESHOLD)
        , lastCommandTime(0)
        , hasEmittedCommand(false)
        , lastWordLabel(-1)
        , lastWordTime(0)
        , hasHeardWord(false)
        , lastHeardTime(0)
        , featuresFilled(0)
        , peakIndex(0)
        , commandReady(false)
        , debugMode(false)
    {
        memset(featureRing, VM_INPUT_ZERO_POINT, sizeof(featureRing));
        clearPeaks();
    }

    // ========================================================================
    // LIFECYCLE
    // ========================================================================

    bool begin() {
        resetFeatureState();

        if (!audioCapture.begin(EI_CLASSIFIER_SLICE_SIZE)) {
            return false;
        }

        AudioCapture::clearOverrun();
        stitcher.reset();
        confidenceThreshold = VM_CONFIDENCE_THRESHOLD;
        clearPeaks();
        lastCommandTime     = 0;
        hasEmittedCommand   = false;
        lastWordLabel       = -1;
        lastWordTime        = 0;
        hasHeardWord        = false;
        lastHeardTime       = 0;
        commandReady        = false;
        initialized         = true;
        return true;
    }

    static void setYieldCallback(void (*cb)()) { ei_set_nn_yield_cb(cb); }
    static void printHeap(const char* tag) { printHeapStats(tag); }

    void end() {
        if (initialized) {
            audioCapture.end();
            stitcher.reset();
            initialized = false;
        }
    }

    // ========================================================================
    // MAIN UPDATE — call this every loop() iteration
    // ========================================================================

    void update() {
        if (!initialized) return;

        // Always expire stale stitched device words promptly even during silence/overruns
        stitcher.checkTimeout(millis());

        // Handle audio buffer overruns cleanly:
        // Reset rolling feature ring post-warmup so dropped slices do not
        // corrupt the 1.0 s sliding window with discontinuous audio frames.
        if (AudioCapture::hasOverrun()) {
            uint32_t count = AudioCapture::getOverrunCount();
            AudioCapture::clearOverrun();

            if (featuresFilled >= VM_NN_INPUT_FRAME_SIZE) {
                resetFeatureState();
                clearPeaks();

                static unsigned long lastOverrunWarnTime = 0;
                unsigned long now = millis();
                if (now - lastOverrunWarnTime >= 10000UL) {
                    lastOverrunWarnTime = now;
                    Serial.print("[TinyML Audio] Overrun (");
                    Serial.print(count);
                    Serial.println(" dropped) — reset window warmup.");
                }
            }
        }

        if (!audioCapture.isSliceReady()) return;

        // Snapshot completed buffer index before clearing buf_ready
        audioCapture.beginSliceRead();

        // Peak audio energy gate: measure signal volume in the slice and update rolling peak window
        int16_t slicePeak = audioCapture.getSlicePeak();
        recentPeaks[peakIndex] = slicePeak;
        peakIndex = (peakIndex + 1) % VM_SLICES_PER_WINDOW;

        int16_t vadPeak = 0;
        for (int i = 0; i < VM_SLICES_PER_WINDOW; i++) {
            if (recentPeaks[i] > vadPeak) vadPeak = recentPeaks[i];
        }

        signal_t signal;
        signal.total_length = audioCapture.getSliceSize();
        signal.get_data     = &AudioCapture::getSignalData;

        float rawScores[VM_LABEL_COUNT] = { 0 };
        bool windowReady = false;
        uint32_t dspMs = 0;
        uint32_t nnMs = 0;
        const char* errMsg = nullptr;

        if (!runLowMemInference(&signal, vadPeak, rawScores, windowReady, dspMs, nnMs, errMsg)) {
            static unsigned long lastErrTime = 0;
            unsigned long now = millis();
            if (now - lastErrTime >= 5000UL) {
                lastErrTime = now;
                Serial.print("[TinyML] ERR: ");
                Serial.println(errMsg ? errMsg : "inference failed");
            }
            return;
        }

        // Wait until rolling quantized MFE buffer has filled initial 99 frames (1.0 s)
        if (windowReady) {
            // Long non-CMSIS-NN inference inevitably drops slices; clear stale audio so the
            // next utterance gets a clean contiguous 1.0 s window instead of looping overrun resets.
            if (AudioCapture::hasOverrun()) {
                AudioCapture::clearOverrun();
                resetFeatureState();
                clearPeaks();
            }
            processResult(rawScores, dspMs, nnMs, vadPeak, slicePeak);
        }
    }

    // ========================================================================
    // COMMAND ACCESS & SENSITIVITY TUNING
    // ========================================================================

    bool hasCommand() const {
        return commandReady;
    }

    ParsedCommand getCommand() {
        commandReady = false;
        return pendingCommand;
    }

    void resetStitcher() {
        stitcher.reset();
    }

    bool isWaitingForAction() const {
        return stitcher.isWaitingForAction();
    }

    bool isInitialized() const { return initialized; }

    void setDebug(bool dbg) { debugMode = dbg; }
    bool isDebug() const { return debugMode; }

    void adjustThreshold(float delta) {
        confidenceThreshold += delta;
        if (confidenceThreshold < 0.45f) confidenceThreshold = 0.45f;
        if (confidenceThreshold > 0.95f) confidenceThreshold = 0.95f;
        Serial.print("[TinyML] Adjusted Word Confidence Threshold: ");
        Serial.print((int)(confidenceThreshold * 100));
        Serial.println("%");
    }

    float getThreshold() const { return confidenceThreshold; }

    void printThresholds() const {
        Serial.println("\n--- TinyML Voice Gating & Stitch Parameters (exp-33) ---");
        Serial.println("  Control Words:        \"fan\", \"light\", \"on\", \"off\"");
        Serial.println("  Stitched Commands:    \"light on\", \"light off\", \"fan on\", \"fan off\"");
        Serial.println("  Differentiation:      \"background_noise\", \"random\", \"silence\"");
        Serial.print("  Word Threshold:       "); Serial.print((int)(confidenceThreshold * 100)); Serial.println("%");
        Serial.print("  Separation Margin:    "); Serial.print((int)(VM_MIN_SEPARATION_MARGIN * 100)); Serial.println("%");
        Serial.print("  Max Non-Command Sum:  "); Serial.print((int)(VM_MAX_NON_CMD_SUM * 100)); Serial.println("% (noise + random + silence)");
        Serial.print("  Random Cancel Gate:   "); Serial.print((int)(VM_RANDOM_CANCEL_THRESHOLD * 100)); Serial.println("%");
        Serial.print("  VAD Energy Floor:     Peak >= "); Serial.println(VM_MIN_SPEECH_PEAK);
        Serial.print("  Same-Word Debounce:   "); Serial.print(VM_SAME_WORD_COOLDOWN_MS); Serial.println(" ms");
        Serial.print("  Word-Switch Gap:      "); Serial.print(VM_WORD_SWITCH_COOLDOWN_MS); Serial.println(" ms");
        Serial.print("  Stitch Timeout:       "); Serial.print(VM_STITCH_TIMEOUT_MS); Serial.println(" ms");
        Serial.print("  Post-Cmd Lockout:     "); Serial.print(VM_INFERENCE_COOLDOWN_MS); Serial.println(" ms");
        Serial.println("--------------------------------------------------------\n");
    }

private:
    // ========================================================================
    // RESULT PROCESSING & WORD-TO-COMMAND STITCHING
    // ========================================================================

    void processResult(const float rawScores[VM_LABEL_COUNT], uint32_t dspMs, uint32_t nnMs, int16_t vadPeak, int16_t slicePeak) {
        unsigned long now = millis();

        // Check stitch window timeout on every inference slice
        stitcher.checkTimeout(now);

        // Live debug stream (when toggled on with 'd' in Serial Monitor)
        if (debugMode) {
            Serial.print("[Raw] ");
            for (int i = 0; i < VM_LABEL_COUNT; i++) {
                Serial.print(VM_LABELS[i]);
                Serial.print(":");
                Serial.print((int)(rawScores[i] * 100));
                Serial.print("% ");
            }
            Serial.print("| VAD Peak: ");
            Serial.print(vadPeak);
            Serial.print(" (slice: ");
            Serial.print(slicePeak);
            Serial.print(") | Stitch: ");
            Serial.print(stitcher.isWaitingForAction() ? VM_LABELS[stitcher.getPendingDeviceLabel()] : "IDLE");
            Serial.print(" | DSP: ");
            Serial.print(dspMs);
            Serial.print("ms NN: ");
            Serial.print(nnMs);
            Serial.println("ms");
        }

        // Find top and runner-up explicitly among the 4 actionable command words:
        //   VM_LABEL_FAN (1), VM_LABEL_LIGHT (2), VM_LABEL_OFF (3), VM_LABEL_ON (4)
        // NOTE: index 0 is "background_noise" in exp-33, so we MUST NOT iterate 0..3!
        const int cmdWordIndices[4] = {
            VM_LABEL_FAN,
            VM_LABEL_LIGHT,
            VM_LABEL_OFF,
            VM_LABEL_ON
        };

        int   bestWord      = -1;
        float bestWordScore = 0.0f;
        float runnerUpScore = 0.0f;

        for (int k = 0; k < 4; k++) {
            int idx = cmdWordIndices[k];
            if (rawScores[idx] > bestWordScore) {
                runnerUpScore = bestWordScore;
                bestWordScore = rawScores[idx];
                bestWord      = idx;
            } else if (rawScores[idx] > runnerUpScore) {
                runnerUpScore = rawScores[idx];
            }
        }

        float noiseScore   = rawScores[VM_LABEL_BACKGROUND_NOISE];
        float randomScore  = rawScores[VM_LABEL_RANDOM];
        float silenceScore = rawScores[VM_LABEL_SILENCE];
        float nonCmdSum    = noiseScore + randomScore + silenceScore;

        // Post-command lockout: ignore trailing activations after emitting a full command
        if (hasEmittedCommand && (now - lastCommandTime < VM_INFERENCE_COOLDOWN_MS)) {
            return;
        }

        // If waiting for "on"/"off" and strong unrelated speech ("random") dominates, cancel pending device
        if (stitcher.isWaitingForAction() &&
            randomScore >= VM_RANDOM_CANCEL_THRESHOLD &&
            randomScore > bestWordScore) {
            stitcher.onRandomDetected(randomScore);
            return;
        }

        // Multi-tier acceptance gates for individual control words ("fan", "light", "on", "off")
        bool energyOk      = (vadPeak >= VM_MIN_SPEECH_PEAK);
        bool confidenceOk  = (bestWordScore >= confidenceThreshold);
        bool beatsNoise    = (bestWordScore > (noiseScore + 0.10f)) && (bestWordScore > (noiseScore * 2.0f));
        bool beatsRandom   = (bestWordScore > randomScore) && (bestWordScore > (randomScore * 1.5f));
        bool beatsSilence  = (bestWordScore > silenceScore) && (bestWordScore > (silenceScore * 1.5f));
        bool cleanSignal   = (nonCmdSum <= VM_MAX_NON_CMD_SUM);
        bool beatsRunnerUp = (bestWordScore >= (runnerUpScore + VM_MIN_SEPARATION_MARGIN));

        if (bestWord >= 0 && energyOk && confidenceOk &&
            beatsNoise && beatsRandom && beatsSilence && cleanSignal && beatsRunnerUp) {

            // Per-word debounce: block repeating the exact same word from the sliding window,
            // while allowing a different word (device -> action) quickly.
            if (hasHeardWord) {
                unsigned long minGap = (bestWord == lastWordLabel)
                    ? VM_SAME_WORD_COOLDOWN_MS
                    : VM_WORD_SWITCH_COOLDOWN_MS;
                if (now - lastWordTime < minGap) {
                    return;
                }
            }

            lastWordLabel = bestWord;
            lastWordTime  = now;
            hasHeardWord  = true;

            // Feed validated word into the two-word command stitcher
            ParsedCommand cmd;
            bool commandComplete = stitcher.feedWord(
                bestWord, bestWordScore, now, confidenceThreshold, cmd
            );

            if (commandComplete) {
                clearPeaks();
                pendingCommand    = cmd;
                commandReady      = true;
                lastCommandTime   = now;
                hasEmittedCommand = true;
                lastWordLabel     = -1;
                hasHeardWord      = false;

                Serial.println();
                Serial.print(">>> [COMMAND STITCHED] ");
                Serial.print(cmd.rawCommand);
                Serial.print(" | Peak: ");
                Serial.print(vadPeak);
                Serial.print(" | DSP: ");
                Serial.print(dspMs);
                Serial.print("ms, NN: ");
                Serial.print(nnMs);
                Serial.println("ms");
            }
            return;
        }

        // Real-time hearing feedback & gate diagnostics for word tuning
        if (bestWord >= 0 && bestWordScore >= 0.40f && (energyOk || debugMode) && (now - lastHeardTime > 600)) {
            lastHeardTime = now;
            Serial.print(">>> [Candidate] \"");
            Serial.print(VM_LABELS[bestWord]);
            Serial.print("\" ");
            Serial.print((int)(bestWordScore * 100));
            Serial.print("% | Gating check: ");

            if (!energyOk) {
                Serial.print("[Energy "); Serial.print(vadPeak); Serial.print(" < "); Serial.print(VM_MIN_SPEECH_PEAK); Serial.print("] ");
            }
            if (!confidenceOk) {
                Serial.print("[Conf "); Serial.print((int)(bestWordScore * 100));
                Serial.print("% < "); Serial.print((int)(confidenceThreshold * 100)); Serial.print("%] ");
            }
            if (!beatsNoise) {
                Serial.print("[Noise "); Serial.print((int)(noiseScore * 100)); Serial.print("%] ");
            }
            if (!beatsRandom) {
                Serial.print("[Random "); Serial.print((int)(randomScore * 100)); Serial.print("%] ");
            }
            if (!beatsSilence) {
                Serial.print("[Silence "); Serial.print((int)(silenceScore * 100)); Serial.print("%] ");
            }
            if (!cleanSignal) {
                Serial.print("[NonCmdSum "); Serial.print((int)(nonCmdSum * 100));
                Serial.print("% > "); Serial.print((int)(VM_MAX_NON_CMD_SUM * 100)); Serial.print("%] ");
            }
            if (!beatsRunnerUp) {
                Serial.print("[Margin "); Serial.print((int)((bestWordScore - runnerUpScore) * 100));
                Serial.print("% < "); Serial.print((int)(VM_MIN_SEPARATION_MARGIN * 100)); Serial.print("%] ");
            }
            Serial.println();
            return;
        }

        // Ambient listening heartbeat indicator
        static unsigned long lastListeningPrint = 0;
        if (!debugMode && (now - lastListeningPrint >= 3000) &&
            (!hasEmittedCommand || (now - lastCommandTime >= VM_INFERENCE_COOLDOWN_MS))) {
            lastListeningPrint = now;
            if (stitcher.isWaitingForAction()) {
                Serial.print("[Listening for \"on\"/\"off\" after \"");
                Serial.print(VM_LABELS[stitcher.getPendingDeviceLabel()]);
                Serial.println("\"...]");
            } else {
                Serial.println("[Listening...] (Say \"light on\", \"light off\", \"fan on\", or \"fan off\")");
            }
        }
    }
};

#else // !TINYML_MODEL_ENABLED

class VoiceRecognizer {
public:
    VoiceRecognizer() {}
    bool begin() { return false; }
    void end() {}
    void update() {}
    bool hasCommand() const { return false; }
    ParsedCommand getCommand() { return ParsedCommand(); }
    void resetStitcher() {}
    bool isWaitingForAction() const { return false; }
    bool isInitialized() const { return false; }
    void setDebug(bool dbg) { (void)dbg; }
    bool isDebug() const { return false; }
    static void setYieldCallback(void (*cb)()) { (void)cb; }
    static void printHeap(const char* tag) { (void)tag; }
    void adjustThreshold(float delta) { (void)delta; }
    float getThreshold() const { return 0.0f; }
    void printThresholds() const {}
};

#endif // TINYML_MODEL_ENABLED

inline void ei_printf(const char *format, ...) {
    static char buf[256];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    Serial.print(buf);
}

#endif // VOICE_RECOGNIZER_H
