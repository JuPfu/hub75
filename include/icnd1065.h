#pragma once

#include <cstdint>
#include "hub75.hpp" // for Hub75Config

// =============================================================================
// icnd1065.h
//
// Command / configuration-register definitions for the ICND1065 HUB75 driver
// IC family, taken from the "Control Command" and "ICND1065 Register Map"
// tables in icnd1065_control_command.png.
//
// Mirrors the role of rul6024.h: every command below is identified purely by
// the *number of DCLK rising edges seen while LE (LAT) is held high* — see
// icnd1065_write_register() / icnd1065_write_control_command() in
// icnd1065.pio, and icnd1065_setup() in icnd1065.cpp for how they're used.
// =============================================================================

// ---- Control commands (LE-high pulse count == command signature) ----------
// Source: "Control Command" table, icnd1065_control_command.png.
static constexpr uint32_t ICND1065_CMD_DATA_LATCH = 1; // transfer serial data to buffers (no payload)
static constexpr uint32_t ICND1065_CMD_WR_DBG = 2;     // write debug register       (REG5, HAS payload)
static constexpr uint32_t ICND1065_CMD_VSYNC = 3;      // vertical synchronal signal (no payload)
static constexpr uint32_t ICND1065_CMD_WR_CFG1 = 4;    // write configuration register 1 (REG1, HAS payload)
static constexpr uint32_t ICND1065_CMD_RD_CFG1 = 5;    // read configuration register 1  (not used here)
static constexpr uint32_t ICND1065_CMD_WR_CFG2 = 6;    // write configuration register 2 (REG2, HAS payload)
static constexpr uint32_t ICND1065_CMD_RD_CFG2 = 7;    // read configuration register 2  (not used here)
static constexpr uint32_t ICND1065_CMD_WR_CFG3 = 8;    // write configuration register 3 (REG3, HAS payload)
static constexpr uint32_t ICND1065_CMD_RD_CFG3 = 9;    // read configuration register 3  (not used here)
static constexpr uint32_t ICND1065_CMD_WR_CFG4 = 10;   // write configuration register 4 (REG4, HAS payload)
static constexpr uint32_t ICND1065_CMD_RD_CFG4 = 11;   // read configuration register 4  (not used here)
static constexpr uint32_t ICND1065_CMD_EN_OP = 12;     // enable all output channels  (no payload)
static constexpr uint32_t ICND1065_CMD_DIS_OP = 13;    // disable all output channels (no payload)
static constexpr uint32_t ICND1065_CMD_PRE_ACT = 14;   // pre-active command          (no payload)

// ---- Configuration register values -----------------------------------------
static constexpr uint16_t ICND1065_CFG1_VALUE = 0x1F70;
static constexpr uint16_t ICND1065_CFG2_VALUE = 0xFF9C; // used if ICND1065_CFG2_PER_COLOUR is false; bits 9..1 (gain) are overwritten from panel_gain
static constexpr uint16_t ICND1065_CFG3_VALUE = 0x40F7;
static constexpr uint16_t ICND1065_CFG4_VALUE = 0x0040;
static constexpr uint16_t ICND1065_CFG5_VALUE = 0x0008;

// ---- REG2 per LED colour --------------------------------------------------
// From the register-map examples: only b14..b10 (ghost-eliminate level) differs per colour.
// Bits 9..1 (I_DIV4N + IGAIN, the current gain) of the CFG2 values below are OVERWRITTEN in
// icnd1065_setup() with the value derived from Hub75PanelConfig::panel_gain (icnd1065.cpp),
// exactly as fm6363_setup() does for the FM6363 (same CFG2 gain bits).
static constexpr uint16_t ICND1065_CFG2_BY_COLOUR[3] = {0x7F9C /*R*/, 0x679C /*G*/, 0x5F9C /*B*/};

static constexpr uint16_t ICND1065_CFG2_EXTRA = 0x8000;

static constexpr bool ICND1065_CFG2_PER_COLOUR = true;

static constexpr uint8_t ICND1065_LANE_OF[6] = {0, 1, 2, 3, 4, 5};

static constexpr uint32_t ICND1065_GCLK_RISES = 128;

inline constexpr uint32_t ICND1065_DCLK_HZ = 5'000'000; // datasheet: <= 25 MHz, >= 40 ns per phase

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

// -----------------------------------------------------------------------------
// icnd1065_initialize()
//
// Claims a free PIO state machine covering the GPIO range used by this
// ICND1065 chain (data pins + CLK/LE/OEN), runs the configuration sequence,
// then releases the state machine and PIO program again so ICND1065 scanning
// (icnd1065_row / icnd1065_pixel_stream) can use that PIO block afterwards.
//
// Not reentrant: internally caches Cfg in a single file-scope static, so
// only one ICND1065 chain can be initialized "in flight" at a time.
// Safe to call once per chain, sequentially, at start-up.
// -----------------------------------------------------------------------------
void icnd1065_initialize(Hub75Config Cfg);
