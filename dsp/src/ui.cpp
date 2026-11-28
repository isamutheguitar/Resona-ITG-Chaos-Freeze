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
// ui.cpp: standalone 320x172 UI for ITG Chaos Freeze DSP.
#include "ui.h"
#include <resona/math.h>
#include <resona/ui.h>

namespace {

static constexpr uint16_t COL_BG      = RESONA_RGB(10, 14, 22);
static constexpr uint16_t COL_PANEL   = RESONA_RGB(16, 22, 34);
static constexpr uint16_t COL_BORDER  = RESONA_RGB(38, 52, 74);
static constexpr uint16_t COL_CYAN    = RESONA_RGB(0, 224, 255);
static constexpr uint16_t COL_AMBER   = RESONA_RGB(255, 168, 32);
static constexpr uint16_t COL_MAGENTA = RESONA_RGB(232, 64, 188);
static constexpr uint16_t COL_WHITE   = RESONA_RGB(244, 248, 255);
static constexpr uint16_t COL_DIM     = RESONA_RGB(110, 126, 150);
static constexpr uint16_t COL_DARK    = RESONA_RGB(24, 32, 46);

inline int32_t iroundf(float x)
{
    return static_cast<int32_t>(x + (x >= 0.0f ? 0.5f : -0.5f));
}

void fmt_pitch(char *buf, float exp_cc, uint32_t ch)
{
    const float max_st = ch == 0u ? 24.0f : 12.0f;
    const float norm = exp_cc < 2.5f ? 0.0f : ((exp_cc - 3.0f) / 124.0f);
    const float st = max_st * (norm < 0.0f ? 0.0f : (norm > 1.0f ? 1.0f : norm));
    const int32_t tenths = iroundf(st * 10.0f);
    const int32_t whole = tenths / 10;
    const int32_t frac = tenths % 10;
    int p = 0;
    buf[p++] = '+';
    if (whole >= 10) buf[p++] = static_cast<char>('0' + whole / 10);
    buf[p++] = static_cast<char>('0' + whole % 10);
    buf[p++] = '.';
    buf[p++] = static_cast<char>('0' + frac);
    buf[p++] = 'S';
    buf[p++] = 'T';
    buf[p] = '\0';
}

void fmt_pct(char *buf, const char *prefix, int32_t pct)
{
    int p = 0;
    while (prefix[p]) { buf[p] = prefix[p]; ++p; }
    if (pct >= 100) buf[p++] = '1';
    if (pct >= 10) buf[p++] = static_cast<char>('0' + (pct / 10) % 10);
    buf[p++] = static_cast<char>('0' + pct % 10);
    buf[p++] = '%';
    buf[p] = '\0';
}

}  // namespace

void screen_init(Screen &s, const Dsp *dsp)
{
    s.dsp = dsp;
    for (uint32_t i = 0u; i < P_COUNT; ++i) s.values[i] = kParams[i].def;
}

void screen_set(Screen &s, uint32_t index, float value)
{
    if (index < P_COUNT) s.values[index] = value;
}

float screen_value(const Screen &s, uint32_t index)
{
    return index < P_COUNT ? s.values[index] : 0.0f;
}

int screen_event(Screen &s, const resona_event &e)
{
    if (e.input == RESONA_INPUT_SELECTOR && e.kind == RESONA_EVENT_TURN) {
        const uint32_t cur = s.values[P_MODE] >= 0.5f ? 1u : 0u;
        const uint32_t next = (e.value & 1) ? (1u - cur) : cur;
        s.values[P_MODE] = static_cast<float>(next);
        return P_MODE;
    }
    if (e.input == RESONA_INPUT_SELECTOR && e.kind == RESONA_EVENT_CLICK) {
        s.values[P_CHAR] = s.values[P_CHAR] >= 0.5f ? 0.0f : 1.0f;
        return P_CHAR;
    }
    if (e.input == RESONA_INPUT_CUSTOMIZE && e.kind == RESONA_EVENT_TURN) {
        float next = s.values[P_MIX] + static_cast<float>(e.value) * 2.0f;
        if (next < 0.0f) next = 0.0f;
        if (next > 100.0f) next = 100.0f;
        s.values[P_MIX] = next;
        return P_MIX;
    }
    if (e.input == RESONA_INPUT_CUSTOMIZE && e.kind == RESONA_EVENT_CLICK) {
        s.values[P_FREEZE] = s.values[P_FREEZE] >= 0.5f ? 0.0f : 1.0f;
        return P_FREEZE;
    }
    return -1;
}

