/*
 * BLE Service & TinyML Voice Controller - Main Entry Point
 * Smart Home Appliance Controller
 *
 * Hardware: Arduino Nano 33 BLE Sense (Rev2 compatible)
 * Architecture: Modular firmware with separated concerns
 */

#include <ArduinoBLE.h>
#include "ble_serial.h"
#include "command_parser.h"
#include "appliance_controller.h"
#include "safety_manager.h"
#include "tinyml/voice_recognizer.h"

// ============================================================================
// GLOBAL INSTANCES
// ============================================================================

BLESerial bleSerial;
CommandParser cmdParser;
ApplianceController applianceCtrl;
SafetyManager safetyMgr;
VoiceRecognizer voiceRecognizer;

// Forward declarations
void handleSerialCommands();
void processCommand(ParsedCommand& cmd);
void setupBLE();
void handleBLECommands();
void serviceNonVoiceTasks();

// ============================================================================
// BLE STATE SYNC & SAFETY MANAGER CALLBACKS
// ============================================================================

void notifyBLEApplianceState(int applianceId) {
  if (!BLE.connected()) return;
  Appliance* app = applianceCtrl.getAppliance(applianceId);
  if (!app) return;

  bleSerial.print("Appliance ");
  bleSerial.print(app->id);
  bleSerial.print(": ");
  bleSerial.print(app->isOn ? "ON (" : "OFF (");
  bleSerial.print(app->intensity);
  bleSerial.println("%)");
}

void notifyBLELoadState() {
  if (!BLE.connected()) return;
  bleSerial.print("LOAD:");
  bleSerial.print(safetyMgr.getTotalCurrentDraw());
  bleSerial.print(",");
  bleSerial.print(MAX_TOTAL_CURRENT_MA);
  bleSerial.println(safetyMgr.isUsingPhysicalSensor() ? ",SENSOR" : ",EST");
}

bool suppressShutoffNotify = false;

void onSafetyShutoff(int applianceId) {
  Serial.print("[SafetyManager] Forcing Appliance ");
  Serial.print(applianceId);
  Serial.println(" OFF");
  applianceCtrl.turnOff(applianceId);
  if (!suppressShutoffNotify) {
    notifyBLEApplianceState(applianceId);
    notifyBLELoadState();
    bleSerial.print("ALERT: Safety shutoff on Appliance ");
    bleSerial.println(applianceId);
  }
}

bool checkApplianceState(int applianceId) {
  Appliance* app = applianceCtrl.getAppliance(applianceId);
  return app ? app->isOn : false;
}

bool checkApplianceSafe(int applianceId) {
  return safetyMgr.isSafeToActuate(applianceId);
}

// ============================================================================
// SETUP
// ============================================================================

void setup() {
  // Initialize debug serial (timeout after 3s for headless operation)
  Serial.begin(115200);
  unsigned long serialStart = millis();
  while (!Serial && millis() - serialStart < 3000);

  Serial.println();
  Serial.println("========================================================");
  Serial.println("    SMART HOME CONTROLLER - TINYML VOICE TEST MODE      ");
  Serial.println("========================================================");

  // Wire safety callbacks before begin()
  safetyMgr.setShutoffCallback(onSafetyShutoff);
  safetyMgr.setStateCallback(checkApplianceState);

  // Initialize subsystems
  safetyMgr.begin();
  applianceCtrl.setSafetyCheckCallback(checkApplianceSafe);
  applianceCtrl.begin();
  applianceCtrl.setBLESerial(&bleSerial);
  cmdParser.begin();
  setupBLE();

  // Initialize TinyML voice recognition
#if TINYML_MODEL_ENABLED
  Serial.println("[TinyML] Initializing Voice Recognition pipeline...");
  if (!voiceRecognizer.begin()) {
    Serial.println("[TinyML] WARNING: Voice recognition failed to initialize!");
    Serial.println("  -> BLE control is still available");
  } else {
    voiceRecognizer.setYieldCallback(serviceNonVoiceTasks);
    voiceRecognizer.setDebug(false); // Live hearing feedback is automatic; press 'd' for raw stream
    Serial.println("[TinyML] Voice Recognition: ACTIVE & LISTENING (Two-Word Stitching)");
    Serial.print("[TinyML] Model: ");
    Serial.print(VM_PROJECT_NAME);
    Serial.print(" (");
    Serial.print(VM_SAMPLE_RATE_HZ);
    Serial.print(" Hz, ");
    Serial.print(VM_SAMPLE_LENGTH_MS);
    Serial.print(" ms window, ");
    Serial.print(VM_DSP_TYPE);
    Serial.println(", INT8)");
    Serial.println("[TinyML] Stitched Commands: \"light on\", \"light off\", \"fan on\", \"fan off\"");
    Serial.println("[TinyML] Differentiation Classes: background_noise, random, silence");
    Serial.print("[TinyML] Gating: Word Conf >= ");
    Serial.print((int)(VM_CONFIDENCE_THRESHOLD * 100));
    Serial.print("%, Margin >= ");
    Serial.print((int)(VM_MIN_SEPARATION_MARGIN * 100));
    Serial.print("%, VAD Peak >= ");
    Serial.print(VM_MIN_SPEECH_PEAK);
    Serial.print(", Stitch Window: ");
    Serial.print(VM_STITCH_TIMEOUT_MS);
    Serial.print(" ms, Lockout: ");
    Serial.print(VM_INFERENCE_COOLDOWN_MS);
    Serial.println(" ms");
    Serial.println("[Help] '+' / '-' tune threshold, 't' params, 'd' stream scores, 'h' menu");
  }
#else
  Serial.println("[TinyML] Voice model disabled (no active model loaded).");
  Serial.println("  -> BLE & USB Serial control are active");
#endif

  Serial.println("========================================================\n");
}

