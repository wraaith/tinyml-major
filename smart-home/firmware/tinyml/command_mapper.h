/*
 * Command Mapper & Two-Word Command Stitcher Module
 * Stitches sequential single-word detections from exp-33 into 4 distinct
 * smart-home ParsedCommands while rejecting background noise / random / silence.
 *
 * Model (exp-33) Labels:
 *   0: "background_noise" -> Differentiation / rejected
 *   1: "fan"              -> Device word (Appliance 2: Fan, Pin 3)
 *   2: "light"            -> Device word (Appliance 1: Light, Pin 2)
 *   3: "off"              -> Action word (CMD_OFF)
 *   4: "on"               -> Action word (CMD_ON)
 *   5: "random"           -> Differentiation / rejected (strong hit cancels pending device)
 *   6: "silence"          -> Differentiation / rejected
 *
 * Stitched Commands (4 distinct control commands):
 *   "light" -> "on"   => CMD_ON  Appliance 1 (Light, 100%)
 *   "light" -> "off"  => CMD_OFF Appliance 1 (Light, 0%)
 *   "fan"   -> "on"   => CMD_ON  Appliance 2 (Fan,   100%)
 *   "fan"   -> "off"  => CMD_OFF Appliance 2 (Fan,   0%)
 */

#ifndef COMMAND_MAPPER_H
#define COMMAND_MAPPER_H

#include <Arduino.h>
#include "../command_parser.h"   // For ParsedCommand & CommandType
#include "voice_model.h"

// ============================================================================
// TWO-WORD COMMAND STITCHER STATE
// ============================================================================

enum StitchState {
    STITCH_IDLE,
    STITCH_WAIT_ACTION
};

// ============================================================================
// COMMAND MAPPER & STITCHER
// ============================================================================

class CommandMapper {
public:
    // Label category helpers
    static bool isDeviceLabel(int labelIndex) {
        return (labelIndex == VM_LABEL_LIGHT || labelIndex == VM_LABEL_FAN);
    }

    static bool isActionLabel(int labelIndex) {
        return (labelIndex == VM_LABEL_ON || labelIndex == VM_LABEL_OFF);
    }

    static bool isCommandWord(int labelIndex) {
        return isDeviceLabel(labelIndex) || isActionLabel(labelIndex);
    }

    static bool isNonCommandLabel(int labelIndex) {
        return (labelIndex == VM_LABEL_BACKGROUND_NOISE ||
                labelIndex == VM_LABEL_RANDOM ||
                labelIndex == VM_LABEL_SILENCE);
    }

    // Stitch a validated (deviceWord, actionWord) pair into one of the 4 distinct commands.
    // Returns true if a valid, actionable command was produced.
    static bool stitchPairToCommand(
        int deviceLabel,
        float deviceConf,
        int actionLabel,
        float actionConf,
        ParsedCommand& outCmd,
        float threshold = VM_CONFIDENCE_THRESHOLD
    ) {
        outCmd = ParsedCommand();   // Reset

        if (deviceConf < threshold || actionConf < threshold) {
            return false;
        }

        if (deviceLabel == VM_LABEL_LIGHT && actionLabel == VM_LABEL_ON) {
            outCmd.type = CMD_ON;
            outCmd.applianceId = 1;       // Appliance 1 = Light
            outCmd.intensity = 100;
            outCmd.valid = true;
            snprintf(outCmd.rawCommand, sizeof(outCmd.rawCommand),
                     "VOICE:light_on (%.0f%%/%.0f%%)", deviceConf * 100, actionConf * 100);
            return true;
        }

        if (deviceLabel == VM_LABEL_LIGHT && actionLabel == VM_LABEL_OFF) {
            outCmd.type = CMD_OFF;
            outCmd.applianceId = 1;       // Appliance 1 = Light
            outCmd.intensity = 0;
            outCmd.valid = true;
            snprintf(outCmd.rawCommand, sizeof(outCmd.rawCommand),
                     "VOICE:light_off (%.0f%%/%.0f%%)", deviceConf * 100, actionConf * 100);
            return true;
        }

        if (deviceLabel == VM_LABEL_FAN && actionLabel == VM_LABEL_ON) {
            outCmd.type = CMD_ON;
            outCmd.applianceId = 2;       // Appliance 2 = Fan
            outCmd.intensity = 100;
            outCmd.valid = true;
            snprintf(outCmd.rawCommand, sizeof(outCmd.rawCommand),
                     "VOICE:fan_on (%.0f%%/%.0f%%)", deviceConf * 100, actionConf * 100);
            return true;
        }

        if (deviceLabel == VM_LABEL_FAN && actionLabel == VM_LABEL_OFF) {
            outCmd.type = CMD_OFF;
            outCmd.applianceId = 2;       // Appliance 2 = Fan
            outCmd.intensity = 0;
            outCmd.valid = true;
            snprintf(outCmd.rawCommand, sizeof(outCmd.rawCommand),
                     "VOICE:fan_off (%.0f%%/%.0f%%)", deviceConf * 100, actionConf * 100);
            return true;
        }

        return false;
    }
};

