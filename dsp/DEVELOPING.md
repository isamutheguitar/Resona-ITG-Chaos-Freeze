# ITG Chaos Freeze DSP (`0.5.0`) — Developer Notes

A Resona Sound Module (`org.itg.freeze-dsp`) in C++ for Resona Box (`rv32imafdc`, `48 kHz` Mono) and Resona Lab host simulation.

| File | What it is |
| :--- | :--- |
| `src/dsp.cpp`, `src/dsp.h` | **The DSP engine:** `SpectralFreeze` (31-tap HB `48 ↔ 24 kHz`, 35 Hz HPF, pipelined 1024-pt Real Radix-(4,4,2,4,4) STFT, peak-ROI phase lock, 4-pt Hann-Sinc spectral Pitch Blast) + `Granular Pad` (6 Hann-windowed grains + soft saturation/LPF feedback). All LUTs (`twid_cos/sin`, `hann`, `kernel`, `kHalfSin`) live in `constexpr` `.rodata`. |
| `src/params.h` | Parameter contract (`FREEZE`, `MODE`, `CHAR`, `MIX`, `EXP`). Choice strings: `SpectralFreeze` / `Granular Pad`. |
| `src/ui.cpp`, `src/ui.h` | Standalone `320×172` module UI and encoder gestures. |
| `src/main.cpp` | `resona_module` ABI v2 export (`org.itg.freeze-dsp`, `"0.5.0"`). |
| `resona.project.json` | Project metadata (`version: "0.5.0"`, `api: 1`). |

## Build & Verification Rules

- Zero heap allocation, zero runtime `libm` calls, no C standard library beyond Resona SDK headers (`docs/resona/packs.md`).
- Keep per-callback DSP work pipelined across the `8`-slot `24 kHz` hop schedule (`fwd_slot0..4`, `syn_slot0..5`) with **zero synchronous IFFT/FFT warmup inside `trigger_freeze_capture()`** so latch transitions stay spike-free inside the `5,333`-tick hardware callback budget.
- Verify any DSP change with:

```powershell
resona-lab build .
resona-lab check .
resona-lab pack build .
```