// ============================================================================
// MAIN LOOP
// ============================================================================

void serviceNonVoiceTasks() {
  static bool inService = false;
  if (inService) return;
  inService = true;

  // Update BLE serial TX/RX buffers
  bleSerial.update();

  // Check BLE connection status
  static bool wasConnected = false;
  bool isConnected = BLE.connected();

  if (isConnected && !wasConnected) {
    Serial.println("[BLE] Central device connected!");
  } else if (!isConnected && wasConnected) {
    Serial.println("[BLE] Central device disconnected. Re-advertising...");
    BLE.advertise();
  }
  wasConnected = isConnected;

  if (isConnected) {
    handleBLECommands();
  }

  // Handle USB Serial inputs from computer (test commands)
  handleSerialCommands();

  // Run safety checks periodically
  safetyMgr.loop();

  inService = false;
}

void loop() {
  // Keep BLE, Serial, and safety active at all times
  serviceNonVoiceTasks();

  // ---- TinyML Voice Recognition ----
  voiceRecognizer.update();

  if (voiceRecognizer.hasCommand()) {
    ParsedCommand voiceCmd = voiceRecognizer.getCommand();

    // Execute the 4 distinct stitched commands explicitly:
    //   "light on"  -> CMD_ON  Appliance 1
    //   "light off" -> CMD_OFF Appliance 1
    //   "fan on"    -> CMD_ON  Appliance 2
    //   "fan off"   -> CMD_OFF Appliance 2
    Appliance* targetApp = applianceCtrl.getAppliance(voiceCmd.applianceId);
    Serial.print("\n>>> [VOICE RECOGNIZED] ");
    Serial.print(voiceCmd.rawCommand);
    if (targetApp) {
      bool wantsOn  = (voiceCmd.type == CMD_ON);
      bool wantsOff = (voiceCmd.type == CMD_OFF);
      if ((wantsOn && targetApp->isOn) || (wantsOff && !targetApp->isOn)) {
        Serial.print(" (Appliance ");
        Serial.print(voiceCmd.applianceId);
        Serial.print(" already ");
        Serial.print(targetApp->isOn ? "ON" : "OFF");
        Serial.print(")");
      }
    }
    Serial.println();

    // Feed through the same safety-validated pipeline as BLE commands
    processCommand(voiceCmd);
  }
}

// ============================================================================
// BLE SETUP
// ============================================================================

void setupBLE() {
  if (!BLE.begin()) {
    Serial.println("[BLE] ERROR: BLE initialization failed!");
    while (1);
  }

  BLE.setLocalName("SmartHomeCtrl");
  BLE.setDeviceName("SmartHomeCtrl");

  bleSerial.begin();
  BLE.advertise();

  Serial.println("[BLE] Advertising as 'SmartHomeCtrl'");
}

