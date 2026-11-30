# Resona-ITG-Chaos-Freeze

<p align="left">
  <img src="box/images/cover.jpg" alt="ITG Chaos Freeze Cover" width="220" />
  <img src="box/images/screen.png" alt="ITG Chaos Freeze Box App" width="409" />
</p>

Polyphonic **SpectralFreeze** sustainer and **Granular Pad / Destroy** **DSP Sound Module** and **Resona Box App** for the **LIVTRA Resona Box**.

Captures incoming audio into a phase-locked `1024`-pt real STFT freeze (`SpectralFreeze`, zero repeating loop artifacts) or a 6-voice Hann-windowed granular cloud (`Granular Pad`), paired with **MIDI CC #68** expression pedal control (`Spectral Pitch Blast` up to `+24st` or `Granular Destroy` `SOFT` / `CHAOS`), configurable `MIX`, `RGB` LED feedback, persistent settings, and external MIDI control.

---

## Repository Structure

```text
Resona-ITG-Chaos-Freeze/
├── dsp/       # Sound Module (org.itg.freeze-dsp v0.5.0)
├── box/       # Companion Box App (org.itg.freeze-box v0.5.1)
└── LICENSE    # GNU General Public License v3.0
```

- **DSP Sound Module (`dsp/`)**: See [`dsp/README.md`](dsp/README.md) for parameter mappings (`FREEZE`, `MODE`, `CHAR`, `MIX`, `EXP`), standalone UI controls, and device benchmarks.
- **Box App (`box/`)**: See [`box/README.md`](box/README.md) for encoder controls, `SpectralFreeze` / `Granular Pad` mode workflows, `RGB` LED states, and MIDI CC configuration (`#68`, `#80`, `#81`, `#82`).

---

## Building from Source

Requires **LIVTRA Creator Lab (`resona-lab`)** with SDK Platform API 1 (`RBX1` target):

```powershell
# 1. Build & Check DSP Sound Module (.rpk)
cd dsp
resona-lab build .
resona-lab check .
resona-lab pack build .

# 2. Build Companion Box App (.rpk)
cd ../box
resona-lab app build .
```

Install `org-itg-freeze-dsp.rpk` into the Resona Box preset bank first, then install `org-itg-freeze-box.rpk` onto your Resona Box.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [`LICENSE`](LICENSE) for the complete license text.  
Built against the [Resona SDK](https://github.com/LIVTRA-Audio/resona-sdk) (GPL-3.0).