void screen_draw(const Screen &s, const resona_ui *ui)
{
    if (!ui) return;

    const bool frozen = s.values[P_FREEZE] >= 0.5f;
    const uint32_t mode = s.values[P_MODE] >= 0.5f ? MODE_GRANULAR : MODE_PURE;
    const uint32_t ch = s.values[P_CHAR] >= 0.5f ? 1u : 0u;
    const int32_t mix = iroundf(s.values[P_MIX]);
    const float exp_cc = s.values[P_EXP];
    const float norm = exp_cc < 2.5f ? 0.0f : ((exp_cc - 3.0f) / 124.0f);
    const int32_t exp_pct = iroundf((norm < 0.0f ? 0.0f : (norm > 1.0f ? 1.0f : norm)) * 100.0f);
    const uint16_t accent = (mode == MODE_PURE) ? COL_CYAN : COL_AMBER;

    ui->clear(ui->ctx, COL_BG);

    // Header
    ui->rect(ui->ctx, 0, 0, 320, 22, COL_PANEL);
    ui->rect(ui->ctx, 0, 22, 320, 1, COL_BORDER);
    ui->text(ui->ctx, 6, 4, 2u, COL_WHITE, "ITG Chaos Freeze");
    ui->rect(ui->ctx, 206, 3, 106, 16, accent);
    const char *mode_txt = (mode == MODE_PURE) ? "SpectralFreeze" : "Granular Pad";
    const int32_t m_len = (mode == MODE_PURE) ? 14 : 12;
    ui->text(ui->ctx, 206 + (106 - m_len * 6) / 2, 7, 1u, COL_BG, mode_txt);

    // Left visual window
    ui->rect(ui->ctx, 8, 28, 154, 118, COL_PANEL);
    resona_ui_frame(ui, 8, 28, 154, 118, 1, COL_BORDER);
    if (mode == MODE_PURE) {
        const float cycles = 2.0f + norm * 4.0f;
        const int32_t amp = frozen ? (14 + iroundf(norm * 20.0f)) : 3;
        int32_t prev_x = 14, prev_y = 82;
        for (int s_idx = 0; s_idx <= 28; ++s_idx) {
            const int32_t x = 14 + s_idx * 5;
            const float a = static_cast<float>(s_idx) * (6.283185f * cycles / 28.0f);
            const int32_t y = 82 - iroundf(static_cast<float>(amp) * resona_sinf(a));
            if (s_idx > 0) resona_ui_line(ui, prev_x, prev_y, x, y, frozen ? accent : COL_DIM);
            prev_x = x; prev_y = y;
        }
    } else {
        for (int d_i = 0; d_i < 16; ++d_i) {
            const int32_t gx = 18 + ((d_i * 37) % 134);
            const int32_t gy = 38 + ((d_i * 53 + iroundf(norm * 40.0f)) % 82);
            const uint16_t gc = !frozen ? COL_DIM : ((d_i & 1) ? COL_AMBER : COL_MAGENTA);
            ui->rect(ui->ctx, gx, gy, 3, 3, gc);
        }
    }
    ui->rect(ui->ctx, 108, 127, 48, 14, frozen ? accent : COL_DARK);
    ui->text(ui->ctx, 114, 130, 1u, frozen ? COL_BG : COL_DIM, frozen ? "FROZEN" : "READY");

    // Center-right parameter card
    if (mode == MODE_PURE) {
        ui->text(ui->ctx, 174, 34, 1u, accent, "PITCH");
        char pbuf[12];
        fmt_pitch(pbuf, exp_cc, ch);
        ui->text(ui->ctx, 174, 62, 2u, COL_WHITE, pbuf);
        ui->rect(ui->ctx, 174, 112, 92, 18, COL_PANEL);
        resona_ui_frame(ui, 174, 112, 92, 18, 1, accent);
        ui->text(ui->ctx, 184, 117, 1u, accent, ch == 0u ? "+24ST MAX" : "+12ST MAX");
    } else {
        ui->text(ui->ctx, 172, 34, 1u, COL_AMBER, "GRANULAR DESTROY");
        ui->text(ui->ctx, 174, 60, 3u, ch == 0u ? COL_AMBER : COL_MAGENTA, ch == 0u ? "SOFT" : "CHAOS");
        char ibuf[20];
        fmt_pct(ibuf, "INTENSITY ", exp_pct);
        ui->text(ui->ctx, 174, 116, 1u, COL_WHITE, ibuf);
    }

    // Right EXP bar
    ui->text(ui->ctx, 286, 28, 1u, COL_DIM, "EXP");
    ui->rect(ui->ctx, 288, 40, 18, 90, COL_PANEL);
    resona_ui_frame(ui, 288, 40, 18, 90, 1, COL_BORDER);
    const int32_t fh = iroundf((norm < 0.0f ? 0.0f : (norm > 1.0f ? 1.0f : norm)) * 86.0f);
    if (fh > 0) {
        ui->rect(ui->ctx, 290, 42 + (86 - fh), 14, fh, accent);
    }
    char ebuf[8];
    fmt_pct(ebuf, "", exp_pct);
    ui->text(ui->ctx, 286, 136, 1u, COL_WHITE, ebuf);

    // Footer
    ui->rect(ui->ctx, 0, 150, 320, 22, COL_PANEL);
    ui->rect(ui->ctx, 0, 150, 320, 1, COL_BORDER);
    char mbuf[12];
    fmt_pct(mbuf, "MIX ", mix);
    ui->text(ui->ctx, 8, 156, 1u, COL_WHITE, mbuf);
    ui->rect(ui->ctx, 250, 153, 62, 16, frozen ? accent : COL_DARK);
    ui->text(ui->ctx, 260, 157, 1u, frozen ? COL_BG : COL_DIM, frozen ? "ACTIVE" : "BYPASS");
}
