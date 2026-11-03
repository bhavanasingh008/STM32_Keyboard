# -*- coding: utf-8 -*-
"""
Play the STM32 touchscreen piano through the PC speakers over USB CDC.

The firmware sends one short line per event on the USB CDC virtual COM port:
    ON <freq>\r\n   when a key is pressed   (e.g. "ON 440")
    OFF\r\n         when the key is released

This script reads those lines and synthesizes a clean sine tone locally with
sounddevice. CDC is just a data pipe - the PC makes the actual sound.

Requires:  pip install pyserial numpy sounddevice
"""

import sys
import threading

import numpy as np
import serial
import serial.tools.list_ports
import sounddevice as sd

# ST's default USB CDC identity (STMicroelectronics Virtual COM Port).
ST_VID, ST_PID = 0x0483, 0x5740

RATE = 44100          # PC output sample rate
GAIN = 0.25           # master volume (0..1), keep some headroom
RAMP_MS = 6           # per-note fade in/out to avoid clicks

# ----------------------------------------------------------------------------
# Find the CDC port. Pass a COM name on the command line to override, e.g.:
#     python Keyboard_USB_CDC.py COM23
# NOTE: this is the *USB* virtual COM port, NOT the ST-LINK UART (COM17).
# ----------------------------------------------------------------------------
def find_port():
    if len(sys.argv) > 1:
        return sys.argv[1]
    for p in serial.tools.list_ports.comports():
        if p.vid == ST_VID and p.pid == ST_PID:
            print(f"Found STM32 CDC port: {p.device}  ({p.description})")
            return p.device
    print("Could not auto-detect the STM32 CDC port. Available ports:")
    for p in serial.tools.list_ports.comports():
        print(f"   {p.device}  vid={p.vid} pid={p.pid}  {p.description}")
    print("Re-run with the right port, e.g.:  python Keyboard_USB_CDC.py COM23")
    sys.exit(1)

PORT = find_port()
ser = serial.Serial(PORT, 115200, timeout=0.05)   # baud is ignored on a VCP

# ----------------------------------------------------------------------------
# Shared synth state (written by the reader thread, read by the audio callback)
# ----------------------------------------------------------------------------
lock = threading.Lock()
freq = 0.0            # current note frequency in Hz
target_amp = 0.0      # 1.0 while a key is held, 0.0 when released
phase = 0.0           # running sine phase, kept continuous across blocks
amp = 0.0             # current (ramped) amplitude
running = True

def audio_cb(outdata, frames, time_info, status):
    """Generate the next block of audio. Vectorized - no per-sample Python."""
    global phase, amp
    with lock:
        f = freq
        ta = target_amp

    # Phase for each sample in this block, continued from the last block.
    inc = 2.0 * np.pi * f / RATE
    ph = phase + inc * np.arange(1, frames + 1)
    wave = np.sin(ph).astype(np.float32)
    phase = float(ph[-1] % (2.0 * np.pi))

    # Linear amplitude ramp from the current amp to the target over, at most,
    # RAMP_MS worth of samples - this removes the click at note on/off.
    ramp_len = max(1, int(RATE * RAMP_MS / 1000))
    step = 1.0 / ramp_len
    if ta > amp:
        env = np.minimum(amp + step * np.arange(1, frames + 1), ta)
    elif ta < amp:
        env = np.maximum(amp - step * np.arange(1, frames + 1), ta)
    else:
        env = np.full(frames, amp, dtype=np.float32)
    amp = float(env[-1])

    outdata[:, 0] = (GAIN * env.astype(np.float32)) * wave

def reader():
    """Read ON/OFF lines from the CDC port and update the synth state."""
    global freq, target_amp
    while running:
        try:
            line = ser.readline().decode(errors="ignore").strip()
        except Exception:
            break
        if not line:
            continue
        if line.startswith("ON"):
            parts = line.split()
            if len(parts) >= 2:
                try:
                    f = float(parts[1])
                except ValueError:
                    continue
                with lock:
                    freq = f
                    target_amp = 1.0
                print(f"♪  {f:.0f} Hz")
        elif line.startswith("OFF"):
            with lock:
                target_amp = 0.0

t = threading.Thread(target=reader, daemon=True)
t.start()
try:
    with sd.OutputStream(channels=1, samplerate=RATE,
                         callback=audio_cb, blocksize=128, latency="low"):
        input("Playing the piano through the PC - press Enter to stop\n")
finally:
    running = False
    ser.close()
