# ITG Chaos Freeze (Box App)

<!--
  This README is the project's page in Creator Lab. Resona Lab uploads it with every
  release, so write it for players, not developers.
  Images: put them in images/ and add a Markdown image link to a relative path such as images/screen.png.
-->

**App ID:** `org.itg.freeze-box`  
**DSP Dependency:** `org.itg.freeze-dsp` (`0.5.0`)  
**Version:** `0.5.1` (Resona Platform API 1)  

![ITG Chaos Freeze Box App screen](images/screen.png)

A dedicated performance Box App for **Resona Box** combining latching **SpectralFreeze** & **Granular Pad** sustain with dynamic **Expression Pedal (`MIDI CC #68`)** target switching, live waveform/particle visuals, persistent preferences, and front-panel **RGB LED** status feedback.

## Setup

1. Install **`org-itg-freeze-dsp.rpk` (`0.5.0`)** into Resona Box storage (Packs / Presets).
2. Install **`org-itg-freeze-box.rpk` (`0.5.1`)** as the active Box App.
3. On startup, the App automatically binds `org.itg.freeze-dsp` (`0.5.0`) and restores your saved `MODE`, Depth/Character, and `MIX` preferences.

## Two Modes & EXP (`CC #68`) Integration

### Mode A: `SpectralFreeze` × `PITCH BLAST`
- **Latch ON:** Freezes the averaged `24 kHz` `1024-pt` STFT magnitude spectrum with peak-ROI phase locking (`4x` COLA OLA), producing an organic, repeat-free sustainer pad while your `48 kHz` dry guitar plays cleanly alongside it.
- **EXP `0–2` (Bypass Zone):** Pure non-looping freeze (`+0.0 st`).
- **EXP `3–127` (Pitch Blast):** Continuously shifts harmonics skyward in 125 smooth steps via 4-pt Hann-Sinc spectral resampling. Click **SELECTOR** to toggle **`+24ST MAX`** (+2 octaves) or **`+12ST MAX`** (+1 octave).

### Mode B: `Granular Pad` × `GRANULAR DESTROY`
- **Latch ON:** Builds an evolving ambient pad from 6 overlapping Hann-windowed audio grains.
- **EXP `3–127` (Granular Destroy):** Sweeps grain shortening, random buffer scatter, pitch modulation, saturation, and feedback simultaneously. Click **SELECTOR** to toggle:
  - **`SOFT`**: Musical shoegaze octave/5th shimmer and drifting ambient cloud.
  - **`CHAOS`**: Rapid micro-stutter bursts, jagged pitch jumps, reverse grains, and gritty saturation.

## Hardware Encoders, RGB LED & MIDI Controls

### Box Encoders
| Control | Gesture | Function | Range / Behavior |
| :--- | :--- | :--- | :--- |
| **SELECTOR** (Upper) | Turn | Switch **MODE** | `SpectralFreeze` ↔ `Granular Pad` |
| **SELECTOR** (Upper) | Click | Switch **DEPTH / CHAR** | Mode A: `+24ST MAX` ↔ `+12ST MAX`; Mode B: `SOFT` ↔ `CHAOS` |
| **CUSTOMIZE** (Lower) | Turn | Adjust **MIX** | `0%` – `100%` (`2%` step, default `75%`) |
| **CUSTOMIZE** (Lower) | Click | **FREEZE** Latch | 1st click = `FROZEN / ACTIVE`; 2nd click = `READY / BYPASS` |

### Status RGB LED
- **Standby (`BYPASS`):** Slow **Red** blink.
- **Frozen (`SpectralFreeze`):** **Cyan** solid — shifts brighter/icier toward white-cyan as `EXP` increases.
- **Frozen (`Granular Pad`):** **Amber / Magenta** — shifts toward magenta with dynamic breathing pulse as `EXP` destruction increases.

### MIDI CC Mapping
- **CC `#68`** (or `#11`, `0–127`): **EXP Pedal** (`0–2` rest/0%, `3–127` continuous Blast / Destroy)
- **CC `#80`** (`>= 64`): **FREEZE Latch Toggle** (works with external latching or momentary switches like NEXFOOT)
- **CC `#81`**: **Mode Select** (`0–63` = `SpectralFreeze`, `64–127` = `Granular Pad`)
- **CC `#82`**: **Depth / Character Select** (`0–63` = `+24st` / `SOFT`, `64–127` = `+12st` / `CHAOS`)

## Building & Deploying

1. Build, check, and import **`org.itg.freeze-dsp` (`0.5.0`)** into the Resona Box sound module bank first (see `../itg_freeze_dsp/README.md`).
2. Build and install **`ITG Chaos Freeze` (`0.5.1`)**:

```powershell
resona-lab app build .
resona-lab app install .
```
