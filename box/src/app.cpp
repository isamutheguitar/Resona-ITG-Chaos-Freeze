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
// app.cpp: Dedicated Box App for ITG Chaos Freeze (org.itg.freeze-box).
//
// Encoders:
//   SELECTOR  turn : MODE switch (Mode A SpectralFreeze <-> Mode B Granular Pad)
//   SELECTOR  click: Depth / Char switch (Mode A: +24st MAX <-> +12st MAX, Mode B: SOFT <-> CHAOS)
//   CUSTOMIZE turn : MIX level (0%..100%, 2% step, default 75%)
//   CUSTOMIZE click: FREEZE Latch (1st click = FROZEN, 2nd click = BYPASS/READY)
//
// MIDI:
//   CC #68 : EXP Pedal (0..2 = 0% / pitch bypass, 3..127 = Blast / Granular Destroy)
//   CC #80 : Latch FREEZE toggle (val >= 64 triggers toggle)
//   CC #81 : MODE switch (< 64 = Mode A PURE, >= 64 = Mode B GRANULAR)
//   CC #82 : Depth / Char switch (< 64 = +24st / SOFT, >= 64 = +12st / CHAOS)
#include <resona/effects.hpp>
#include <resona/libc.h>
#include <resona/math.h>
#include <resona/platform.h>
#include <resona/rgb.h>
#include <resona/startup_helpers.h>
#include <resona/ui.h>
#include "itg_splash.h"

namespace {

static constexpr uint32_t kStoreMagic = 0x46525A31u;  // 'FRZ1'
static constexpr uint16_t kStoreVersion = 1u;
static constexpr const char *kPackId = "org.itg.freeze-dsp";
static constexpr const char *kPackVersion = "0.5.0";

enum DspParamIndex : uint32_t {
    P_FREEZE = 0,
    P_MODE = 1,
    P_CHAR = 2,
    P_MIX = 3,
    P_EXP = 4,
};

enum FreezeMode : uint8_t {
    MODE_PURE = 0,
    MODE_GRANULAR = 1,
};

struct FreezeStore {
    uint32_t magic;
    uint16_t version;
    uint8_t mode;       // 0: SpectralFreeze, 1: Granular Pad
    uint8_t char_a;     // Mode A depth: 0 = +24st MAX, 1 = +12st MAX
    uint8_t char_b;     // Mode B char : 0 = SOFT, 1 = CHAOS
    uint8_t mix;        // 0..100 % (default 75)
    uint8_t reserved[22];
};

static constexpr uint16_t COL_BG       = RESONA_RGB(8, 12, 20);
static constexpr uint16_t COL_HEADER   = RESONA_RGB(14, 20, 32);
static constexpr uint16_t COL_PANEL    = RESONA_RGB(13, 18, 29);
static constexpr uint16_t COL_WELL     = RESONA_RGB(6, 10, 17);
static constexpr uint16_t COL_BORDER   = RESONA_RGB(40, 56, 78);
static constexpr uint16_t COL_CYAN     = RESONA_RGB(0, 224, 255);
static constexpr uint16_t COL_ICE      = RESONA_RGB(150, 244, 255);
static constexpr uint16_t COL_CYAN_DIM = RESONA_RGB(20, 86, 108);
static constexpr uint16_t COL_AMBER    = RESONA_RGB(255, 168, 28);
static constexpr uint16_t COL_MAGENTA  = RESONA_RGB(238, 62, 192);
static constexpr uint16_t COL_AMB_DIM  = RESONA_RGB(102, 62, 18);
static constexpr uint16_t COL_WHITE    = RESONA_RGB(244, 248, 255);
static constexpr uint16_t COL_DIM      = RESONA_RGB(112, 128, 152);
static constexpr uint16_t COL_DARK     = RESONA_RGB(26, 34, 48);
static constexpr uint16_t COL_WARN     = RESONA_RGB(255, 112, 64);

struct AppState {
    const resona_platform *p;
    resona::Effects fx;
    uint32_t dsp_handle;
    bool dsp_ready;
    int dsp_error;

    FreezeStore store;
    bool frozen;
    uint8_t exp_cc;     // 0..127 (CC #68)

    uint32_t uptime_ms;
    bool dirty;

