// Copyright (C) 2026 Isamu Sam (isamutheguitar)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program. If not, see <https://www.gnu.org/licenses/>.
// dsp.h: static state (<56 KB) and public entry points for ITG Chaos Freeze DSP.
#ifndef DSP_H
#define DSP_H

#include <stdint.h>
#include "params.h"

struct GranularVoice {
    float pos;
    float inc;
    float phase;
    float phase_inc;
    bool active;
};

struct Dsp {
    // Capture buffer for Mode B Granular Pad & Destroy (~341 ms at 48 kHz, int16_t -> 32 KB)
    static constexpr uint32_t kCapSize = 16384u;
    static constexpr uint32_t kCapMask = kCapSize - 1u;
    static constexpr uint32_t kNumGrains = 6u;

    // Mode A SpectralFreeze: 24 kHz Half-Band + 1024-pt Real STFT (H = 256, 4x COLA Hann)
    static constexpr uint32_t kSpecN = 1024u;
    static constexpr uint32_t kSpecHalf = kSpecN / 2u;   // 512 complex bins
    static constexpr uint32_t kSpecH = 256u;             // 10.67 ms hop @ 24 kHz (= 512 @ 48 kHz)
    static constexpr uint32_t kMaxPeaks = 64u;
    static constexpr uint32_t kHbBuf = 32u;

    float sample_rate;

    // Parameters (retained across dsp_reset)
    bool frozen;
    uint32_t mode;      // 0: SpectralFreeze, 1: Granular Pad
    uint32_t char_sel;  // 0: +24st / SOFT, 1: +12st / CHAOS
    float mix_pct;      // 0..100 %
    float exp_cc;       // 0..127

    // Mode B capture buffer
    int16_t capture_buf[kCapSize];  // 32,768 bytes
    uint32_t cap_write;
    uint32_t freeze_anchor;
    bool was_frozen;

    // Smoothers & envelopes (click-free switching & zipper-free EXP)
    float freeze_env;
    float freeze_atk;
    float freeze_rel;
    float wet_mix;
    float dry_mix;
    float smooth_exp_norm;
    float smooth_exp_coeff;
    float mode_xfade;       // 0 = SpectralFreeze, 1 = Granular Pad
    float mode_xfade_step;

    // 31-tap linear-phase Half-Band decimator/interpolator (48 kHz <-> 24 kHz)
    float hb_dec_hist[kHbBuf];
    float hb_int_hist[16];
    uint32_t hb_dec_wr;
    uint32_t hb_dec_phase;
    uint32_t hb_int_wr;
    float hpf_b0, hpf_b1, hpf_b2, hpf_a1, hpf_a2;
    float hpf_z1, hpf_z2;

    // SpectralFreeze 24 kHz ring & shared 512-pt complex FFT work buffers
    int16_t spec_in_ring[kSpecN];       // 2,048 bytes
    uint32_t spec_in_wr;
    uint32_t spec_hop_pos;              // 0..255 @ 24 kHz (drives deterministic 8-slot pipeline)
    uint32_t spec_stage_done;           // Bitmask of executed slots in current hop

    float fft_re[kSpecHalf];            // 2,048 bytes
    float fft_im[kSpecHalf];            // 2,048 bytes

    // Background rolling spectral analysis (zero-spike O(1) latch capture)
    float bg_mag[kSpecHalf + 1u];       // 2,052 bytes
    int16_t bg_prev_ph[kSpecHalf + 1u]; // 1,026 bytes (Q13 radians)
    int16_t bg_cur_ph[kSpecHalf + 1u];  // 1,026 bytes (Q13 radians)
    float bg_rms;
    uint32_t bg_frames_ready;

    // Latched SpectralFreeze snapshot
    float frz_mag[kSpecHalf + 1u];      // 2,052 bytes
    int16_t frz_base_ph[kSpecHalf + 1u];// 1,026 bytes (Q13 radians)
    uint8_t frz_owner[kSpecHalf + 1u];  // 513 bytes (peak index 0..kMaxPeaks-1)
    float frz_peak_ph[kMaxPeaks];       // 256 bytes
    float frz_peak_adv[kMaxPeaks];      // 256 bytes
    uint16_t frz_peak_bin[kMaxPeaks];   // 128 bytes
    uint32_t frz_num_peaks;
    float frz_out_scale;
    float frz_ratio_cur;

    // Synthesis overlap-add & single active 256-sample 24 kHz output hop
    float ola[kSpecN];                  // 4,096 bytes
    uint32_t ola_pos;
    float out_hop[kSpecH];              // 1,024 bytes
    float last_hb_sample;

    // Mode B Granular Pad & Destroy voices
    GranularVoice grains[kNumGrains];
    uint32_t grain_spawn_cnt;
    float gran_fb_z;
    float gran_lpf_z;

    // Deterministic PRNG (reseeded on dsp_reset)
    uint32_t rng;

    // Lock-free telemetry for standalone UI
    uint32_t tel_frozen;
    uint32_t tel_mode;
    uint32_t tel_char;
    uint32_t tel_mix;
    uint32_t tel_exp_cc;
};

void dsp_init(Dsp &d, float sample_rate = 48000.0f);
void dsp_reset(Dsp &d);
void dsp_param(Dsp &d, uint32_t index, float value);
void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames);

#endif
