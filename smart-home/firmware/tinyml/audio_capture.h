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
    static uint32_t    pdmReadMaxBytes;
    static bool        recordReady;
    static volatile uint8_t  readyBufIdx;
    static uint8_t           activeReadBuf;
    static volatile uint32_t overrunCount;

    // Small PDM DMA chunk size keeps PDMDoubleBuffer at 2 x 512 B (16 ms/IRQ @ 16 kHz)
    // instead of 2 x 4,000 B (saves ~7 KB SRAM and avoids realloc growth fragmentation).
    static constexpr uint32_t PDM_CHUNK_BYTES = 512;

    // PDM callback — ISR context, read straight into the active ping-pong buffer
    // to eliminate the separate 4,000 B intermediate sampleBuffer.
    static void pdmDataReadyCallback() {
        while (PDM.available() > 0) {
            int bytesAvailable = PDM.available();
            if (bytesAvailable > (int)pdmReadMaxBytes) {
                bytesAvailable = (int)pdmReadMaxBytes;
            }

            if (!recordReady) {
                int16_t discard[32];
                int chunk = bytesAvailable < (int)sizeof(discard) ? bytesAvailable : (int)sizeof(discard);
                chunk &= ~1;
                if (chunk <= 0 || PDM.read((char *)discard, chunk) <= 0) break;
                continue;
            }

            int spaceBytes = (int)((inference.n_samples - inference.buf_count) * sizeof(int16_t));
            int toRead = bytesAvailable < spaceBytes ? bytesAvailable : spaceBytes;
            toRead &= ~1; // preserve whole 16-bit samples
            if (toRead <= 0) break;

            int bytesRead = PDM.read(
                (char *)&inference.buffers[inference.buf_select][inference.buf_count],
                toRead
            );
            if (bytesRead <= 0) break;

            inference.buf_count += (uint32_t)(bytesRead / 2);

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
            inference.buffers[0] = nullptr;
            Serial.println("AudioCapture: Failed to allocate buffer 1");
            return false;
        }

        pdmReadMaxBytes = PDM_CHUNK_BYTES;

        inference.buf_select = 0;
        inference.buf_count  = 0;
        inference.n_samples  = sliceSize;
        inference.buf_ready  = 0;
        readyBufIdx          = 0;
        activeReadBuf        = 0;

        // Configure PDM (512 B matches DEFAULT_PDM_BUFFER_SIZE, avoiding realloc fragmentation)
        PDM.onReceive(pdmDataReadyCallback);
        PDM.setBufferSize(pdmReadMaxBytes);

        if (!PDM.begin(1, VM_SAMPLE_RATE_HZ)) {
            free(inference.buffers[0]);
            free(inference.buffers[1]);
            inference.buffers[0] = nullptr;
            inference.buffers[1] = nullptr;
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

    // Check if a slice is available (non-blocking)
    bool isSliceReady() const {
        return inference.buf_ready == 1;
    }

    // Snapshot completed buffer before clearing buf_ready (atomic against PDM ISR flip)
    void beginSliceRead() {
        noInterrupts();
        activeReadBuf = readyBufIdx;
        inference.buf_ready = 0;
        interrupts();
    }

    // Fast AC RMS + peak measurement (removes DC mean and ignores 1-sample clicks in VAD)
    void getSliceStats(int16_t& outPeak, int16_t& outRms) {
        int16_t *buf = inference.buffers[activeReadBuf];
        if (!buf || inference.n_samples == 0) {
            outPeak = 0;
            outRms = 0;
            return;
        }
        int32_t sum = 0;
        uint32_t count = 0;
        for (uint32_t i = 0; i < inference.n_samples; i += 4) {
            sum += buf[i];
            count++;
        }
        int32_t mean = count ? (sum / static_cast<int32_t>(count)) : 0;
        int32_t maxVal = 0;
        uint64_t sumSq = 0;
        for (uint32_t i = 0; i < inference.n_samples; i += 4) {
            int32_t v = static_cast<int32_t>(buf[i]) - mean;
            int32_t absVal = v < 0 ? -v : v;
            if (absVal > maxVal) maxVal = absVal;
            sumSq += static_cast<uint64_t>(static_cast<int64_t>(v) * v);
        }
        if (maxVal > 32767) maxVal = 32767;
        outPeak = static_cast<int16_t>(maxVal);
        outRms = count ? static_cast<int16_t>(sqrtf(static_cast<float>(sumSq) / static_cast<float>(count))) : 0;
    }

    int16_t getSlicePeak() {
        int16_t peak = 0, rms = 0;
        getSliceStats(peak, rms);
        return peak;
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
uint32_t    AudioCapture::pdmReadMaxBytes = 0;
bool        AudioCapture::recordReady  = false;
volatile uint8_t  AudioCapture::readyBufIdx   = 0;
uint8_t           AudioCapture::activeReadBuf = 0;
volatile uint32_t AudioCapture::overrunCount  = 0;

#endif // AUDIO_CAPTURE_H
