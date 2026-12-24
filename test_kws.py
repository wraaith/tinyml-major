#!/usr/bin/env python3
"""
TinyML Keyword Spotting Live Test Monitor
Connects to Arduino Nano 33 BLE Sense (COM5 @ 115200 baud) and displays
live voice recognition results, energy gating, and appliance actuations.
"""

import sys
import time
import threading
import os

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    print("Error: pyserial is not installed. Run: pip install pyserial")
    sys.exit(1)

# ANSI Colors for Windows 10/11 terminals
GREEN = "\033[92m"
YELLOW = "\033[93m"
CYAN = "\033[96m"
RED = "\033[91m"
BOLD = "\033[1m"
RESET = "\033[0m"

def find_board_port(preferred="COM5"):
    ports = list(list_ports.comports())
    # 1. Explicit CLI override if provided
    if len(sys.argv) > 1 and sys.argv[1].upper().startswith("COM"):
        return sys.argv[1].upper()
    # 2. Check Arduino USB VID (0x2341 — Nano 33 BLE Sense Rev2)
    for p in ports:
        if p.vid == 0x2341:
            return p.device
    # 3. Check description keywords
    for p in ports:
        desc = (p.description or "").lower()
        if "arduino" in desc or "nano" in desc or "mbed" in desc:
            return p.device
    # 4. Check preferred port
    for p in ports:
        if p.device.upper() == preferred.upper():
            return p.device
    # 5. Fall back to single USB serial device if present
    usb_ports = [p for p in ports if "usb serial" in (p.description or "").lower()]
    if len(usb_ports) == 1:
        return usb_ports[0].device
    return preferred

def main():
    # Enable ANSI terminal colors on Windows
    os.system("")
    
    port = find_board_port("COM5")
    baud = 115200

    print(f"{CYAN}{BOLD}================================================================={RESET}")
    print(f"{CYAN}{BOLD}       TINYML KEYWORD SPOTTING (KWS) - LIVE CONSOLE TEST         {RESET}")
    print(f"{CYAN}{BOLD}================================================================={RESET}")
    print(f"{BOLD}Target Board:{RESET} Arduino Nano 33 BLE Sense on {YELLOW}{port}{RESET} @ {baud} baud")
    print(f"{BOLD}Voice Model:{RESET}  exp-33 (Full INT8, 1.0s window, 16 kHz mono, MFE, 2-word stitching)")
    print(f"{BOLD}Recognized Stitched Commands:{RESET}")
    print(f"  * {GREEN}\"light\" -> \"on\"{RESET}   -> Turns Light ON  (Appliance 1, Pin 2)")
    print(f"  * {GREEN}\"light\" -> \"off\"{RESET}  -> Turns Light OFF (Appliance 1, Pin 2)")
    print(f"  * {GREEN}\"fan\"   -> \"on\"{RESET}   -> Turns Fan ON    (Appliance 2, Pin 3)")
    print(f"  * {GREEN}\"fan\"   -> \"off\"{RESET}  -> Turns Fan OFF   (Appliance 2, Pin 3)")
    print(f"\n{BOLD}Hotkeys (type in this window & press Enter):{RESET}")
    print(f"  {YELLOW}d{RESET} : Toggle raw inference score stream")
    print(f"  {YELLOW}+{RESET} : Make threshold stricter (+2%)")
    print(f"  {YELLOW}-{RESET} : Make threshold more sensitive (-2%)")
    print(f"  {YELLOW}t{RESET} : Print current gating parameters")
    print(f"  {YELLOW}s{RESET} : Print appliance status")
    print(f"  {YELLOW}h{RESET} : Show full menu")
    print(f"  {RED}Ctrl+C{RESET} to quit")
    print(f"{CYAN}================================================================={RESET}\n")

    try:
        ser = serial.Serial(port, baud, timeout=0.1)
    except Exception as e:
        print(f"{RED}Failed to open {port}: {e}{RESET}")
        print("Make sure no other program (Arduino Serial Monitor, etc.) has the port open.")
        input("\nPress Enter to exit...")
        sys.exit(1)

    time.sleep(1.0)
    # Drain initial buffer
    ser.reset_input_buffer()
    # Request parameters
    ser.write(b't\n')

    running = True

    def reader_thread():
        while running:
            try:
                line = ser.readline().decode('utf-8', errors='replace')
                if not line:
                    continue
                clean_line = line.strip()
                if not clean_line:
                    continue

                # Highlight voice detection & stitching events
                if ">>> [VOICE RECOGNIZED]" in clean_line or ">>> [COMMAND STITCHED]" in clean_line:
                    print(f"\n{GREEN}{BOLD}{'#'*65}{RESET}")
                    print(f"{GREEN}{BOLD}  {clean_line}{RESET}")
                    print(f"{GREEN}{BOLD}{'#'*65}{RESET}\n")
                elif ">>> [Stitch]" in clean_line:
                    print(f"{CYAN}{clean_line}{RESET}")
                elif "COMMAND TRIGGERED" in clean_line or "[TinyML Heard]" in clean_line or "[INSTRUCTED COMMAND RECOGNIZED]" in clean_line:
                    print(f"{GREEN}{BOLD}{clean_line}{RESET}")
                elif "[Listening...]" in clean_line:
                    print(f"\033[90m{clean_line}{RESET}")
                elif "[Candidate]" in clean_line:
                    print(f"{YELLOW}{clean_line}{RESET}")
                elif "[SUCCESS]" in clean_line:
                    print(f"{CYAN}{BOLD}  {clean_line}{RESET}\n")
                elif "[SafetyManager]" in clean_line:
                    print(f"{YELLOW}{clean_line}{RESET}")
                elif "WARNING" in clean_line or "ERROR" in clean_line:
                    print(f"{RED}{clean_line}{RESET}")
                else:
                    print(clean_line)
            except Exception:
                break

    t = threading.Thread(target=reader_thread, daemon=True)
    t.start()

    print(f"{GREEN}>> Listening for speech... Speak into the board microphone now! <<{RESET}\n")

    try:
        while True:
            cmd = input()
            if cmd:
                ser.write((cmd + '\n').encode('utf-8'))
    except KeyboardInterrupt:
        print(f"\n{YELLOW}Stopping KWS monitor...{RESET}")
    finally:
        running = False
        ser.close()
        print("Serial port closed. Done.")

if __name__ == "__main__":
    main()

