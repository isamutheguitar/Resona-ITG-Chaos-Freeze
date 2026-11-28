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
// dsp.cpp: ITG Chaos Freeze DSP engine (SpectralFreeze + Pitch Blast & Granular Pad + Destroy).
#include "dsp.h"
#include <resona/math.h>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;
constexpr float kQ13Scale = 32767.0f / kPi;
constexpr float kQ13Inv = kPi / 32767.0f;

// Compile-time half-sine LUT sin(pi * u) for u in [0, 1] (257 entries in .rodata)
constexpr float ct_sin_halfpi(float x)
{
    const float x2 = x * x;
    return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f *
               (1.0f - x2 / 72.0f * (1.0f - x2 / 110.0f * (1.0f - x2 / 156.0f))))));
}

struct HalfSineLut {
    float table[257];
    constexpr HalfSineLut() : table{}
    {
        for (int i = 0; i <= 256; ++i) {
            const float u = static_cast<float>(i) / 256.0f;
            const float x = (u <= 0.5f) ? (u * 2.0f * kHalfPi) : ((1.0f - u) * 2.0f * kHalfPi);
            table[i] = ct_sin_halfpi(x);
        }
    }
};

// Compile-time 1024-pt cos/sin LUT + 1024-pt Hann LUT + 65x4 Hann-Sinc LUT in .rodata (0 B SRAM!)
struct SpecLuts {
    float twid_cos[Dsp::kSpecN];
    float twid_sin[Dsp::kSpecN];
    float hann[Dsp::kSpecN];
    float kernel[65][4];

    static constexpr float ct_sin(float ang)
    {
        // Map ang in [0, 2*pi] cleanly via quadrant reflection into [0, pi/2]
        if (ang <= kHalfPi) return ct_sin_halfpi(ang);
        if (ang <= kPi) return ct_sin_halfpi(kPi - ang);
        if (ang <= kPi + kHalfPi) return -ct_sin_halfpi(ang - kPi);
        return -ct_sin_halfpi(kTwoPi - ang);
    }

    static constexpr float ct_cos(float ang)
    {
        float a = ang + kHalfPi;
        if (a >= kTwoPi) a -= kTwoPi;
        return ct_sin(a);
    }

    constexpr SpecLuts() : twid_cos{}, twid_sin{}, hann{}, kernel{}
    {
        for (uint32_t k = 0u; k < Dsp::kSpecN; ++k) {
            const float ang = kTwoPi * static_cast<float>(k) / static_cast<float>(Dsp::kSpecN);
            twid_cos[k] = ct_cos(ang);
            twid_sin[k] = ct_sin(ang);
            hann[k] = 0.5f * (1.0f - twid_cos[k]);
        }
        for (int fi = 0; fi <= 64; ++fi) {
            const float f = static_cast<float>(fi) / 64.0f;
            float w[4]{};
            float wsum = 0.0f;
            for (int di = 0; di < 4; ++di) {
                const float u = static_cast<float>(di - 1) - f;
                const float au = (u < 0.0f) ? -u : u;
                float kw = 0.0f;
                if (au < 1e-5f) {
                    kw = 1.0f;
                } else if (au < 2.0f) {
                    const float pu = kPi * au;
                    // pu in (0, 2*pi)
                    const float sinc = ct_sin(pu) / pu;
                    const float win = 0.5f * (1.0f + ct_cos(0.5f * pu));
                    kw = sinc * win;
                }
                w[di] = kw;
                wsum += kw;
            }
            const float inv = (wsum > 1e-6f) ? (1.0f / wsum) : 1.0f;
            kernel[fi][0] = w[0] * inv;
            kernel[fi][1] = w[1] * inv;
            kernel[fi][2] = w[2] * inv;
            kernel[fi][3] = w[3] * inv;
        }
    }
};

constexpr HalfSineLut kHalfSin{};
constexpr SpecLuts kSpecLuts{};

// 31-tap linear-phase Half-band FIR odd coefficients (d = 1, 3, ..., 15; center tap = 0.5f, -83 dB stopband)
constexpr float kHbOddCoeffs[8] = {
    +0.314279478f,
    -0.094608472f,
    +0.046055479f,
    -0.023693174f,
    +0.011515419f,
    -0.004882708f,
    +0.001596846f,
    -0.000262868f,
};

inline float clampf(float x, float lo, float hi)
{
    if (!(x == x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}

inline float absf(float x)
{
    return (x < 0.0f) ? -x : x;
}

inline float wrap_pi(float a)
{
    while (a >= kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}

inline int16_t rad_to_q13(float a)
{
    const float w = wrap_pi(a);
    const int32_t q = static_cast<int32_t>(w * kQ13Scale + (w >= 0.0f ? 0.5f : -0.5f));
    if (q > 32767) return 32767;
    if (q < -32767) return -32767;
    return static_cast<int16_t>(q);
}

inline float q13_to_rad(int16_t q)
{
    return static_cast<float>(q) * kQ13Inv;
}

inline float fast_atan2f(float y, float x)
{
    const float ax = absf(x);
    const float ay = absf(y);
    if (ax < 1e-12f && ay < 1e-12f) return 0.0f;
    const float mn = ax < ay ? ax : ay;
    const float mx = ax > ay ? ax : ay;
    const float a = mn / mx;
    const float s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = kHalfPi - r;
    if (x < 0.0f) r = kPi - r;
    if (y < 0.0f) r = -r;
    return r;
}

inline void lut_sincos(float angle_rad, float &out_c, float &out_s)
{
    constexpr float kScale = static_cast<float>(Dsp::kSpecN) / kTwoPi;
    constexpr uint32_t kMask = Dsp::kSpecN - 1u;
    const float scaled = angle_rad * kScale;
    const int32_t ii = static_cast<int32_t>(scaled + (scaled >= 0.0f ? 0.5f : -0.5f));
    const uint32_t idx = static_cast<uint32_t>(ii) & kMask;
    out_c = kSpecLuts.twid_cos[idx];
    out_s = kSpecLuts.twid_sin[idx];
}

// Fast smooth half-sine envelope sin(pi * u) for u in [0, 1]
inline float lut_half_sine(float u)
{
    const float c = clampf(u, 0.0f, 1.0f) * 256.0f;
    const uint32_t idx = static_cast<uint32_t>(c);
    if (idx >= 256u) return 0.0f;
    const float frac = c - static_cast<float>(idx);
    return kHalfSin.table[idx] + (kHalfSin.table[idx + 1u] - kHalfSin.table[idx]) * frac;
}

// Fast Hann window 0.5 * (1 - cos(2*pi*u)) = sin^2(pi * u)
inline float lut_hann(float u)
{
    const float s = lut_half_sine(u);
    return s * s;
}

// Fast smooth 2^x valid over [-2.5, +2.5] octaves for real-time pitch ratio without libm
inline float fast_exp2f_oct(float x)
{
    x = clampf(x, -2.5f, 2.5f);
    int i = static_cast<int>(x + (x >= 0.0f ? 0.5f : -0.5f));
    const float f = x - static_cast<float>(i);
    const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f +
                    f * (0.00961813f + f * 0.00133336f))));
    float scale = 1.0f;
    while (i > 0) { scale *= 2.0f; --i; }
    while (i < 0) { scale *= 0.5f; ++i; }
    return p * scale;
}

