/*
 * Audio Capture Module
 * PDM microphone driver with double-buffered recording
 * for continuous Edge Impulse inference.
 *
 * Hardware: Arduino Nano 33 BLE Sense on-board PDM mic
 * Based on Edge Impulse nano_ble33_sense_microphone_continuous example
 */

#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <Arduino.h>
#include <PDM.h>
#include "voice_model.h"

// ============================================================================
// DOUBLE-BUFFER INFERENCE STRUCTURE
// ============================================================================

typedef struct {
    int16_t *buffers[2];        // Two ping-pong buffers
    volatile uint8_t buf_select; // Which buffer is currently being filled (accessed in ISR)
    volatile uint8_t buf_ready;  // Set to 1 when a buffer is full
    uint32_t buf_count;         // Current sample count in active buffer
    uint32_t n_samples;         // Target samples per buffer (slice size)
} inference_t;

// ============================================================================
// AUDIO CAPTURE CLASS
// ============================================================================

class AudioCapture {
private:
    static inference_t inference;
    static int16_t*    sampleBuffer;
    static uint32_t    pdmReadMaxBytes;
    static bool        recordReady;
    static volatile uint8_t  readyBufIdx;
    static uint8_t           activeReadBuf;
    static volatile uint32_t overrunCount;

    // PDM callback — ISR context, keep it fast
    static void pdmDataReadyCallback() {
        while (PDM.available() > 0) {
            int bytesAvailable = PDM.available();
            if (bytesAvailable > (int)pdmReadMaxBytes) {
                bytesAvailable = (int)pdmReadMaxBytes;
            }

            int bytesRead = PDM.read((char *)sampleBuffer, bytesAvailable);
            if (bytesRead <= 0) break;

            if (!recordReady) continue;

            int samplesRead = bytesRead / 2; // 16-bit samples
            for (int i = 0; i < samplesRead; i++) {
                inference.buffers[inference.buf_select][inference.buf_count++] = sampleBuffer[i];

                if (inference.buf_count >= inference.n_samples) {
                    if (inference.buf_ready == 1) {
                        overrunCount++;
                    }
                    readyBufIdx = inference.buf_select;
                    inference.buf_select ^= 1;   // Swap buffer
                    inference.buf_count = 0;
                    inference.buf_ready = 1;
                }
            }
        }
    }

public:
    // Start PDM capture for continuous inference
    bool begin(uint32_t sliceSize) {
        // Allocate double buffers
        inference.buffers[0] = (int16_t *)malloc(sliceSize * sizeof(int16_t));
        if (!inference.buffers[0]) {
            Serial.println("AudioCapture: Failed to allocate buffer 0");
            return false;
        }

        inference.buffers[1] = (int16_t *)malloc(sliceSize * sizeof(int16_t));
        if (!inference.buffers[1]) {
            free(inference.buffers[0]);
            Serial.println("AudioCapture: Failed to allocate buffer 1");
            return false;
        }

        // Temp buffer sized to half-slice PDM DMA chunk (saves RAM vs full slice)
        uint32_t halfSlice = sliceSize >> 1;
        if (halfSlice == 0) halfSlice = 1;
        pdmReadMaxBytes = halfSlice * sizeof(int16_t);
        sampleBuffer = (int16_t *)malloc(pdmReadMaxBytes);
        if (!sampleBuffer) {
            free(inference.buffers[0]);
            free(inference.buffers[1]);
            Serial.println("AudioCapture: Failed to allocate sample buffer");
            return false;
        }

        inference.buf_select = 0;
        inference.buf_count  = 0;
        inference.n_samples  = sliceSize;
        inference.buf_ready  = 0;
        readyBufIdx          = 0;
        activeReadBuf        = 0;

        // Configure PDM
        PDM.onReceive(pdmDataReadyCallback);
        PDM.setBufferSize(pdmReadMaxBytes);  // Matches Edge Impulse official continuous example (half slice)

        if (!PDM.begin(1, VM_SAMPLE_RATE_HZ)) {
            Serial.println("AudioCapture: PDM.begin() failed!");
            return false;
        }

        PDM.setGain(VM_PDM_GAIN);

        recordReady = true;

        Serial.println("AudioCapture: Initialized");
        Serial.print("  - Sample rate: ");
        Serial.print(VM_SAMPLE_RATE_HZ);
        Serial.println(" Hz");
        Serial.print("  - Slice size:  ");
        Serial.print(sliceSize);
        Serial.println(" samples");

        return true;
    }

