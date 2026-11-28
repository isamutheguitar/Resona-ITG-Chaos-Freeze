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
// params.h: parameters for ITG Chaos Freeze DSP (org.itg.freeze-dsp).
#ifndef PARAMS_H
#define PARAMS_H

#include <stdint.h>
#include <resona/module.h>

enum Param : uint32_t {
    P_FREEZE = 0,
    P_MODE = 1,
    P_CHAR = 2,
    P_MIX = 3,
    P_EXP = 4,
    P_COUNT = 5,
};

enum FreezeMode : uint32_t {
    MODE_PURE = 0,      // SpectralFreeze (phase-locked spectral freeze + spectral pitch blast)
    MODE_GRANULAR = 1,  // Granular Pad / Destroy
    MODE_COUNT = 2,
};

static const char *const kFreezeChoices[2] = {"BYPASS", "FROZEN"};
static const char *const kModeChoices[2] = {"SpectralFreeze", "Granular Pad"};
static const char *const kCharChoices[2] = {"+24/SOFT", "+12/CHAOS"};

// name (<= 12 chars), min, max, default, unit
const resona_param kParams[P_COUNT] = {
    {"FREEZE", 0.0f,   1.0f,  0.0f, ""},
    {"MODE",   0.0f,   1.0f,  0.0f, ""},
    {"CHAR",   0.0f,   1.0f,  0.0f, ""},
    {"MIX",    0.0f, 100.0f, 75.0f, "%"},
    {"EXP",    0.0f, 127.0f,  0.0f, ""},
};

const resona_param_ext kParamExt[P_COUNT] = {
    {RESONA_PARAM_CHOICE | RESONA_PARAM_STEPPED, 1.0f, 2u, kFreezeChoices},
    {RESONA_PARAM_CHOICE | RESONA_PARAM_STEPPED, 1.0f, 2u, kModeChoices},
    {RESONA_PARAM_CHOICE | RESONA_PARAM_STEPPED, 1.0f, 2u, kCharChoices},
    {RESONA_PARAM_STEPPED, 1.0f, 0u, nullptr},
    {RESONA_PARAM_STEPPED, 1.0f, 0u, nullptr},
};

#endif