inline float fast_tanhf_soft(float x)
{
    if (x > 3.5f) return 1.0f;
    if (x < -3.5f) return -1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float fast_sqrtf(float x)
{
    if (x <= 0.0f) return 0.0f;
    return resona_sqrtf(x);
}

inline uint32_t xorshift32(uint32_t &state)
{
    uint32_t x = state ? state : 0x12345678u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}

inline float rand_unit(uint32_t &state)
{
    return static_cast<float>(xorshift32(state) & 0xFFFFu) * (1.0f / 65536.0f);
}

inline float rand_bi(uint32_t &state)
{
    return rand_unit(state) * 2.0f - 1.0f;
}

inline uint32_t bitrev512(uint32_t i)
{
    uint32_t r = (i & 3u) << 7u;
    r |= ((i >> 2u) & 3u) << 5u;
    r |= (i & 16u);
    r |= ((i >> 5u) & 3u) << 2u;
    r |= ((i >> 7u) & 3u);
    return r;
}

inline void radix4_pass(float *re, float *im, uint32_t len, float inv_sign, bool inverse)
{
    const uint32_t q = len >> 2u;
    const uint32_t tw_step = Dsp::kSpecN / len;
    constexpr uint32_t n_mask = Dsp::kSpecN - 1u;
    for (uint32_t i = 0u; i < Dsp::kSpecHalf; i += len) {
        uint32_t idx1 = 0u;
        for (uint32_t j = 0u; j < q; ++j) {
            const uint32_t idx2 = (idx1 << 1u) & n_mask;
            const uint32_t idx3 = (idx1 + idx2) & n_mask;
            const float w1r = kSpecLuts.twid_cos[idx1], w1i = inv_sign * kSpecLuts.twid_sin[idx1];
            const float w2r = kSpecLuts.twid_cos[idx2], w2i = inv_sign * kSpecLuts.twid_sin[idx2];
            const float w3r = kSpecLuts.twid_cos[idx3], w3i = inv_sign * kSpecLuts.twid_sin[idx3];

            const uint32_t p0 = i + j;
            const uint32_t p1 = p0 + q;
            const uint32_t p2 = p1 + q;
            const uint32_t p3 = p2 + q;

            const float x0r = re[p0], x0i = im[p0];
            const float x1r = re[p1] * w1r - im[p1] * w1i;
            const float x1i = re[p1] * w1i + im[p1] * w1r;
            const float x2r = re[p2] * w2r - im[p2] * w2i;
            const float x2i = re[p2] * w2i + im[p2] * w2r;
            const float x3r = re[p3] * w3r - im[p3] * w3i;
            const float x3i = re[p3] * w3i + im[p3] * w3r;

            const float t0r = x0r + x2r, t0i = x0i + x2i;
            const float t1r = x0r - x2r, t1i = x0i - x2i;
            const float t2r = x1r + x3r, t2i = x1i + x3i;
            const float t3r = x1r - x3r, t3i = x1i - x3i;

            const float j3r = inverse ? -t3i : t3i;
            const float j3i = inverse ? t3r : -t3r;

            re[p0] = t0r + t2r; im[p0] = t0i + t2i;
            re[p1] = t1r + j3r; im[p1] = t1i + j3i;
            re[p2] = t0r - t2r; im[p2] = t0i - t2i;
            re[p3] = t1r - j3r; im[p3] = t1i - j3i;

            idx1 += tw_step;
        }
    }
}

inline void radix2_pass32(float *re, float *im, float inv_sign)
{
    constexpr uint32_t tw_step = Dsp::kSpecN / 32u;
    for (uint32_t i = 0u; i < Dsp::kSpecHalf; i += 32u) {
        uint32_t idx = 0u;
        for (uint32_t j = 0u; j < 16u; ++j) {
            const float wr = kSpecLuts.twid_cos[idx];
            const float wi = inv_sign * kSpecLuts.twid_sin[idx];
            const uint32_t p0 = i + j;
            const uint32_t p1 = p0 + 16u;
            const float vr = re[p1] * wr - im[p1] * wi;
            const float vi = re[p1] * wi + im[p1] * wr;
            re[p1] = re[p0] - vr;
            im[p1] = im[p0] - vi;
            re[p0] = re[p0] + vr;
            im[p0] = im[p0] + vi;
            idx += tw_step;
        }
    }
}

inline void radix4_pass1_noperm(float *re, float *im, bool inverse)
{
    for (uint32_t i = 0u; i < Dsp::kSpecHalf; i += 4u) {
        const float x0r = re[i],      x0i = im[i];
        const float x1r = re[i + 1u], x1i = im[i + 1u];
        const float x2r = re[i + 2u], x2i = im[i + 2u];
        const float x3r = re[i + 3u], x3i = im[i + 3u];
        const float t0r = x0r + x2r, t0i = x0i + x2i;
        const float t1r = x0r - x2r, t1i = x0i - x2i;
        const float t2r = x1r + x3r, t2i = x1i + x3i;
        const float t3r = x1r - x3r, t3i = x1i - x3i;
        const float j3r = inverse ? -t3i : t3i;
        const float j3i = inverse ? t3r : -t3r;
        re[i]      = t0r + t2r; im[i]      = t0i + t2i;
        re[i + 1u] = t1r + j3r; im[i + 1u] = t1i + j3i;
        re[i + 2u] = t0r - t2r; im[i + 2u] = t0i - t2i;
        re[i + 3u] = t1r - j3r; im[i + 3u] = t1i - j3i;
    }
}

inline void permute_512(float *re, float *im)
{
    for (uint32_t i = 0u; i < Dsp::kSpecHalf; ++i) {
        const uint32_t j = bitrev512(i);
        if (i < j) {
            const float tr = re[i]; re[i] = re[j]; re[j] = tr;
            const float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
}

// ---- Pipelined Forward Analysis Steps (!d.frozen) ----
void fwd_slot0(Dsp &d)
{
    constexpr float kInvQ15 = 1.0f / 32767.0f;
    constexpr uint32_t kMask = Dsp::kSpecN - 1u;
    const uint32_t base = d.spec_in_wr;
    float e = 0.0f;

    for (uint32_t i = 0u; i < Dsp::kSpecHalf; ++i) {
        const uint32_t n = bitrev512(i);
        const uint32_t idx0 = (base + 2u * n) & kMask;
        const uint32_t idx1 = (idx0 + 1u) & kMask;
        const float s0 = static_cast<float>(d.spec_in_ring[idx0]) * kInvQ15;
        const float s1 = static_cast<float>(d.spec_in_ring[idx1]) * kInvQ15;
        e += s0 * s0 + s1 * s1;
        d.fft_re[i] = s0 * kSpecLuts.hann[2u * n];
        d.fft_im[i] = s1 * kSpecLuts.hann[2u * n + 1u];
    }
    d.bg_rms = fast_sqrtf(e * (1.0f / static_cast<float>(Dsp::kSpecN)) + 1e-12f);

    radix4_pass1_noperm(d.fft_re, d.fft_im, false);
    radix4_pass(d.fft_re, d.fft_im, 16u, -1.0f, false);
}

void fwd_slot1(Dsp &d)
{
    radix2_pass32(d.fft_re, d.fft_im, -1.0f);
    radix4_pass(d.fft_re, d.fft_im, 128u, -1.0f, false);
}

inline void fwd_unpack_range(Dsp &d, uint32_t k_start, uint32_t k_end, bool first_frame)
{
    for (uint32_t k = k_start; k <= k_end; ++k) {
        const uint32_t nk = Dsp::kSpecHalf - k;
        const float ar = d.fft_re[k],  ai = d.fft_im[k];
        const float br = d.fft_re[nk], bi = -d.fft_im[nk];

        const float er = 0.5f * (ar + br);
        const float ei = 0.5f * (ai + bi);
        const float orr = 0.5f * (ai - bi);
        const float oii = 0.5f * (br - ar);

        const float wr = kSpecLuts.twid_cos[k];
        const float wi = -kSpecLuts.twid_sin[k];
        const float wor = wr * orr - wi * oii;
        const float woi = wr * oii + wi * orr;

        const float xkr = er + wor,  xki = ei + woi;
        const float xnkr = er - wor, xnki = -(ei - woi);

        const float mk = fast_sqrtf(xkr * xkr + xki * xki);
        const float mnk = fast_sqrtf(xnkr * xnkr + xnki * xnki);

        d.bg_mag[k]  = first_frame ? mk  : (d.bg_mag[k]  * 0.55f + mk  * 0.45f);
        d.bg_mag[nk] = first_frame ? mnk : (d.bg_mag[nk] * 0.55f + mnk * 0.45f);

        d.bg_prev_ph[k]  = d.bg_cur_ph[k];
        d.bg_prev_ph[nk] = d.bg_cur_ph[nk];
        d.bg_cur_ph[k]   = rad_to_q13(fast_atan2f(xki, xkr));
        d.bg_cur_ph[nk]  = rad_to_q13(fast_atan2f(xnki, xnkr));
    }
}

void fwd_slot2(Dsp &d)
{
    radix4_pass(d.fft_re, d.fft_im, 512u, -1.0f, false);

    // Unpack DC, Nyquist, bin 256, and first third of symmetric bins (1..85)
    const bool first_frame = (d.bg_frames_ready == 0u);
    const float z0r = d.fft_re[0];
    const float z0i = d.fft_im[0];
    const float x0 = z0r + z0i;
    const float xnyq = z0r - z0i;
    d.bg_prev_ph[0] = d.bg_cur_ph[0];
    d.bg_cur_ph[0] = (x0 >= 0.0f) ? 0 : -32767;
    const float m0 = absf(x0);
    d.bg_mag[0] = first_frame ? m0 : (d.bg_mag[0] * 0.55f + m0 * 0.45f);

    d.bg_prev_ph[Dsp::kSpecHalf] = d.bg_cur_ph[Dsp::kSpecHalf];
    d.bg_cur_ph[Dsp::kSpecHalf] = (xnyq >= 0.0f) ? 0 : -32767;
    const float mnyq = absf(xnyq);
    d.bg_mag[Dsp::kSpecHalf] = first_frame ? mnyq : (d.bg_mag[Dsp::kSpecHalf] * 0.55f + mnyq * 0.45f);

    const float zmid_r = d.fft_re[256];
    const float zmid_i = -d.fft_im[256];
    d.bg_prev_ph[256] = d.bg_cur_ph[256];
    d.bg_cur_ph[256] = rad_to_q13(fast_atan2f(zmid_i, zmid_r));
    const float mmid = fast_sqrtf(zmid_r * zmid_r + zmid_i * zmid_i);
    d.bg_mag[256] = first_frame ? mmid : (d.bg_mag[256] * 0.55f + mmid * 0.45f);

    fwd_unpack_range(d, 1u, 85u, first_frame);
}

void fwd_slot3(Dsp &d)
{
    fwd_unpack_range(d, 86u, 170u, d.bg_frames_ready == 0u);
}

void fwd_slot4(Dsp &d)
{
    fwd_unpack_range(d, 171u, 255u, d.bg_frames_ready == 0u);
    ++d.bg_frames_ready;
}

// ---- Pipelined Inverse Spectral Synthesis Steps (d.frozen && Mode A) ----
void syn_slot0(Dsp &d)
{
    const float max_st = (d.char_sel == 0u) ? 24.0f : 12.0f;
    const float st = max_st * d.smooth_exp_norm;
    d.frz_ratio_cur = (d.exp_cc >= 2.5f && st > 0.01f) ? fast_exp2f_oct(st * (1.0f / 12.0f)) : 1.0f;

    const float ratio = d.frz_ratio_cur;
    for (uint32_t p = 0u; p < d.frz_num_peaks; ++p) {
        // Keep fundamentals (<= 234 Hz, bin <= 10) rock-solid; micro-drift upper harmonics for alive bloom
        const float drift = (d.frz_peak_bin[p] > 10u) ? (0.015f * rand_bi(d.rng)) : 0.0f;
        d.frz_peak_ph[p] = wrap_pi(d.frz_peak_ph[p] + d.frz_peak_adv[p] * ratio + drift);
    }

    for (uint32_t k = 0u; k < Dsp::kSpecHalf; ++k) {
        d.fft_re[k] = 0.0f;
        d.fft_im[k] = 0.0f;
    }
}

inline void synth_bin_range(Dsp &d, uint32_t k_start, uint32_t k_end)
{
    const float ratio = d.frz_ratio_cur;
    const bool shifted = (ratio > 1.001f);

    for (uint32_t k = k_start; k <= k_end; ++k) {
        const float m = d.frz_mag[k];
        if (m <= 1e-8f) continue;

        const uint8_t own = d.frz_owner[k];
        const uint16_t pbin = d.frz_peak_bin[own];
        const float ph = d.frz_peak_ph[own] + (q13_to_rad(d.frz_base_ph[k]) - q13_to_rad(d.frz_base_ph[pbin]));
        float c, s;
        lut_sincos(ph, c, s);
        const float xr = m * c;
        const float xi = m * s;

        if (!shifted) {
            d.fft_re[k] += xr;
            d.fft_im[k] += xi;
        } else {
            const float kf = static_cast<float>(k) * ratio;
            if (kf < 510.5f) {
                const int32_t m0 = static_cast<int32_t>(kf);
                const float frac = kf - static_cast<float>(m0);
                uint32_t fi = static_cast<uint32_t>(frac * 64.0f + 0.5f);
                if (fi > 64u) fi = 64u;
                const float *w = kSpecLuts.kernel[fi];
                for (int32_t di = 0; di < 4; ++di) {
                    const int32_t dst = m0 + (di - 1);
                    if (dst >= 2 && dst < 511) {
                        d.fft_re[dst] += xr * w[di];
                        d.fft_im[dst] += xi * w[di];
                    }
                }
            }
        }
    }
}

void syn_slot1(Dsp &d)
{
    synth_bin_range(d, 1u, 255u);
}

void syn_slot2(Dsp &d)
{
    synth_bin_range(d, 256u, 510u);

    // In-place pack symmetric 1024-pt real spectrum X[0..512] into 512-pt inverse complex Z[0..511]
    // DC & Nyquist are kept 0 to prevent subsonic rumble / aliasing
    d.fft_re[0] = 0.0f;
    d.fft_im[0] = 0.0f;
    d.fft_im[256] = -d.fft_im[256];

    for (uint32_t k = 1u; k < 256u; ++k) {
        const uint32_t nk = Dsp::kSpecHalf - k;
        const float xkr = d.fft_re[k],  xki = d.fft_im[k];
        const float xnkr = d.fft_re[nk], xnki = -d.fft_im[nk];

        const float er = 0.5f * (xkr + xnkr);
        const float ei = 0.5f * (xki + xnki);
        const float dr = 0.5f * (xkr - xnkr);
        const float di = 0.5f * (xki - xnki);

        // conj(W_N^k) = cos(2*pi*k/N) + j * sin(2*pi*k/N)
        const float cwr = kSpecLuts.twid_cos[k];
        const float cwi = kSpecLuts.twid_sin[k];
        const float orr = dr * cwr - di * cwi;
        const float oii = dr * cwi + di * cwr;

        // Z[k] = E + j*O = (er - oii) + j*(ei + orr)
        // Z[M-k] = conj(E - j*O) = (er + oii) + j*(-(ei - orr))
        d.fft_re[k]  = er - oii;
        d.fft_im[k]  = ei + orr;
        d.fft_re[nk] = er + oii;
        d.fft_im[nk] = orr - ei;
    }

    permute_512(d.fft_re, d.fft_im);
}

void syn_slot3(Dsp &d)
{
    radix4_pass1_noperm(d.fft_re, d.fft_im, true);
    radix4_pass(d.fft_re, d.fft_im, 16u, 1.0f, true);
    radix2_pass32(d.fft_re, d.fft_im, 1.0f);
}

void syn_slot4(Dsp &d)
{
    radix4_pass(d.fft_re, d.fft_im, 128u, 1.0f, true);
    radix4_pass(d.fft_re, d.fft_im, 512u, 1.0f, true);
}

void syn_slot5(Dsp &d)
{
    // Scale includes 1/512 inverse FFT normalization and Hann*Hann 4x COLA scaling (2/3)
    const float scale = (2.0f / (3.0f * static_cast<float>(Dsp::kSpecHalf))) * d.frz_out_scale;
    constexpr uint32_t kMask = Dsp::kSpecN - 1u;
    for (uint32_t i = 0u; i < Dsp::kSpecHalf; ++i) {
        const uint32_t n0 = 2u * i;
        const uint32_t n1 = n0 + 1u;
        const float y0 = d.fft_re[i] * kSpecLuts.hann[n0] * scale;
        const float y1 = d.fft_im[i] * kSpecLuts.hann[n1] * scale;
        d.ola[(d.ola_pos + n0) & kMask] += y0;
        d.ola[(d.ola_pos + n1) & kMask] += y1;
    }
}

void advance_hop_buffer(Dsp &d)
{
    constexpr uint32_t kMask = Dsp::kSpecN - 1u;
    for (uint32_t n = 0u; n < Dsp::kSpecH; ++n) {
        const uint32_t idx = (d.ola_pos + n) & kMask;
        d.out_hop[n] = d.ola[idx];
        d.ola[idx] = 0.0f;
    }
    d.ola_pos = (d.ola_pos + Dsp::kSpecH) & kMask;
    d.spec_hop_pos = 0u;
    d.spec_stage_done = 0u;
}

inline float read_cap_interp(const Dsp &d, float pos)
{
    int32_t ipos = static_cast<int32_t>(pos);
    if (pos < 0.0f) --ipos;
    const float frac = pos - static_cast<float>(ipos);
    const uint32_t i0 = static_cast<uint32_t>(ipos) & Dsp::kCapMask;
    const uint32_t i1 = (i0 + 1u) & Dsp::kCapMask;
    constexpr float kInv = 1.0f / 32767.0f;
    const float s0 = static_cast<float>(d.capture_buf[i0]) * kInv;
    const float s1 = static_cast<float>(d.capture_buf[i1]) * kInv;
    return s0 + (s1 - s0) * frac;
}

void update_mix_gains(Dsp &d)
{
    const float m = clampf(d.mix_pct, 0.0f, 100.0f);
    if (m <= 50.0f) {
        d.dry_mix = 1.0f;
        d.wet_mix = m * 0.02f;
    } else {
        d.dry_mix = (100.0f - m) * 0.02f;
        d.wet_mix = 1.0f;
    }
}

void spawn_grain(Dsp &d, GranularVoice &g, float destroy, bool chaos)
{
    const float r_len = rand_unit(d.rng);
    float len_ms;
    if (chaos) {
        len_ms = (150.0f - 138.0f * destroy) + r_len * (40.0f - 28.0f * destroy);
    } else {
        len_ms = (155.0f - 115.0f * destroy) + r_len * (45.0f - 25.0f * destroy);
    }
    if (len_ms < 8.0f) len_ms = 8.0f;
    const float len_samples = len_ms * (d.sample_rate * 0.001f);

    const float max_lookback = 13500.0f;
    const float jitter_span = (2200.0f + (max_lookback - 2200.0f) * destroy);
    const float offset = 1500.0f + rand_unit(d.rng) * jitter_span;
    const uint32_t start = (d.freeze_anchor + Dsp::kCapSize - static_cast<uint32_t>(offset)) & Dsp::kCapMask;
    g.pos = static_cast<float>(start);

    float semi = 0.0f;
    if (chaos) {
        if (destroy > 0.05f) {
            const float u = rand_unit(d.rng);
            static const float kChaosChoices[6] = {0.0f, 12.0f, -12.0f, 7.0f, 6.0f, 24.0f};
            const uint32_t pick = static_cast<uint32_t>(u * 5.999f);
            semi = kChaosChoices[pick] * destroy + (rand_unit(d.rng) - 0.5f) * 4.0f * destroy;
        } else {
            semi = (rand_unit(d.rng) - 0.5f) * 0.2f;
        }
    } else {
        if (destroy > 0.05f) {
            const float u = rand_unit(d.rng);
            float interval = 0.0f;
            if (u > 0.72f) interval = 12.0f;
            else if (u > 0.56f) interval = 7.0f;
            else if (u > 0.44f && destroy > 0.45f) interval = -12.0f;
            const float detune = (rand_unit(d.rng) - 0.5f) * (0.25f + 1.2f * destroy);
            semi = interval * (destroy > 0.2f ? 1.0f : destroy * 5.0f) + detune;
        } else {
            semi = (rand_unit(d.rng) - 0.5f) * 0.14f;
        }
    }

    float inc = fast_exp2f_oct(semi * (1.0f / 12.0f));
    if (chaos && destroy > 0.35f && rand_unit(d.rng) < (0.45f * destroy)) {
        inc = -inc;
    }
    g.inc = inc;
    g.phase = 0.0f;
    g.phase_inc = 1.0f / len_samples;
    g.active = true;
}

void trigger_freeze_capture(Dsp &d)
{
    d.freeze_anchor = d.cap_write;

    // If frozen before first full 24 kHz background FFT completed, capture ring synchronously once
    if (d.bg_frames_ready == 0u) {
        fwd_slot0(d);
        fwd_slot1(d);
        fwd_slot2(d);
        fwd_slot3(d);
        fwd_slot4(d);
    }

    // Snapshot smoothed magnitude spectrum and relative phase
    float max_m = 0.0f;
    for (uint32_t k = 0u; k <= Dsp::kSpecHalf; ++k) {
        d.frz_mag[k] = d.bg_mag[k];
        d.frz_base_ph[k] = d.bg_cur_ph[k];
        if (k >= 2u && k < Dsp::kSpecHalf && d.frz_mag[k] > max_m) {
            max_m = d.frz_mag[k];
        }
    }
    d.frz_mag[0] = 0.0f;
    d.frz_mag[1] *= 0.25f;
    d.frz_mag[Dsp::kSpecHalf] = 0.0f;

    // Detect spectral peaks in [2 .. 510] (<= kMaxPeaks)
    float floor_m = max_m * 0.004f;
    if (floor_m < 1e-4f) floor_m = 1e-4f;
    uint32_t np = 0u;
    for (uint32_t k = 2u; k < Dsp::kSpecHalf - 1u; ++k) {
        if (d.frz_mag[k] > floor_m &&
            d.frz_mag[k] >= d.frz_mag[k - 1u] &&
            d.frz_mag[k] >= d.frz_mag[k + 1u]) {
            if (np < Dsp::kMaxPeaks) {
                d.frz_peak_bin[np++] = static_cast<uint16_t>(k);
            }
        }
    }
    if (np == 0u) {
        d.frz_peak_bin[0] = 2u;
        np = 1u;
    }
    d.frz_num_peaks = np;

    // Partition bins [0..512] into peak valley ROIs for rigid inter-bin phase locking
    uint32_t pi = 0u;
    for (uint32_t k = 0u; k <= Dsp::kSpecHalf; ++k) {
        while (pi + 1u < np) {
            const uint32_t p0 = d.frz_peak_bin[pi];
            const uint32_t p1 = d.frz_peak_bin[pi + 1u];
            uint32_t vmin = p0;
            float mv = d.frz_mag[p0];
            for (uint32_t j = p0; j <= p1; ++j) {
                if (d.frz_mag[j] < mv) {
                    mv = d.frz_mag[j];
                    vmin = j;
                }
            }
            if (k >= vmin) ++pi;
            else break;
        }
        d.frz_owner[k] = static_cast<uint8_t>(pi);
    }

    // Initialize peak phases & true frequency advances (using previous background hop if >= 2 frames)
    const bool have_dphi = (d.bg_frames_ready >= 2u);
    constexpr float kNomStep = kTwoPi * static_cast<float>(Dsp::kSpecH) / static_cast<float>(Dsp::kSpecN);
    for (uint32_t p = 0u; p < np; ++p) {
        const uint32_t b = d.frz_peak_bin[p];
        const float cur_p = q13_to_rad(d.bg_cur_ph[b]);
        d.frz_peak_ph[p] = cur_p;
        if (have_dphi) {
            const float expected = static_cast<float>(b) * kNomStep;
            const float prev_p = q13_to_rad(d.bg_prev_ph[b]);
            const float dphi = wrap_pi(cur_p - prev_p - expected);
            d.frz_peak_adv[p] = expected + dphi;
        } else {
            d.frz_peak_adv[p] = static_cast<float>(b) * kNomStep;
        }
    }

    // Zero-spike start: reset OLA cleanly (Hann window starts at 0.0 -> click-free 20ms swell!)
    // Exact linear STFT->IFFT->4x-Hann-OLA unity gain (~1.08f matches input RMS directly)
    for (uint32_t i = 0u; i < Dsp::kSpecN; ++i) d.ola[i] = 0.0f;
    for (uint32_t n = 0u; n < Dsp::kSpecH; ++n) d.out_hop[n] = 0.0f;
    d.ola_pos = 0u;
    d.frz_ratio_cur = 1.0f;
    d.frz_out_scale = 1.08f;
    d.spec_hop_pos = 0u;
    d.spec_stage_done = 0u;

    // Seed Mode B Granular Pad & Destroy voices
    const bool chaos = (d.char_sel != 0u);
    const float raw_norm = d.exp_cc < 2.5f ? 0.0f : clampf((d.exp_cc - 3.0f) / 124.0f, 0.0f, 1.0f);
    for (uint32_t v = 0u; v < Dsp::kNumGrains; ++v) {
        spawn_grain(d, d.grains[v], raw_norm, chaos);
        d.grains[v].phase = static_cast<float>(v) / static_cast<float>(Dsp::kNumGrains);
    }
    d.grain_spawn_cnt = 0u;
    d.gran_fb_z = 0.0f;
    d.gran_lpf_z = 0.0f;
}

void publish_telemetry(Dsp &d)
{
    __atomic_store_n(&d.tel_mode, d.mode, __ATOMIC_RELAXED);
    __atomic_store_n(&d.tel_char, d.char_sel, __ATOMIC_RELAXED);
    __atomic_store_n(&d.tel_mix, static_cast<uint32_t>(d.mix_pct + 0.5f), __ATOMIC_RELAXED);
    __atomic_store_n(&d.tel_exp_cc, static_cast<uint32_t>(d.exp_cc + 0.5f), __ATOMIC_RELAXED);
    __atomic_store_n(&d.tel_frozen, d.frozen ? 1u : 0u, __ATOMIC_RELEASE);
}

}  // namespace

void dsp_init(Dsp &d, float sample_rate)
{
    d.sample_rate = sample_rate > 1000.0f ? sample_rate : 48000.0f;
    d.frozen = false;
    d.mode = MODE_PURE;
    d.char_sel = 0u;
    d.mix_pct = 75.0f;
    d.exp_cc = 0.0f;
    update_mix_gains(d);

    // 35 Hz 2nd-order Butterworth HPF at internal 24 kHz rate (fs / 2)
    const float fs24 = d.sample_rate * 0.5f;
    const float w0 = kTwoPi * 35.0f / fs24;
    const float cs = resona_cosf(w0);
    const float sn = resona_sinf(w0);
    const float alpha_q = sn / (2.0f * 0.70710678f);
    const float a0_inv = 1.0f / (1.0f + alpha_q);
    d.hpf_b0 = (0.5f * (1.0f + cs)) * a0_inv;
    d.hpf_b1 = -(1.0f + cs) * a0_inv;
    d.hpf_b2 = d.hpf_b0;
    d.hpf_a1 = (-2.0f * cs) * a0_inv;
    d.hpf_a2 = (1.0f - alpha_q) * a0_inv;

    // 18 ms attack fade-in, 30 ms release fade-out
    d.freeze_atk = 1.0f - resona_expf(-1.0f / (0.018f * d.sample_rate));
    d.freeze_rel = 1.0f - resona_expf(-1.0f / (0.030f * d.sample_rate));
    d.smooth_exp_coeff = 1.0f - resona_expf(-1.0f / (0.018f * d.sample_rate));
    d.mode_xfade_step = 1.0f / (0.025f * d.sample_rate);

    dsp_reset(d);
}

void dsp_reset(Dsp &d)
{
    for (uint32_t i = 0u; i < Dsp::kCapSize; ++i) d.capture_buf[i] = 0;
    d.cap_write = 0u;
    d.freeze_anchor = 0u;
    d.was_frozen = false;

    d.freeze_env = 0.0f;
    d.smooth_exp_norm = 0.0f;

    for (uint32_t i = 0u; i < Dsp::kHbBuf; ++i) d.hb_dec_hist[i] = 0.0f;
    for (uint32_t i = 0u; i < 16u; ++i) d.hb_int_hist[i] = 0.0f;
    d.hb_dec_wr = 0u;
    d.hb_dec_phase = 0u;
    d.hb_int_wr = 0u;
    d.hpf_z1 = 0.0f;
    d.hpf_z2 = 0.0f;

    for (uint32_t i = 0u; i < Dsp::kSpecN; ++i) {
        d.spec_in_ring[i] = 0;
        d.ola[i] = 0.0f;
    }
    d.spec_in_wr = 0u;
    d.spec_hop_pos = 0u;
    d.spec_stage_done = 0u;
    d.ola_pos = 0u;
    d.last_hb_sample = 0.0f;

    for (uint32_t i = 0u; i < Dsp::kSpecHalf; ++i) {
        d.fft_re[i] = 0.0f;
        d.fft_im[i] = 0.0f;
    }
    for (uint32_t k = 0u; k <= Dsp::kSpecHalf; ++k) {
        d.bg_mag[k] = 0.0f;
        d.bg_prev_ph[k] = 0;
        d.bg_cur_ph[k] = 0;
        d.frz_mag[k] = 0.0f;
        d.frz_base_ph[k] = 0;
        d.frz_owner[k] = 0u;
    }
    for (uint32_t p = 0u; p < Dsp::kMaxPeaks; ++p) {
        d.frz_peak_ph[p] = 0.0f;
        d.frz_peak_adv[p] = 0.0f;
        d.frz_peak_bin[p] = 2u;
    }
    for (uint32_t n = 0u; n < Dsp::kSpecH; ++n) d.out_hop[n] = 0.0f;
    d.bg_rms = 0.0f;
    d.bg_frames_ready = 0u;
    d.frz_num_peaks = 1u;
    d.frz_out_scale = 1.0f;
    d.frz_ratio_cur = 1.0f;

    for (uint32_t v = 0u; v < Dsp::kNumGrains; ++v) d.grains[v] = {};
    d.grain_spawn_cnt = 0u;
    d.gran_fb_z = 0.0f;
    d.gran_lpf_z = 0.0f;
    d.mode_xfade = d.mode == MODE_GRANULAR ? 1.0f : 0.0f;

    d.rng = 0x12345678u;
    publish_telemetry(d);
}

void dsp_param(Dsp &d, uint32_t index, float value)
{
    switch (index) {
        case P_FREEZE: {
            const bool next = value >= 0.5f;
            if (next && !d.frozen) {
                trigger_freeze_capture(d);
            }
            d.frozen = next;
            break;
        }
        case P_MODE: {
            d.mode = value >= 0.5f ? MODE_GRANULAR : MODE_PURE;
            break;
        }
        case P_CHAR: {
            d.char_sel = value >= 0.5f ? 1u : 0u;
            break;
        }
        case P_MIX: {
            d.mix_pct = clampf(value, 0.0f, 100.0f);
            update_mix_gains(d);
            break;
        }
        case P_EXP: {
            d.exp_cc = clampf(value, 0.0f, 127.0f);
            break;
        }
        default:
            break;
    }
    publish_telemetry(d);
}

void dsp_process(Dsp &d, const float *in, float *out, uint32_t frames)
{
    const float target_exp_norm = d.exp_cc < 2.5f
                                    ? 0.0f
                                    : clampf((d.exp_cc - 3.0f) / 124.0f, 0.0f, 1.0f);
    const float mode_target = (d.mode == MODE_GRANULAR) ? 1.0f : 0.0f;
    const bool chaos = (d.char_sel != 0u);

    for (uint32_t i = 0u; i < frames; ++i) {
        float x = in[i];
        if (!(x == x) || resona_fabsf(x) > 1e6f) {
            x = 0.0f;
        }

        // Freeze envelope (zero-click latch attack/release)
        const float env_target = d.frozen ? 1.0f : 0.0f;
        const float env_c = d.frozen ? d.freeze_atk : d.freeze_rel;
        d.freeze_env += (env_target - d.freeze_env) * env_c;
        if (!d.frozen && d.freeze_env < 1e-5f) {
            d.freeze_env = 0.0f;
        } else if (d.frozen && d.freeze_env > 0.99999f) {
            d.freeze_env = 1.0f;
        }

        if (!d.frozen && d.freeze_env == 0.0f) {
            if (d.was_frozen) {
                d.gran_fb_z = 0.0f;
                d.gran_lpf_z = 0.0f;
                d.was_frozen = false;
                // Reset background hop phase on unfreeze so continuous analysis starts cleanly
                d.spec_hop_pos = 0u;
                d.spec_stage_done = 0u;
            }
        } else if (d.frozen) {
            d.was_frozen = true;
        }

        // Smooth EXP pedal & Mode crossfade
        d.smooth_exp_norm += (target_exp_norm - d.smooth_exp_norm) * d.smooth_exp_coeff;
        if (d.smooth_exp_norm < 1e-6f) d.smooth_exp_norm = 0.0f;

        if (d.mode_xfade < mode_target) {
            d.mode_xfade += d.mode_xfade_step;
            if (d.mode_xfade > mode_target) d.mode_xfade = mode_target;
        } else if (d.mode_xfade > mode_target) {
            d.mode_xfade -= d.mode_xfade_step;
            if (d.mode_xfade < mode_target) d.mode_xfade = mode_target;
        }

        // Continuously push input into Granular buffer + Half-Band decimator when unfrozen
        const float clipped = clampf(x, -1.0f, 1.0f);
        if (!d.frozen) {
            const int32_t q = static_cast<int32_t>(clipped * 32767.0f + (clipped >= 0.0f ? 0.5f : -0.5f));
            d.capture_buf[d.cap_write] = static_cast<int16_t>(q);
            d.cap_write = (d.cap_write + 1u) & Dsp::kCapMask;
        }

        d.hb_dec_hist[d.hb_dec_wr] = clipped;
        const uint32_t cur_dec_wr = d.hb_dec_wr;
        d.hb_dec_wr = (d.hb_dec_wr + 1u) & 31u;

        float pure_sig = 0.0f;
        const bool run_synth = (d.freeze_env > 0.0f && d.mode_xfade < 0.9999f);

        if (d.hb_dec_phase == 0u) {
            if (!d.frozen) {
                const float center = d.hb_dec_hist[(cur_dec_wr - 15u) & 31u];
                float acc = 0.5f * center;
                for (uint32_t k = 0u; k < 8u; ++k) {
                    const uint32_t dist = 2u * k + 1u;
                    const float a = d.hb_dec_hist[(cur_dec_wr - (15u - dist)) & 31u];
                    const float b = d.hb_dec_hist[(cur_dec_wr - (15u + dist)) & 31u];
                    acc += kHbOddCoeffs[k] * (a + b);
                }
                // 35 Hz Butterworth HPF (TDF-II) @ 24 kHz
                const float y_hp = d.hpf_b0 * acc + d.hpf_z1;
                d.hpf_z1 = d.hpf_b1 * acc - d.hpf_a1 * y_hp + d.hpf_z2;
                d.hpf_z2 = d.hpf_b2 * acc - d.hpf_a2 * y_hp;
                if (absf(d.hpf_z1) < 1e-20f) d.hpf_z1 = 0.0f;
                if (absf(d.hpf_z2) < 1e-20f) d.hpf_z2 = 0.0f;

                const float c24 = clampf(y_hp, -1.0f, 1.0f);
                const int32_t q24 = static_cast<int32_t>(c24 * 32767.0f + (c24 >= 0.0f ? 0.5f : -0.5f));
                d.spec_in_ring[d.spec_in_wr] = static_cast<int16_t>(q24);
                d.spec_in_wr = (d.spec_in_wr + 1u) & (Dsp::kSpecN - 1u);
            }

            if (run_synth) {
                // Consume 1 new 24 kHz synthesized sample & run one pipelined slot
                const uint32_t hp = d.spec_hop_pos;
                const float s24 = d.out_hop[hp];
                d.last_hb_sample = s24;

                d.hb_int_hist[d.hb_int_wr] = s24 * 2.0f;
                const uint32_t iwr = d.hb_int_wr;
                d.hb_int_wr = (d.hb_int_wr + 1u) & 15u;

                float odd_sum = 0.0f;
                for (uint32_t k = 0u; k < 8u; ++k) {
                    const float a = d.hb_int_hist[(iwr - (7u - k)) & 15u];
                    const float b = d.hb_int_hist[(iwr - (8u + k)) & 15u];
                    odd_sum += kHbOddCoeffs[k] * (a + b);
                }
                pure_sig = odd_sum;

                const uint32_t slot = hp >> 5u;
                const uint32_t mask = 1u << slot;
                if (!(d.spec_stage_done & mask)) {
                    d.spec_stage_done |= mask;
                    if (slot == 0u) syn_slot0(d);
                    else if (slot == 1u) syn_slot1(d);
                    else if (slot == 2u) syn_slot2(d);
                    else if (slot == 3u) syn_slot3(d);
                    else if (slot == 4u) syn_slot4(d);
                    else if (slot == 5u) syn_slot5(d);
                }

                if (hp + 1u >= Dsp::kSpecH) {
                    advance_hop_buffer(d);
                } else {
                    d.spec_hop_pos = hp + 1u;
                }
            } else if (!d.frozen) {
                const uint32_t slot = d.spec_hop_pos >> 5u;
                const uint32_t mask = 1u << slot;
                if (!(d.spec_stage_done & mask)) {
                    d.spec_stage_done |= mask;
                    if (slot == 0u) fwd_slot0(d);
                    else if (slot == 1u) fwd_slot1(d);
                    else if (slot == 2u) fwd_slot2(d);
                    else if (slot == 3u) fwd_slot3(d);
                    else if (slot == 4u) fwd_slot4(d);
                }
                ++d.spec_hop_pos;
                if (d.spec_hop_pos >= Dsp::kSpecH) {
                    d.spec_hop_pos = 0u;
                    d.spec_stage_done = 0u;
                }
            }
            d.hb_dec_phase = 1u;
        } else {
            // Odd 48 kHz phase: Half-band interpolator outputs center tap (delay 7 samples in 24k)
            if (run_synth) {
                const uint32_t iwr_prev = (d.hb_int_wr - 1u) & 15u;
                pure_sig = 0.5f * d.hb_int_hist[(iwr_prev - 7u) & 15u];
            }
            d.hb_dec_phase = 0u;
        }

        float wet_out = 0.0f;
        if (d.freeze_env > 0.0f) {
            // ---- Mode B: GRANULAR PAD + GRANULAR DESTROY ----
            float gran_sig = 0.0f;
            if (d.mode_xfade > 0.0001f) {
                const float destroy = d.smooth_exp_norm;
                const uint32_t spawn_period = chaos
                    ? static_cast<uint32_t>(1100.0f - 820.0f * destroy)
                    : static_cast<uint32_t>(1200.0f - 650.0f * destroy);

                float g_sum = 0.0f;
                if (++d.grain_spawn_cnt >= spawn_period) {
                    d.grain_spawn_cnt = 0u;
                    for (uint32_t v = 0u; v < Dsp::kNumGrains; ++v) {
                        if (!d.grains[v].active) {
                            spawn_grain(d, d.grains[v], destroy, chaos);
                            break;
                        }
                    }
                }

                for (uint32_t v = 0u; v < Dsp::kNumGrains; ++v) {
                    GranularVoice &g = d.grains[v];
                    if (!g.active) continue;
                    const float sample = read_cap_interp(d, g.pos);
                    g_sum += sample * lut_hann(g.phase);
                    g.pos += g.inc;
                    if (g.pos >= static_cast<float>(Dsp::kCapSize)) g.pos -= static_cast<float>(Dsp::kCapSize);
                    else if (g.pos < 0.0f) g.pos += static_cast<float>(Dsp::kCapSize);
                    g.phase += g.phase_inc;
                    if (g.phase >= 1.0f) {
                        spawn_grain(d, g, destroy, chaos);
                    }
                }

                float pad = g_sum * 0.45f;
                const float fb_amt = chaos ? (0.08f + 0.52f * destroy) : (0.10f + 0.38f * destroy);
                const float drive = 1.0f + destroy * (chaos ? 3.2f : 1.3f);
                const float combined = pad + d.gran_fb_z * fb_amt;
                const float sat = fast_tanhf_soft(combined * drive) * (1.0f / (1.0f + 0.25f * drive));
                const float lp_c = chaos ? (0.35f + 0.50f * destroy) : (0.28f + 0.22f * destroy);
                d.gran_lpf_z += (sat - d.gran_lpf_z) * lp_c;
                if (absf(d.gran_lpf_z) < 1e-20f) d.gran_lpf_z = 0.0f;
                d.gran_fb_z = d.gran_lpf_z;
                gran_sig = d.gran_lpf_z;
            }

            wet_out = pure_sig * (1.0f - d.mode_xfade) + gran_sig * d.mode_xfade;
            wet_out = fast_tanhf_soft(wet_out);
        }

        // Smooth mix blend when frozen; pure 100% unity dry when un-frozen
        const float dry_scale = 1.0f - d.freeze_env * (1.0f - d.dry_mix);
        const float wet_scale = d.freeze_env * d.wet_mix;
        out[i] = clampf(x * dry_scale + wet_out * wet_scale, -1.5f, 1.5f);
    }

    publish_telemetry(d);
}
