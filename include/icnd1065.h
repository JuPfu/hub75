#pragma once

#include <cstdint>
#include "hub75.hpp" // for Hub75Config

// =============================================================================
// icnd1065.h
//
// Command and register definitions for the ICND1065, taken from the ESP32
// driver that runs on real hardware (leddrivers.h / leddrivers.cpp of
// nimakolahi/hub75-icn1065). A command is identified by the number of DCLK
// rising edges seen while LE is high.
// =============================================================================

// ---- Commands (LE-high pulse count) -----------------------------------------
static constexpr uint32_t ICND1065_CMD_DATA_LATCH = 1;  // end of every pixel transaction
static constexpr uint32_t ICND1065_CMD_VSYNC = 3;       // resets the chip's row counter
static constexpr uint32_t ICND1065_CMD_REG_LATCH = 5;   // commits one register word
static constexpr uint32_t ICND1065_CMD_PRE_ACT1 = 11;
static constexpr uint32_t ICND1065_CMD_PRE_ACT2 = 14;

// Every register write is framed by four fixed words (unlock, unlock, register, lock, lock).
static constexpr uint16_t ICND1065_WRAPPER[4] = {0x00AA, 0x01AA, 0x0055, 0x0155};

// ---- Register map: high byte = register address, low byte = value -----------
static constexpr uint32_t ICND1065_REG_CNT = 38;
static constexpr uint32_t ICND1065_REG_FIRST = 2; // entries 0 and 1 are the unlock words above
static constexpr uint8_t ICND1065_REG_SCAN = 0x02; // low byte: scan depth - 1 (set at runtime)
static constexpr uint8_t ICND1065_REG_GAIN = 0x1C; // low 5 bits: gain 0..31 over base 0x60 (set at runtime)

// Table of a 64x32 1/8-scan ICND1065L panel (ESP32 driver, hardware-tested there).
// The scan register and the gain register are overwritten in icnd1065_setup().
static constexpr uint16_t ICND1065_REG_VALUE[ICND1065_REG_CNT] = {
    0x00aa, 0x01aa, 0x022a, 0x0335, 0x0412, 0x0500, 0x0601, 0x0720,
    0x0c18, 0x0d01, 0x0e86, 0x0f01, 0x1040, 0x1127, 0x1200, 0x1300,
    0x1400, 0x1500, 0x1600, 0x1800, 0x1906, 0x1c7f, 0x1dca, 0x1e73,
    0x1f00, 0x2000, 0x2100, 0x2200, 0x2300, 0x2400, 0x2500, 0x2600,
    0x2700, 0x7000, 0x7100, 0x7200, 0x7300, 0x74a0};
static_assert(ICND1065_REG_CNT == 38, "register table size");

// ---- Current gain ------------------------------------------------------------
// panel_gain 0..100 % maps linearly onto gain 0..ICND1065_GAIN_MAX.
// 27 is the top of the 18..27 range used by most panel profiles of board707/DMD_STM32 (the ESP32
// driver itself uses 31 = maximum). Raising it raises the LED current continuously: check the
// supply and the thermal rating of the module before going above 27.
static constexpr int32_t ICND1065_GAIN_MAX = 27;
static constexpr int8_t ICND1065_GAIN_TRIM[3] = {0, 0, 0}; // white balance: R, G, B gain offset

constexpr uint16_t icnd1065_gain_reg(uint32_t percent, int32_t trim)
{
    if (percent > 100u)
        percent = 100u;
    int32_t g = static_cast<int32_t>((percent * static_cast<uint32_t>(ICND1065_GAIN_MAX) + 50u) / 100u) + trim;
    if (g < 0)
        g = 0;
    if (g > 31)
        g = 31;
    return static_cast<uint16_t>((static_cast<uint16_t>(ICND1065_REG_GAIN) << 8) | 0x60u | static_cast<uint32_t>(g));
}
static_assert(icnd1065_gain_reg(0, 0) == 0x1c60, "0 %: gain 0");
static_assert(icnd1065_gain_reg(100, 0) == 0x1c7b, "100 %: gain 27");
static_assert(icnd1065_gain_reg(100, 10) == 0x1c7f, "trim is clamped to gain 31");

// ---- Lanes, clocks -----------------------------------------------------------
static constexpr uint8_t ICND1065_LANE_OF[6] = {0, 1, 2, 3, 4, 5};

static constexpr uint32_t ICND1065_GCLK_RISES = 128; // still used by the row program (to be replaced)
static constexpr uint32_t ICND1065_ROW_SLOT_CYCLES = 256;

inline constexpr uint32_t ICND1065_DCLK_HZ = 5'000'000; // ESP32 reference: 5 MHz; datasheet max 25 MHz

constexpr bool icnd1065_lane_map_valid()
{
    uint32_t seen = 0;
    for (uint32_t k = 0; k < 6; ++k)
    {
        if (ICND1065_LANE_OF[k] > 5)
            return false;
        seen |= 1u << ICND1065_LANE_OF[k];
    }
    return seen == 0x3Fu;
}
static_assert(icnd1065_lane_map_valid(), "ICND1065_LANE_OF must be a permutation of 0..5");

// Colour (0 = R, 1 = G, 2 = B) physically driven by data lane n
constexpr uint32_t icnd1065_lane_colour(uint32_t lane)
{
    for (uint32_t k = 0; k < 6; ++k)
        if (ICND1065_LANE_OF[k] == lane)
            return k % 3;
    return 0;
}

// Software white balance, Q8 (256 = 1.0). Lower the colours that look too strong.
static constexpr uint16_t ICND1065_WHITE_BALANCE_Q8[3] = {256, 256, 256};

// Runs the one-time register sequence, then releases PIO program and state machine again.
// scan_depth: number of row addresses (Hub75Driver::SCAN_DEPTH).
void icnd1065_initialize(Hub75Config Cfg, uint32_t scan_depth);