// ============================================================================
// STATEFUL TWO-WORD STITCHER (Device -> Action within VM_STITCH_TIMEOUT_MS)
// ============================================================================

class CommandStitcher {
private:
    StitchState   state;
    int           pendingDeviceLabel;
    float         pendingDeviceConf;
    unsigned long pendingStartTime;

public:
    CommandStitcher()
        : state(STITCH_IDLE)
        , pendingDeviceLabel(-1)
        , pendingDeviceConf(0.0f)
        , pendingStartTime(0)
    {
    }

    void reset() {
        state = STITCH_IDLE;
        pendingDeviceLabel = -1;
        pendingDeviceConf = 0.0f;
        pendingStartTime = 0;
    }

    StitchState getState() const { return state; }
    bool isWaitingForAction() const { return state == STITCH_WAIT_ACTION; }
    int getPendingDeviceLabel() const { return pendingDeviceLabel; }

    // Expire pending device word if no "on"/"off" follows within VM_STITCH_TIMEOUT_MS
    void checkTimeout(unsigned long now) {
        if (state == STITCH_WAIT_ACTION && (now - pendingStartTime >= VM_STITCH_TIMEOUT_MS)) {
            Serial.print(">>> [Stitch] Timeout waiting for \"on\"/\"off\" after \"");
            if (pendingDeviceLabel >= 0 && pendingDeviceLabel < VM_LABEL_COUNT) {
                Serial.print(VM_LABELS[pendingDeviceLabel]);
            }
            Serial.println("\" - reset.");
            reset();
        }
    }

    // Cancel pending device word when strong unrelated speech ("random") is detected
    void onRandomDetected(float randomConf) {
        if (state == STITCH_WAIT_ACTION) {
            Serial.print(">>> [Stitch] Cancelled pending \"");
            if (pendingDeviceLabel >= 0 && pendingDeviceLabel < VM_LABEL_COUNT) {
                Serial.print(VM_LABELS[pendingDeviceLabel]);
            }
            Serial.print("\" (heard \"random\" ");
            Serial.print((int)(randomConf * 100));
            Serial.println("%)");
            reset();
        }
    }

    // Feed a validated command word ("fan", "light", "on", "off") into the stitcher.
    // Returns true and populates outCmd when a complete 2-word command is stitched.
    bool feedWord(int labelIndex, float confidence, unsigned long now, float threshold, ParsedCommand& outCmd) {
        // Expire stale pending device first
        checkTimeout(now);

        if (CommandMapper::isDeviceLabel(labelIndex)) {
            bool replacing = (state == STITCH_WAIT_ACTION && pendingDeviceLabel != labelIndex);
            state = STITCH_WAIT_ACTION;
            pendingDeviceLabel = labelIndex;
            pendingDeviceConf = confidence;
            pendingStartTime = now;

            Serial.print(">>> [Stitch] ");
            Serial.print(replacing ? "Switched device -> \"" : "Device heard: \"");
            Serial.print(VM_LABELS[labelIndex]);
            Serial.print("\" (");
            Serial.print((int)(confidence * 100));
            Serial.print("%) - say \"on\" or \"off\" within ");
            Serial.print(VM_STITCH_TIMEOUT_MS);
            Serial.println(" ms");
            return false;
        }

        if (CommandMapper::isActionLabel(labelIndex)) {
            if (state == STITCH_WAIT_ACTION) {
                int   devLabel = pendingDeviceLabel;
                float devConf  = pendingDeviceConf;
                reset();

                bool ok = CommandMapper::stitchPairToCommand(
                    devLabel, devConf, labelIndex, confidence, outCmd, threshold
                );
                if (ok) {
                    Serial.print(">>> [Stitch] Paired \"");
                    Serial.print(VM_LABELS[devLabel]);
                    Serial.print("\" (");
                    Serial.print((int)(devConf * 100));
                    Serial.print("%) + \"");
                    Serial.print(VM_LABELS[labelIndex]);
                    Serial.print("\" (");
                    Serial.print((int)(confidence * 100));
                    Serial.println("%)");
                }
                return ok;
            }

            // Orphan action word with no pending device word
            Serial.print(">>> [Stitch] Ignored \"");
            Serial.print(VM_LABELS[labelIndex]);
            Serial.print("\" (");
            Serial.print((int)(confidence * 100));
            Serial.print("%) - say \"light\" or \"fan\" first");
            Serial.println();
            return false;
        }

        return false;
    }
};

#endif // COMMAND_MAPPER_H