    // LED cache to avoid redundant platform calls
    bool led_init;
    bool led_frozen;
    uint8_t led_mode;
    uint8_t led_char;
    uint8_t led_exp_bucket;
};

int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

uint8_t active_char(const AppState &s)
{
    return s.store.mode == MODE_PURE ? s.store.char_a : s.store.char_b;
}

float exp_norm(uint8_t cc)
{
    if (cc < 3u) return 0.0f;
    return clampf(static_cast<float>(cc - 3u) / 124.0f, 0.0f, 1.0f);
}

void store_defaults(FreezeStore &st)
{
    st.magic = kStoreMagic;
    st.version = kStoreVersion;
    st.mode = MODE_PURE;
    st.char_a = 0u;  // +24st MAX
    st.char_b = 0u;  // SOFT
    st.mix = 75u;
    for (unsigned i = 0u; i < sizeof(st.reserved); ++i) st.reserved[i] = 0u;
}

void store_load(AppState &s)
{
    FreezeStore loaded{};
    if (s.p->app_store_read(0u, &loaded, sizeof(loaded)) == RESONA_OK &&
        loaded.magic == kStoreMagic &&
        loaded.version == kStoreVersion) {
        loaded.mode = loaded.mode ? MODE_GRANULAR : MODE_PURE;
        loaded.char_a = loaded.char_a ? 1u : 0u;
        loaded.char_b = loaded.char_b ? 1u : 0u;
        loaded.mix = static_cast<uint8_t>(clampi(loaded.mix, 0, 100));
        s.store = loaded;
        return;
    }
    store_defaults(s.store);
}

void store_save(AppState &s)
{
    s.store.magic = kStoreMagic;
    s.store.version = kStoreVersion;
    (void)s.p->app_store_write(0u, &s.store, sizeof(s.store));
}

void sync_dsp_params(AppState &s)
{
    if (!s.dsp_ready) return;
    s.fx.param(s.dsp_handle, P_FREEZE, s.frozen ? 1.0f : 0.0f);
    s.fx.param(s.dsp_handle, P_MODE, static_cast<float>(s.store.mode));
    s.fx.param(s.dsp_handle, P_CHAR, static_cast<float>(active_char(s)));
    s.fx.param(s.dsp_handle, P_MIX, static_cast<float>(s.store.mix));
    s.fx.param(s.dsp_handle, P_EXP, static_cast<float>(s.exp_cc));
}

void update_rgb(AppState &s, bool force)
{
    if (!s.p->rgb_set) return;
    const uint8_t ch = active_char(s);
    const uint8_t bucket = s.exp_cc >> 3;  // 16 smooth LED levels
    if (!force && s.led_init &&
        s.led_frozen == s.frozen &&
        s.led_mode == s.store.mode &&
        s.led_char == ch &&
        s.led_exp_bucket == bucket) {
        return;
    }
    s.led_init = true;
    s.led_frozen = s.frozen;
    s.led_mode = s.store.mode;
    s.led_char = ch;
    s.led_exp_bucket = bucket;

    resona_rgb_config cfg{};
    if (!s.frozen) {
        // Standby / Bypass: Red blinking
        cfg = resona_rgb_solid(200u, 18u, 22u, 90u);
        cfg.animation = RESONA_RGB_BLINK;
        cfg.period_ms = 1100u;
        cfg.red2 = 24u;
        cfg.green2 = 2u;
        cfg.blue2 = 4u;
    } else if (s.store.mode == MODE_PURE) {
        // Mode A: Cyan solid, shifts brighter/whiter with EXP
        const float n = exp_norm(s.exp_cc);
        const uint8_t r = static_cast<uint8_t>(n * 150.0f);
        const uint8_t g = static_cast<uint8_t>(215.0f + n * 40.0f);
        const uint8_t b = 255u;
        const uint8_t bri = static_cast<uint8_t>(145.0f + n * 105.0f);
        cfg = resona_rgb_solid(r, g, b, bri);
    } else {
        // Mode B: Amber -> Magenta transition + pulse intensity with EXP
        const float n = exp_norm(s.exp_cc);
        const uint8_t r = 255u;
        const uint8_t g = static_cast<uint8_t>(165.0f * (1.0f - n * 0.72f));
        const uint8_t b = static_cast<uint8_t>(24.0f + n * 185.0f);
        const uint8_t bri = static_cast<uint8_t>(145.0f + n * 105.0f);
        cfg = resona_rgb_solid(r, g, b, bri);
        if (n > 0.05f || ch != 0u) {
            cfg.animation = RESONA_RGB_BREATHE;
            const uint32_t min_p = ch ? 280u : 550u;
            const uint32_t max_p = ch ? 950u : 1500u;
            cfg.period_ms = max_p - static_cast<uint32_t>(n * static_cast<float>(max_p - min_p));
            cfg.red2 = 120u;
            cfg.green2 = ch ? 12u : 48u;
            cfg.blue2 = ch ? 110u : 8u;
        }
    }
    (void)s.p->rgb_set(&cfg);
}

void connect_dsp_pack(AppState &s)
{
    if (s.dsp_handle) {
        s.fx.clear_routes();
        (void)s.fx.commit();
        (void)s.fx.destroy(s.dsp_handle);
        s.dsp_handle = 0u;
    } else {
        s.dsp_error = s.fx.begin(s.p);
        if (s.dsp_error != RESONA_OK) {
            s.dsp_ready = false;
            return;
        }
    }

    s.dsp_ready = false;
    s.fx.clear_error();
    s.dsp_handle = s.fx.pack(kPackId, kPackVersion);
    if (!s.dsp_handle && (s.fx.error() == RESONA_ERR_PACK_ID || s.fx.error() == RESONA_ERR_PACK_VERSION)) {
        s.fx.clear_error();
        s.dsp_handle = s.fx.pack(kPackId);
    }
    if (!s.dsp_handle) {
        s.dsp_error = s.fx.error();
        if (s.p->log) {
            char eb[64];
            s.p->format(eb, sizeof(eb), "fx.pack failed err=%d", s.dsp_error);
            s.p->log(eb);
        }
        return;
    }

    s.fx.clear_routes();
    s.fx.connect(s.fx.Guitar, s.dsp_handle);
    s.fx.output(s.dsp_handle);
    s.fx.capture(s.dsp_handle);
    s.fx.connect(s.fx.Usb, s.fx.Output, 1.0f, 0u, 0u);
    s.fx.connect(s.fx.Usb, s.fx.Output, 1.0f, 1u, 1u);
    s.dsp_error = s.fx.commit();
    if (s.dsp_error == RESONA_OK) {
        (void)s.fx.enable(s.dsp_handle, true);
        s.dsp_ready = true;
        sync_dsp_params(s);
    } else if (s.p->log) {
        char eb[64];
        s.p->format(eb, sizeof(eb), "fx.commit failed err=%d", s.dsp_error);
        s.p->log(eb);
    }
}

void draw_thick_line(uint16_t *px, uint32_t stride, int x0, int y0, int x1, int y1,
                     int min_x, int min_y, int max_x, int max_y, uint16_t col, int thickness)
{
    int dx = x1 - x0;
    int dy = y1 - y0;
    int steps = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    if (steps == 0) steps = 1;
    for (int s = 0; s <= steps; ++s) {
        const int x = x0 + (dx * s) / steps;
        const int y = y0 + (dy * s) / steps;
        for (int oy = 0; oy < thickness; ++oy) {
            const int py = y + oy;
            if (x >= min_x && x <= max_x && py >= min_y && py <= max_y) {
                px[static_cast<uint32_t>(py) * stride + static_cast<uint32_t>(x)] = col;
            }
        }
    }
}

void draw_visual_window(AppState &s, resona_ui *ui, uint16_t *px, uint32_t stride)
{
    static constexpr int wx = 8;
    static constexpr int wy = 28;
    static constexpr int ww = 154;
    static constexpr int wh = 118;

    ui->rect(ui->ctx, wx, wy, ww, wh, COL_WELL);
    resona_ui_frame(ui, wx, wy, ww, wh, 1, s.frozen ? (s.store.mode == MODE_PURE ? COL_CYAN : COL_AMBER) : COL_BORDER);

    // Subtle baseline grid
    ui->rect(ui->ctx, wx + 4, wy + wh / 2, ww - 8, 1, COL_DARK);

    const float n = exp_norm(s.exp_cc);
    const float t = static_cast<float>(s.uptime_ms) * 0.001f;

    if (s.store.mode == MODE_PURE) {
        // Crystal/Cyan waveform: frequency & glow scale up with pitch blast
        const float max_st = s.store.char_a == 0u ? 24.0f : 12.0f;
        const float pitch_ratio = resona_exp2f((max_st * n) / 12.0f);
        const float cycles = 2.0f * (0.7f + 0.3f * pitch_ratio);
        const float amp = s.frozen ? (22.0f + 16.0f * n) : 4.0f;
        const float speed = s.frozen ? (2.2f + 7.5f * n) : 1.0f;

        if (px && stride >= 320u) {
            const uint16_t glow_col = s.frozen ? COL_CYAN_DIM : COL_DARK;
            const uint16_t wave_col = !s.frozen ? COL_DIM : (n > 0.35f ? COL_ICE : COL_CYAN);
            int prev_y = wy + 52;
            for (int i = 0; i <= 140; ++i) {
                const int x = wx + 7 + i;
                const float u = static_cast<float>(i) / 140.0f;
                const float env = resona_sinf(3.1415926f * u);
                const float w1 = resona_sinf(6.2831853f * cycles * u + t * speed);
                const float w2 = 0.35f * resona_sinf(6.2831853f * (cycles * 2.0f) * u - t * (speed * 1.4f));
                const int y = (wy + 54) - static_cast<int>(amp * env * (w1 + w2));
                if (i > 0) {
                    if (s.frozen) {
                        draw_thick_line(px, stride, x - 1, prev_y - 1, x, y - 1,
                                        wx + 2, wy + 2, wx + ww - 3, wy + wh - 24, glow_col, 3);
                    }
                    draw_thick_line(px, stride, x - 1, prev_y, x, y,
                                    wx + 2, wy + 2, wx + ww - 3, wy + wh - 24, wave_col, s.frozen ? 2 : 1);
                }
                prev_y = y;
            }
        }
    } else {
        // Granular Pad / Destroy: Amber & Magenta scatter dot particles
        const bool chaos = (s.store.char_b != 0u);
        const int count = s.frozen ? (chaos ? (18 + static_cast<int>(18.0f * n)) : (16 + static_cast<int>(14.0f * n))) : 10;
        const float spd = s.frozen ? ((chaos ? 2.6f : 1.1f) + n * (chaos ? 8.0f : 3.2f)) : 0.4f;
        const float jitter = s.frozen ? (0.35f + 0.65f * n) : 0.2f;

        for (int p = 0; p < count; ++p) {
            const float fp = static_cast<float>(p + 1);
            const float ax = 0.5f + 0.44f * jitter * resona_sinf(t * spd * (0.7f + 0.13f * fp) + fp * 1.73f);
            const float ay = 0.5f + 0.42f * jitter * resona_cosf(t * spd * (0.85f + 0.11f * fp) + fp * 2.41f);
            const int gx = wx + 8 + static_cast<int>(ax * 134.0f);
            const int gy = wy + 8 + static_cast<int>(ay * 92.0f);
            const int sz = (s.frozen && ((p % 4) == 0)) ? 3 : 2;
            uint16_t gc = COL_DIM;
            if (s.frozen) {
                if (chaos && n > 0.45f && (p % 3 == 0)) gc = COL_WHITE;
                else gc = (p & 1) ? COL_MAGENTA : COL_AMBER;
            }
            ui->rect(ui->ctx, gx, gy, sz, sz, gc);
        }
    }

    if (s.dsp_error != RESONA_OK && s.dsp_error != RESONA_ERR_UNSUPPORTED) {
        ui->text(ui->ctx, wx + 12, wy + 102, 1u, COL_WARN, "DSP NOT FOUND");
    }

    // Bottom-right window status badge: FROZEN (inverted) / READY
    const uint16_t accent = s.store.mode == MODE_PURE ? COL_CYAN : COL_AMBER;
    ui->rect(ui->ctx, wx + ww - 54, wy + wh - 18, 48, 13, s.frozen ? accent : COL_DARK);
    ui->text(ui->ctx, wx + ww - 48, wy + wh - 15, 1u, s.frozen ? COL_BG : COL_DIM, s.frozen ? "FROZEN" : "READY");
}

void draw_screen(AppState &s)
{
    uint16_t *px = nullptr;
    uint32_t stride = 0u;
    resona_ui *ui = s.p->screen_begin(&px, &stride);
    if (!ui) return;

    const bool mode_b = (s.store.mode == MODE_GRANULAR);
    const uint16_t accent = mode_b ? COL_AMBER : COL_CYAN;
    const uint16_t sec_accent = mode_b ? COL_MAGENTA : COL_ICE;
    const float n = exp_norm(s.exp_cc);
    const int exp_pct = static_cast<int>(n * 100.0f + 0.5f);

    ui->clear(ui->ctx, COL_BG);

    // 1. Header bar
    ui->rect(ui->ctx, 0, 0, 320, 22, COL_HEADER);
    ui->rect(ui->ctx, 0, 22, 320, 1, COL_BORDER);
    ui->text(ui->ctx, 6, 4, 2u, COL_WHITE, "ITG Chaos Freeze");
    ui->rect(ui->ctx, 206, 3, 106, 16, mode_b ? COL_AMB_DIM : COL_CYAN_DIM);
    resona_ui_frame(ui, 206, 3, 106, 16, 1, accent);
    const char *mode_txt = mode_b ? "Granular Pad" : "SpectralFreeze";
    const int mode_w = (mode_b ? 12 : 14) * 6;
    ui->text(ui->ctx, 206 + (106 - mode_w) / 2, 7, 1u, mode_b ? COL_AMBER : COL_ICE, mode_txt);

    // 2. Left visual window
    draw_visual_window(s, ui, px, stride);

    // 3. Center-right main parameter card (x=168..274, y=28..146)
    ui->rect(ui->ctx, 168, 28, 106, 118, COL_PANEL);
    resona_ui_frame(ui, 168, 28, 106, 118, 1, COL_BORDER);

    if (!mode_b) {
        const float max_st = s.store.char_a == 0u ? 24.0f : 12.0f;
        const float st = max_st * n;
        const int tenths = static_cast<int>(st * 10.0f + 0.5f);
        char pnum[12];
        s.p->format(pnum, sizeof(pnum), "+%d.%d", tenths / 10, tenths % 10);

        ui->text(ui->ctx, 176, 35, 1u, COL_CYAN, "PITCH");
        const int num_w = (tenths >= 100 ? 5 : 4) * 18 - 3;
        const int total_w = num_w + 3 + 11;
        const int px_start = 168 + (106 - total_w) / 2;
        ui->text(ui->ctx, px_start, 62, 3u, s.exp_cc >= 3u ? COL_ICE : COL_WHITE, pnum);
        ui->text(ui->ctx, px_start + num_w + 3, 76, 1u, COL_DIM, "ST");

        // Range badge (+24st MAX / +12st MAX)
        ui->rect(ui->ctx, 176, 116, 90, 20, s.store.char_a == 0u ? COL_CYAN_DIM : COL_DARK);
        resona_ui_frame(ui, 176, 116, 90, 20, 1, COL_CYAN);
        ui->text(ui->ctx, 193, 122, 1u, COL_WHITE, s.store.char_a == 0u ? "+24ST MAX" : "+12ST MAX");
    } else {
        ui->text(ui->ctx, 173, 35, 1u, COL_AMBER, "GRANULAR DESTROY");
        const bool chaos = (s.store.char_b != 0u);
        ui->text(ui->ctx, chaos ? 176 : 185, 62, 3u, chaos ? sec_accent : COL_AMBER,
                 chaos ? "CHAOS" : "SOFT");

        char ibuf[20];
        s.p->format(ibuf, sizeof(ibuf), "INTENSITY %d%%", exp_pct);
        ui->rect(ui->ctx, 174, 116, 94, 20, COL_DARK);
        resona_ui_frame(ui, 174, 116, 94, 20, 1, chaos ? COL_MAGENTA : COL_AMBER);
        ui->text(ui->ctx, 179, 122, 1u, COL_WHITE, ibuf);
    }

    // 4. Right-edge vertical EXP meter (x=280..314, y=28..146)
    ui->text(ui->ctx, 288, 28, 1u, COL_DIM, "EXP");
    ui->rect(ui->ctx, 288, 39, 20, 92, COL_WELL);
    resona_ui_frame(ui, 288, 39, 20, 92, 1, COL_BORDER);
    for (int t_i = 1; t_i <= 3; ++t_i) {
        const int ty = 39 + (92 * t_i) / 4;
        ui->rect(ui->ctx, 284, ty, 3, 1, COL_DIM);
    }
    const int fill_h = static_cast<int>(n * 88.0f + 0.5f);
    if (fill_h > 0) {
        ui->rect(ui->ctx, 290, 41 + (88 - fill_h), 16, fill_h, accent);
    }
    char ebuf[8];
    s.p->format(ebuf, sizeof(ebuf), "%d%%", exp_pct);
    ui->text(ui->ctx, exp_pct >= 100 ? 284 : (exp_pct >= 10 ? 287 : 291), 136, 1u, COL_WHITE, ebuf);

    // 5. Footer bar
    ui->rect(ui->ctx, 0, 150, 320, 22, COL_HEADER);
    ui->rect(ui->ctx, 0, 150, 320, 1, COL_BORDER);
    char mbuf[16];
    s.p->format(mbuf, sizeof(mbuf), "MIX %d%%", static_cast<int>(s.store.mix));
    ui->text(ui->ctx, 8, 156, 1u, COL_WHITE, mbuf);

    ui->rect(ui->ctx, 248, 153, 64, 16, s.frozen ? accent : COL_DARK);
    resona_ui_frame(ui, 248, 153, 64, 16, 1, s.frozen ? accent : COL_BORDER);
    ui->text(ui->ctx, 260, 157, 1u, s.frozen ? COL_BG : COL_DIM, s.frozen ? "ACTIVE" : "BYPASS");

    s.p->screen_present(0, 0, 320, 172);
    s.dirty = false;
}

int init(void *state, const resona_platform *platform)
{
    AppState *s = static_cast<AppState *>(state);
    s->p = platform;
    const int splash = resona_startup_splash_apply(platform, kItgSplash, sizeof kItgSplash);
    if (splash < 0 && splash != RESONA_ERR_UNSUPPORTED && platform && platform->log) {
        platform->log("ITG Splash: boot animation could not be saved");
    }
    store_load(*s);
    s->frozen = false;
    s->exp_cc = 0u;
    connect_dsp_pack(*s);
    update_rgb(*s, true);
    s->dirty = true;
    if (s->p->log) {
        int32_t bt = -1, mch = -1;
        if (s->p->setting_get) {
            (void)s->p->setting_get(RESONA_SETTING_BT_ENABLE, &bt);
            (void)s->p->setting_get(RESONA_SETTING_MIDI_CHANNEL, &mch);
        }
        char lbuf[64];
        s->p->format(lbuf, sizeof(lbuf), "itg_freeze_box ready bt=%d midi_ch=%d", (int)bt, (int)mch);
        s->p->log(lbuf);
    }
    return 0;
}

void event(void *state, const resona_app_event *ev)
{
    AppState *s = static_cast<AppState *>(state);
    if (!ev) return;

    switch (ev->kind) {
        case RESONA_APP_EV_INPUT: {
            const resona_event &in = ev->u.input;
            if (in.input == RESONA_INPUT_SELECTOR && in.kind == RESONA_EVENT_TURN) {
                if ((in.value & 1) != 0) {
                    s->store.mode = (s->store.mode == MODE_PURE) ? MODE_GRANULAR : MODE_PURE;
                    store_save(*s);
                    sync_dsp_params(*s);
                    update_rgb(*s, false);
                    s->dirty = true;
                }
            } else if (in.input == RESONA_INPUT_SELECTOR && in.kind == RESONA_EVENT_CLICK) {
                if (s->store.mode == MODE_PURE) {
                    s->store.char_a = s->store.char_a ? 0u : 1u;
                } else {
                    s->store.char_b = s->store.char_b ? 0u : 1u;
                }
                store_save(*s);
                sync_dsp_params(*s);
                update_rgb(*s, false);
                s->dirty = true;
            } else if (in.input == RESONA_INPUT_CUSTOMIZE && in.kind == RESONA_EVENT_TURN) {
                const int32_t next = clampi(static_cast<int32_t>(s->store.mix) + in.value * 2, 0, 100);
                if (static_cast<uint8_t>(next) != s->store.mix) {
                    s->store.mix = static_cast<uint8_t>(next);
                    store_save(*s);
                    sync_dsp_params(*s);
                    s->dirty = true;
                }
            } else if (in.input == RESONA_INPUT_CUSTOMIZE && in.kind == RESONA_EVENT_CLICK) {
                s->frozen = !s->frozen;
                sync_dsp_params(*s);
                update_rgb(*s, false);
                s->dirty = true;
            }
            break;
        }
        case RESONA_APP_EV_MIDI: {
            if (ev->u.midi.len >= 3u && ev->u.midi.data) {
                const uint8_t b0 = ev->u.midi.data[0];
                const uint8_t b1 = ev->u.midi.data[1] & 0x7Fu;
                const uint8_t b2 = ev->u.midi.data[2] & 0x7Fu;
                const uint8_t status = b0 & 0xF0u;
                if (status == 0xB0u) {
                    const uint8_t cc = b1;
                    const uint8_t val = b2;
                    if (cc == 68u || cc == 11u) {
                        if (val != s->exp_cc) {
                            s->exp_cc = val;
                            if (s->dsp_ready) {
                                s->fx.param(s->dsp_handle, P_EXP, static_cast<float>(val));
                            }
                            update_rgb(*s, false);
                            s->dirty = true;
                        }
                    } else if (cc == 80u) {
                        if (val >= 64u) {
                            s->frozen = !s->frozen;
                            sync_dsp_params(*s);
                            update_rgb(*s, false);
                            s->dirty = true;
                        }
                    } else if (cc == 81u) {
                        const uint8_t m = (val >= 64u) ? MODE_GRANULAR : MODE_PURE;
                        if (m != s->store.mode) {
                            s->store.mode = m;
                            store_save(*s);
                            sync_dsp_params(*s);
                            update_rgb(*s, false);
                            s->dirty = true;
                        }
                    } else if (cc == 82u) {
                        const uint8_t c = (val >= 64u) ? 1u : 0u;
                        if (s->store.mode == MODE_PURE) s->store.char_a = c;
                        else s->store.char_b = c;
                        store_save(*s);
                        sync_dsp_params(*s);
                        update_rgb(*s, false);
                        s->dirty = true;
                    }
                    if (s->p->log) {
                        char lbuf[64];
                        s->p->format(lbuf, sizeof(lbuf), "MIDI port=%u st=0x%02X cc=%u val=%u",
                                     (unsigned)ev->u.midi.port, (unsigned)b0, (unsigned)cc, (unsigned)val);
                        s->p->log(lbuf);
                    }
                }
            }
            break;
        }
        case RESONA_APP_EV_CTRL: {
            if (s->p->log && ev->u.ctrl.data && ev->u.ctrl.len > 0u) {
                char lbuf[64];
                const uint8_t b0 = ev->u.ctrl.data[0];
                const uint8_t b1 = ev->u.ctrl.len > 1u ? ev->u.ctrl.data[1] : 0u;
                const uint8_t b2 = ev->u.ctrl.len > 2u ? ev->u.ctrl.data[2] : 0u;
                s->p->format(lbuf, sizeof(lbuf), "CTRL len=%u d=[%02X %02X %02X]",
                             (unsigned)ev->u.ctrl.len, (unsigned)b0, (unsigned)b1, (unsigned)b2);
                s->p->log(lbuf);
            }
            break;
        }
        case RESONA_APP_EV_AUDIO: {
            if (s->dsp_ready) {
                sync_dsp_params(*s);
            }
            s->dirty = true;
            break;
        }
        case RESONA_APP_EV_CHANGED: {
            if (ev->u.changed.what == RESONA_CHANGED_MODELS) {
                connect_dsp_pack(*s);
                s->dirty = true;
            }
            break;
        }
        default:
            break;
    }
}

void frame(void *state, uint32_t ms)
{
    AppState *s = static_cast<AppState *>(state);
    s->uptime_ms += ms;
    if (s->frozen || s->dirty) {
        draw_screen(*s);
    }
}

const resona_app kApp = {
    RESONA_PLATFORM_VERSION, sizeof(resona_app),
    RESONA_APP_ID, RESONA_APP_NAME, RESONA_APP_VERSION,
    sizeof(AppState), 16384u,
    init, event, frame,
};

}  // namespace

extern "C" RESONA_EXPORT const resona_app *resona_app_get(void)
{
    return &kApp;
}