// ============================================================================
// BLE COMMAND HANDLING
// ============================================================================

void handleBLECommands() {
  while (bleSerial.available()) {
    char c = bleSerial.read();
    ParsedCommand* cmd = cmdParser.processChar(c);

    if (cmd != nullptr) {
      Serial.print("[BLE CMD] ");
      Serial.println(cmd->rawCommand);
      processCommand(*cmd);
      cmdParser.reset();
    }
  }
}

// ============================================================================
// USB SERIAL COMMAND HANDLING (Interactive Diagnostics)
// ============================================================================

void handleSerialCommands() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r' || c == '\n') continue;

    if (c == 'd' || c == 'D') {
      bool newState = !voiceRecognizer.isDebug();
      voiceRecognizer.setDebug(newState);
      Serial.print("\n[Diagnostic] Live score streaming: ");
      Serial.println(newState ? "ENABLED" : "MUTED");
    } else if (c == '1') {
      Serial.println("\n[Manual Test] Actuating Appliance 1 (Light) ON");
      ParsedCommand cmd;
      cmd.type = CMD_ON; cmd.applianceId = 1; cmd.intensity = 100; cmd.valid = true;
      snprintf(cmd.rawCommand, sizeof(cmd.rawCommand), "SERIAL:light_on");
      processCommand(cmd);
    } else if (c == '0') {
      Serial.println("\n[Manual Test] Actuating Appliance 1 (Light) OFF");
      ParsedCommand cmd;
      cmd.type = CMD_OFF; cmd.applianceId = 1; cmd.intensity = 0; cmd.valid = true;
      snprintf(cmd.rawCommand, sizeof(cmd.rawCommand), "SERIAL:light_off");
      processCommand(cmd);
    } else if (c == '2') {
      Serial.println("\n[Manual Test] Actuating Appliance 2 (Fan) ON");
      ParsedCommand cmd;
      cmd.type = CMD_ON; cmd.applianceId = 2; cmd.intensity = 100; cmd.valid = true;
      snprintf(cmd.rawCommand, sizeof(cmd.rawCommand), "SERIAL:fan_on");
      processCommand(cmd);
    } else if (c == 'f' || c == 'F') {
      Serial.println("\n[Manual Test] Actuating Appliance 2 (Fan) OFF");
      ParsedCommand cmd;
      cmd.type = CMD_OFF; cmd.applianceId = 2; cmd.intensity = 0; cmd.valid = true;
      snprintf(cmd.rawCommand, sizeof(cmd.rawCommand), "SERIAL:fan_off");
      processCommand(cmd);
    } else if (c == 's' || c == 'S') {
      Serial.println("\n--- Current Appliance Status ---");
      for (int i = 1; i <= MAX_APPLIANCES; i++) {
        Appliance* a = applianceCtrl.getAppliance(i);
        if (a) {
          Serial.print("  Appliance "); Serial.print(i);
          Serial.print(" (Pin "); Serial.print(a->pin); Serial.print("): ");
          Serial.print(a->isOn ? "ON" : "OFF");
          Serial.print(" | Intensity: "); Serial.print(a->intensity); Serial.println("%");
        }
      }
      Serial.print("  Total Load: "); Serial.print(safetyMgr.getTotalCurrentDraw());
      Serial.print(" / "); Serial.print(MAX_TOTAL_CURRENT_MA);
      Serial.println(safetyMgr.isUsingPhysicalSensor() ? " mA (SENSOR)" : " mA (EST)");
      Serial.print("  Emergency Lock: "); Serial.println(safetyMgr.isEmergencyActive() ? "ACTIVE" : "OK");
      Serial.print("  BLE TX Dropped: "); Serial.print(bleSerial.getDroppedBytes()); Serial.println(" bytes");
      Serial.print("  Voice Init: "); Serial.print(voiceRecognizer.isInitialized() ? "YES" : "NO");
      Serial.print(" | Word Thresh: "); Serial.print((int)(voiceRecognizer.getThreshold() * 100));
      Serial.print("% | Gain: "); Serial.print(voiceRecognizer.getGain());
      Serial.print(" | NoiseFloor: "); Serial.println(voiceRecognizer.getNoiseFloor());
      VoiceRecognizer::printHeap("status");
      Serial.println("--------------------------------\n");
    } else if (c == 'c' || c == 'C') {
      ParsedCommand cmd;
      cmd.type = CMD_CLEAR_EMERGENCY; cmd.valid = true;
      snprintf(cmd.rawCommand, sizeof(cmd.rawCommand), "SERIAL:reset_emergency");
      processCommand(cmd);
    } else if (c == 'r' || c == 'R') {
      voiceRecognizer.resetStitcher();
      Serial.println("[TinyML] Voice stitcher reset to IDLE.");
    } else if (c == '+') {
      voiceRecognizer.adjustThreshold(0.02f);
    } else if (c == '-') {
      voiceRecognizer.adjustThreshold(-0.02f);
    } else if (c == 'G') {
      voiceRecognizer.adjustGain(4);
    } else if (c == 'g') {
      voiceRecognizer.adjustGain(-4);
    } else if (c == 't' || c == 'T') {
      voiceRecognizer.printThresholds();
    } else if (c == 'h' || c == 'H' || c == '?') {
      Serial.println("\n================ Serial Test Commands ================");
      Serial.println("  'd' - Toggle live model inference score streaming");
      Serial.println("  '+' - Increase voice threshold by +2% (stricter)");
      Serial.println("  '-' - Decrease voice threshold by -2% (more sensitive)");
      Serial.println("  'G' - Increase PDM mic gain by +4 (+2 dB)");
      Serial.println("  'g' - Decrease PDM mic gain by -4 (-2 dB)");
      Serial.println("  't' - Print current TinyML gating parameters");
      Serial.println("  'r' - Reset pending two-word voice stitcher");
      Serial.println("  '1' - Turn Appliance 1 (Light) ON");
      Serial.println("  '0' - Turn Appliance 1 (Light) OFF");
      Serial.println("  '2' - Turn Appliance 2 (Fan) ON");
      Serial.println("  'f' - Turn Appliance 2 (Fan) OFF");
      Serial.println("  'c' - Clear emergency safety lock");
      Serial.println("  's' - Print all appliances, load & BLE status");
      Serial.println("  'h' - Show this menu");
      Serial.println("======================================================\n");
    }
  }
}