    // Block until a full audio slice is ready.
    // Returns false if an overrun was detected.
    bool waitForSlice() {
        bool ret = true;

        if (inference.buf_ready == 1) {
            // Overrun — previous buffer was not consumed in time
            Serial.println("AudioCapture: WARNING buffer overrun");
            ret = false;
        }

        while (inference.buf_ready == 0) {
            delay(1);
        }

        inference.buf_ready = 0;
        return ret;
    }

    // Check if a slice is available (non-blocking)
    bool isSliceReady() const {
        return inference.buf_ready == 1;
    }

    // Snapshot completed buffer before clearing buf_ready (prevents ISR pointer flip mid-read)
    void beginSliceRead() {
        activeReadBuf = readyBufIdx;
        inference.buf_ready = 0;
    }

    void endSliceRead() {
        // Slice buffer remains pinned at activeReadBuf until next beginSliceRead()
    }

    // Consume the ready flag (backward-compatible wrapper around beginSliceRead)
    void consumeSlice() {
        beginSliceRead();
    }

    // Get pointer to the pinned completed buffer
    int16_t* getReadyBuffer() {
        return inference.buffers[activeReadBuf];
    }

    // Fast peak audio amplitude measurement (subsampled across slice for VAD energy gate)
    int16_t getSlicePeak() {
        int16_t *buf = inference.buffers[activeReadBuf];
        if (!buf) return 0;
        int16_t maxVal = 0;
        for (uint32_t i = 0; i < inference.n_samples; i += 8) {
            int32_t v = buf[i];
            int32_t absVal = v < 0 ? -v : v;
            if (absVal > 32767) absVal = 32767;
            if (absVal > maxVal) maxVal = (int16_t)absVal;
        }
        return maxVal;
    }

    // Edge Impulse signal callback — streaming int16 → float conversion.
    // Uses unnormalized int16 range (-32768 to 32767) to match Edge Impulse training audio ingestion.
    static int getSignalData(size_t offset, size_t length, float *out_ptr) {
        // Read from the pinned completed buffer snapshot
        int16_t *buf = inference.buffers[activeReadBuf];
        for (size_t i = 0; i < length; i++) {
            out_ptr[i] = (float)buf[offset + i];
        }
        return 0;
    }

    // Shut down PDM and free memory
    void end() {
        recordReady = false;
        PDM.end();
        if (inference.buffers[0]) { free(inference.buffers[0]); inference.buffers[0] = nullptr; }
        if (inference.buffers[1]) { free(inference.buffers[1]); inference.buffers[1] = nullptr; }
        if (sampleBuffer) { free(sampleBuffer); sampleBuffer = nullptr; }
        Serial.println("AudioCapture: Stopped");
    }

    // Expose slice size for signal_t
    uint32_t getSliceSize() const { return inference.n_samples; }

    static uint32_t getOverrunCount() { return overrunCount; }
    static bool hasOverrun() { return overrunCount > 0; }
    static void clearOverrun() { overrunCount = 0; }
};

// Static member definitions
inference_t AudioCapture::inference = {};
int16_t*    AudioCapture::sampleBuffer = nullptr;
uint32_t    AudioCapture::pdmReadMaxBytes = 0;
bool        AudioCapture::recordReady  = false;
volatile uint8_t  AudioCapture::readyBufIdx   = 0;
uint8_t           AudioCapture::activeReadBuf = 0;
volatile uint32_t AudioCapture::overrunCount  = 0;

#endif // AUDIO_CAPTURE_H
