// =============================================================================
// icnd1065.cpp
//
// One-time register sequence for a chain of ICND1065 driver ICs, following the
// ESP32 driver that runs on real hardware. Per register:
//
//   VSYNC (3) | PRE_ACT1 (11) | PRE_ACT2 (14)
//   | 0x00AA | 0x01AA | register word | 0x0055 | 0x0155      (5 LE pulses each)
//
// Every block is `display_width` bits wide (the 16-bit word repeated per chip).
// Runs BEFORE scanning starts; it borrows PIO and GPIOs and hands them back.
// =============================================================================

#include <cstdint>
#include <cassert>
#include <algorithm>
#include <vector>

#include "pico/stdlib.h"
#include "hardware/pio.h"

#include "hub75.hpp"
#include "icnd1065.pio.h"

#include "icnd1065.h"

static Hub75Config cfg; // not reentrant, same caveat as rul6024.cpp

// Five DMA-word images, sent in this order for every register:
//   0: 0x00AA, 1: 0x01AA, 2: the register word, 3: 0x0055, 4: 0x0155
static constexpr uint32_t SLOT_WRAPPER_FOR[4] = {0, 1, 3, 4};
static constexpr uint32_t SLOT_REGISTER = 2;
static constexpr uint32_t REGISTER_SLOT_COUNT = 5;

static std::vector<uint32_t> register_dma_buffer;

static void ensure_register_dma_buffer_capacity(uint32_t display_width)
{
    assert(display_width > 0);
    assert(display_width % 16 == 0); // an integral number of 16-bit chips
    register_dma_buffer.assign(static_cast<size_t>(REGISTER_SLOT_COUNT) * display_width, 0);
}

static inline uint32_t *register_slot(uint32_t slot, uint32_t display_width)
{
    assert(slot < REGISTER_SLOT_COUNT);
    return &register_dma_buffer[static_cast<size_t>(slot) * display_width];
}

// Six 16-bit lane values -> `display_width` words (one per CLK), MSB first, repeated per chip.
// Bit n of every word goes to data lane n (data_base_pin + n).
static void prepare_register_dma_lanes(const uint16_t lane_value[6], uint32_t *dst, uint32_t display_width)
{
    const uint32_t chips = display_width / 16;
    for (uint32_t chip = 0; chip < chips; ++chip)
        for (int bit = 15; bit >= 0; --bit)
        {
            uint32_t w = 0;
            for (uint32_t lane = 0; lane < 6; ++lane)
                w |= ((static_cast<uint32_t>(lane_value[lane]) >> bit) & 1u) << lane;
            *dst++ = w;
        }
}

static void prepare_register_dma(uint16_t value, uint32_t *dst, uint32_t display_width)
{
    const uint16_t lanes[6] = {value, value, value, value, value, value};
    prepare_register_dma_lanes(lanes, dst, display_width);
}

// Register word of table entry `idx` for each of the six lanes.
static void build_register_lanes(uint32_t idx, uint32_t scan_depth, uint16_t lane_value[6])
{
    const uint16_t base = ICND1065_REG_VALUE[idx];
    const uint8_t addr = static_cast<uint8_t>(base >> 8);

    for (uint32_t n = 0; n < 6; ++n)
    {
        uint16_t v = base;
        if (addr == ICND1065_REG_SCAN)
            v = static_cast<uint16_t>((base & 0xFF00u) | (scan_depth - 1u));
        else if (addr == ICND1065_REG_GAIN)
            v = icnd1065_gain_reg(cfg.panel.panel_gain, ICND1065_GAIN_TRIM[icnd1065_lane_colour(n)]);
        lane_value[n] = v;
    }
}

static void icnd1065_wait_idle(PIO pio, uint sm, uint offset)
{
    while (!pio_sm_is_tx_fifo_empty(pio, sm))
        tight_loop_contents();
    while (pio_sm_get_pc(pio, sm) != offset)
        tight_loop_contents();
    // CLK = 0, LE = 0, ROW = 0 (ROW is the OE pin: idle low, no row pulse)
    pio_sm_exec(pio, sm, pio_encode_set(pio_pins, 0b000));
}

