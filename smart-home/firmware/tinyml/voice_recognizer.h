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
#include "voice_model.h"

#if TINYML_MODEL_ENABLED
    // Edge Impulse SDK settings — must be defined before inferencing header
    // EIDSP_QUANTIZE_FILTERBANK=1 saves ~10 KB RAM (important for exp-33's arena)
    #define EIDSP_QUANTIZE_FILTERBANK              1
    #define EI_CLASSIFIER_SLICES_PER_MODEL_WINDOW  VM_SLICES_PER_WINDOW

    #include <exp-33_inferencing.h>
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

    // Result accumulation — track initial fill period
    int             sliceCounter;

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
        , sliceCounter(-(VM_SLICES_PER_WINDOW))
        , peakIndex(0)
        , commandReady(false)
        , debugMode(false)
    {
        clearPeaks();
    }

    // ========================================================================
    // LIFECYCLE
    // ========================================================================

    bool begin() {
        run_classifier_init();

        if (!audioCapture.begin(EI_CLASSIFIER_SLICE_SIZE)) {
            return false;
        }

        AudioCapture::clearOverrun();
        stitcher.reset();
        confidenceThreshold = VM_CONFIDENCE_THRESHOLD;
        sliceCounter        = -(VM_SLICES_PER_WINDOW);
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
        // Reset rolling classifier state post-warmup so dropped slices do not
        // corrupt the 1.0 s sliding window with discontinuous audio frames.
        if (AudioCapture::hasOverrun()) {
            uint32_t count = AudioCapture::getOverrunCount();
            AudioCapture::clearOverrun();

            if (sliceCounter >= 0) {
                run_classifier_init();
                sliceCounter = -(VM_SLICES_PER_WINDOW);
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

        ei_impulse_result_t result = {0};
        EI_IMPULSE_ERROR err = run_classifier_continuous(&signal, &result, false);

        if (err != EI_IMPULSE_OK) {
            static unsigned long lastErrTime = 0;
            unsigned long now = millis();
            if (now - lastErrTime >= 5000UL) {
                lastErrTime = now;
                Serial.print("[TinyML] ERR: run_classifier_continuous failed (code ");
                Serial.print((int)err);
                Serial.println(")");
                if (err == EI_IMPULSE_TFLITE_ARENA_ALLOC_FAILED || err == EI_IMPULSE_ALLOC_FAILED) {
                    Serial.println("[TinyML] HINT: Out of SRAM for tensor arena (exp-33 arena is 162-173 KB on 256 KB MCU).");
                }
            }
            return;
        }

        sliceCounter++;

        // Wait until circular rolling buffer has filled initial slices
        if (sliceCounter >= 0) {
            processResult(result, vadPeak, slicePeak);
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

    void processResult(const ei_impulse_result_t& result, int16_t vadPeak, int16_t slicePeak) {
        unsigned long now = millis();

        // Check stitch window timeout on every inference slice
        stitcher.checkTimeout(now);

        // Raw scores from current slice (7 classes)
        float rawScores[VM_LABEL_COUNT];
        for (int i = 0; i < VM_LABEL_COUNT; i++) {
            rawScores[i] = result.classification[i].value;
        }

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
            Serial.print(result.timing.dsp);
            Serial.print("ms NN: ");
            Serial.print(result.timing.classification);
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
                Serial.print(result.timing.dsp);
                Serial.print("ms, NN: ");
                Serial.print(result.timing.classification);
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