// ============================================================================
// COMMAND PROCESSING PIPELINE
// ============================================================================

void processCommand(ParsedCommand& cmd) {
  // Stage 1: Validate command
  if (!safetyMgr.validateCommand(cmd)) {
    Serial.println("  -> [REJECTED] Safety validation failed");
    bleSerial.println("ERROR: Command rejected by safety manager");
    return;
  }

  // Stage 2: Trigger or clear safety manager emergency state
  if (cmd.type == CMD_EMERGENCY_STOP) {
    voiceRecognizer.resetStitcher();
    suppressShutoffNotify = true;
    safetyMgr.triggerEmergency();
    suppressShutoffNotify = false;
  } else if (cmd.type == CMD_CLEAR_EMERGENCY) {
    safetyMgr.clearEmergency();
  }

  // Stage 3: Execute command
  bool success = applianceCtrl.execute(cmd);

  // Stage 4: Send response & feedback
  if (success) {
    bleSerial.println("OK");
    if (cmd.type == CMD_CLEAR_EMERGENCY) {
      bleSerial.println("ALERT_CLEAR: Emergency lock cleared");
    }
    if (cmd.type == CMD_ON || cmd.type == CMD_OFF ||
        cmd.type == CMD_DIM || cmd.type == CMD_TOGGLE) {
      notifyBLEApplianceState(cmd.applianceId);
      notifyBLELoadState();
    } else if (cmd.type == CMD_SCENE || cmd.type == CMD_EMERGENCY_STOP ||
               cmd.type == CMD_STATUS || cmd.type == CMD_CLEAR_EMERGENCY) {
      if (cmd.type != CMD_STATUS) {
        for (int i = 1; i <= MAX_APPLIANCES; i++) {
          notifyBLEApplianceState(i);
        }
      }
      notifyBLELoadState();
    }
    Serial.print("  -> [SUCCESS] Actuated: ");
    Serial.println(cmd.rawCommand);
  } else {
    bleSerial.println("ERROR: Execution failed");
    Serial.println("  -> [FAILED] Execution rejected or hardware lock");
  }
}
