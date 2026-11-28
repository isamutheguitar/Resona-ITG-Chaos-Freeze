# ITG Chaos Freeze (DSP)

<!--
  This README is the project's page in Creator Lab. Resona Lab uploads it with every
  release, so write it for players, not developers (developer notes go in DEVELOPING.md).
  Keep it current: when controls or behaviour change, update "Sound Modes" and "Controls".
  Images: put them in images/ and add a Markdown image link to a relative path such as images/screen.png.
  Comments like this one are not shown on the page.
-->

**Pack ID:** `org.itg.freeze-dsp`  
**Version:** `0.5.0` (Resona Module ABI 2 / 48 kHz Mono)  

![ITG Chaos Freeze DSP screen](images/screen.png)

A performance-focused **SpectralFreeze** & **Granular Pad / Destroy** Sound Module (`.rpk`) for **Resona Box**.  
Latches the incoming spectrum or grain buffer on trigger and drives two distinct expression-linked sonic worlds controlled via **MIDI CC #68** (`EXP` pedal), while preserving your real-time `48 kHz` dry instrument signal through a configurable **MIX** balance.

## Companion Box App

- **ITG Chaos Freeze** `0.5.0` (`org.itg.freeze-box`) — dedicated dual-mode `320×172` graphical Box App featuring live crystal waveform / granular particle visuals, centered pitch/character readouts, vertical `EXP` meter, `RGB` status LED sync, persistent settings, and external MIDI CC foot control (`#68`, `#80`, `#81`, `#82`).

## Sound Modes & Expression (`CC #68`) Mapping

| Mode | Latch Sound Engine | `EXP` (`0–2`: Bypass / Rest) | `EXP` (`3–127`: Continuous Blast / Destroy) | `SELECTOR` Click Range / Character |
| :--- | :--- | :--- | :--- | :--- |
| **Mode A: `SpectralFreeze`** | `24 kHz` Half-Band `1024-pt` phase-locked STFT magnitude hold (`Δf = 23.44 Hz`, 4x COLA) | Pure non-looping infinite sustain (`±0.0 st`, peak ROI phase lock) | **Spectral Pitch Blast**: polyphonic continuous upward pitch climb via 4-pt Hann-Sinc spectral shift | **`+24st MAX`** (+2 oct) ↔ **`+12st MAX`** (+1 oct) |
| **Mode B: `Granular Pad`** | 6-voice Hann-windowed granular sustain pad | Lush, steady ambient granular pad (`0%` destroy) | **Granular Destroy**: shorter grains, wider scatter jitter, pitch jumps & saturation | **`SOFT`** (musical shimmer) ↔ **`CHAOS`** (aggressive stutter/reverse glitch) |

## Controls (Standalone Module UI)

| Control | Gesture | Function | Range / Behavior |
| :--- | :--- | :--- | :--- |
| **SELECTOR** (Upper) | Turn | Switch **MODE** | `SpectralFreeze` (Mode A) ↔ `Granular Pad` (Mode B) |
| **SELECTOR** (Upper) | Click | Switch **DEPTH / CHAR** | Mode A: `+24st MAX` ↔ `+12st MAX`; Mode B: `SOFT` ↔ `CHAOS` |
| **CUSTOMIZE** (Lower) | Turn | Adjust **MIX** | `0%` – `100%` (`2%` steps, default `75%`) |
| **CUSTOMIZE** (Lower) | Click | **FREEZE** Latch | `BYPASS` ↔ `FROZEN` (zero-click fade-in / fade-out) |

## Parameters

| Index | Label | Range | Default | Unit | Description |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `0` | **FREEZE** | `0` – `1` | `0` | — | `0` = BYPASS/READY, `1` = FROZEN (Latch hold) |
| `1` | **MODE** | `0` – `1` | `0` | — | `0` = Mode A (`SpectralFreeze`), `1` = Mode B (`Granular Pad`) |
| `2` | **CHAR** | `0` – `1` | `0` | — | Depth/Character (`0` = `+24st`/`SOFT`, `1` = `+12st`/`CHAOS`) |
| `3` | **MIX** | `0` – `100` | `75` | `%` | Wet/dry balance while frozen (`100%` unity dry when bypassed) |
| `4` | **EXP** | `0` – `127` | `0` | — | Expression level (`0–2` rest/bypass, `3–127` continuous target modulation) |

## Architecture & Device Benchmarks

- **Sample Rate:** `48 kHz` (`MONO`, dry path `0`-sample latency)
- **SpectralFreeze Engine:** 31-tap linear-phase Half-Band (`48 ↔ 24 kHz`) + `35 Hz` HPF + pipelined `1024`-pt Real Radix-(4,4,2,4,4) STFT (`H = 256`, `4x` COLA Hann) with rolling background analysis (`fwd_slot0..4`) and peak-ROI rigid phase locking (`<= 64` peaks)
- **Granular Pad Buffer:** `16,384` samples in `int16_t` (`~341 ms`, `32 KB`)
- **Device Footprint (Resona Box FW `1.04`):** `52,944 B` Fast SRAM state, `28,416 B` code (`0` heap allocations), `cpu_percent = 6.1%`, `peak_percent = 15.3%`, `faults = 0`

## Building, Checking & Deploying

```powershell
resona-lab build .
resona-lab check .
resona-lab pack build .
```

To deploy `build/org-itg-freeze-dsp.rpk` into a connected Resona Box preset slot (e.g. Slot 46, 1-based `--request '{"preset":47,...}'`):

```powershell
resona-lab presets import --request '{\"preset\":47,\"path\":\"build\\\\org-itg-freeze-dsp.rpk\",\"run\":false}'
```
