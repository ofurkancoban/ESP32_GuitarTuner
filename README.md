# ESP32 Guitar Tuner (S3 Touch LCD 1.46)

A high-performance Guitar Tuner optimized for ESP32-S3 with 1.46" Touch LCD.
Uses AMDF (Average Magnitude Difference Function) with Reverse Logic to securely detect low notes without harmonic jumping.

## Features
- **Accurate Physics:** Weighted needle movement for realistic analog feel.
- **Reverse Search:** Scans from Deep->High to prioritize fundamental frequencies (Fixes A2/D3 errors).
- **Sub-Harmonic Remap:** Special logic for A2 (110Hz), D3 (147Hz), G3 (196Hz), and B3 (247Hz) to ensure stability.
- **Sustain Tolerance:** Dynamic Alpha smoothing allows accurate tracking even as the note decays.
- **Sleep Mode:** Double tap anywhere to sleep/wake.

## Hardware
- **Board:** ESP32-S3-Touch-LCD-1.46
- **Mic:** I2S Microphone (ES7210 or similar on-board)
- **Display:** SPD2010 206x206 Round LCD

## Build Instructions
1. Initialize ESP-IDF (v5.x recommended).
2. `idf.py build`
3. `idf.py flash monitor`

## Usage
- **AUTO Mode Check 6 Strings:** E2, A2, D3, G3, B3, E4.
- **Green Knob:** Perfect Tune (+- 2 cents).
- **Cyan Text:** Holding/Locked.
- **Red Text:** Tighten/Loosen guidance.