// ROW pulse that restarts the scan after VSYNC/PRE_ACT (DMD_STM32 init_mux()):
// `lead` idle clocks
// `row_clocks` clocks with ROW high
// `tail` idle clocks
// The write_register program is stalled in "pull", so the pins can be driven via exec.
static void icnd1065_row_restart(PIO pio, uint sm, uint32_t lead, uint32_t row_clocks, uint32_t tail)
{
    const uint32_t total = lead + row_clocks + tail;
    for (uint32_t i = 0; i < total; ++i)
    {
        const uint32_t row = (i >= lead && i < lead + row_clocks) ? 0b100u : 0u;    // bit 2 = ROW (OE pin)
        pio_sm_exec_wait_blocking(pio, sm, pio_encode_set(pio_pins, row | 0b001u)); // CLK high
        busy_wait_us_32(1);
        pio_sm_exec_wait_blocking(pio, sm, pio_encode_set(pio_pins, row)); // CLK low
        busy_wait_us_32(1);
    }
}

static void icnd1065_setup(PIO pio, uint sm, uint offset, uint32_t scan_depth)
{
    assert(scan_depth >= 1 && scan_depth <= 64);

    const uint32_t display_width = cfg.panel.matrix_panel_width * cfg.panel.chain_cols * cfg.panel.chain_rows;
    ensure_register_dma_buffer_capacity(display_width);

    // the four fixed wrapper words never change
    for (uint32_t k = 0; k < 4; ++k)
        prepare_register_dma(ICND1065_WRAPPER[k], register_slot(SLOT_WRAPPER_FOR[k], display_width), display_width);

    icnd1065_write_register_program_init(pio, sm, offset, cfg.pins.data_base_pin, cfg.pins.clk_pin);

    for (uint32_t idx = ICND1065_REG_FIRST; idx < ICND1065_REG_CNT; ++idx)
    {
        uint16_t lane_value[6];
        build_register_lanes(idx, scan_depth, lane_value);
        // safe while the previous write is still draining: put_blocking copies the words into the FIFO
        prepare_register_dma_lanes(lane_value, register_slot(SLOT_REGISTER, display_width), display_width);

        icnd1065_write_control_command(pio, sm, ICND1065_CMD_VSYNC);
        icnd1065_write_control_command(pio, sm, ICND1065_CMD_PRE_ACT1);
        icnd1065_write_control_command(pio, sm, ICND1065_CMD_PRE_ACT2);

        icnd1065_wait_idle(pio, sm, offset);      // FIFO drained, SM stalled in pull
        icnd1065_row_restart(pio, sm, 8, 12, 88); // 8 pad clocks, ROW 12, 88 idle (as DMD_STM32)

        for (uint32_t slot = 0; slot < REGISTER_SLOT_COUNT; ++slot)
            icnd1065_write_register(pio, sm, display_width, ICND1065_CMD_REG_LATCH, register_slot(slot, display_width));
    }
}

void icnd1065_initialize(Hub75Config Cfg, uint32_t scan_depth)
{
    cfg = Cfg;

    uint sm;
    PIO pio;
    uint offset;

    size_t gpio_pins[] = {
        cfg.pins.data_base_pin,
        cfg.pins.data_base_pin + 5,
        cfg.pins.clk_pin,
        cfg.pins.strobe_pin,
        cfg.pins.oen_pin};
    size_t n = sizeof(gpio_pins) / sizeof(gpio_pins[0]);

    size_t min_gpio = *std::min_element(gpio_pins, gpio_pins + n);
    size_t max_gpio = *std::max_element(gpio_pins, gpio_pins + n);

    if (!pio_claim_free_sm_and_add_program_for_gpio_range(
            &icnd1065_write_register_program,
            &pio, &sm, &offset,
            min_gpio, static_cast<uint>(max_gpio - min_gpio + 1), true))
    {
        panic("Failed to claim PIO SM for icnd1065_write_register_program\n");
        return;
    }

    icnd1065_setup(pio, sm, offset, scan_depth);
    icnd1065_wait_idle(pio, sm, offset);

    pio_sm_set_enabled(pio, sm, false);
    pio_remove_program(pio, &icnd1065_write_register_program, offset);
    pio_sm_unclaim(pio, sm);
}