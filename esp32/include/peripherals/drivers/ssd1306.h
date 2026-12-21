#pragma once

#include <peripherals/display/canvas.h>
#include <peripherals/i2c_bus.h>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

/**
 * A 128 x 64 SSD1306 OLED on the bus the servos are on. The picture is drawn into frame() and goes out a piece at a
 * time: each flush() sends at most one run of CHUNK columns that differs from what the panel shows, about 0.6 ms at
 * 400 kHz, so the control task never waits longer than that for the bus.
 */
class Ssd1306 {
  public:
    static constexpr int CHUNK = 16;
    static constexpr int CHUNKS = Canvas::PAGES * Canvas::WIDTH / CHUNK;

    /**
     * Sets the panel up, still dark: it lights once the first picture is all sent, as its memory starts random. The
     * chip has no ID to read, so whatever answers at the address is taken for it. False without an answer or memory.
     */
    bool begin(uint8_t address, bool flipped) {
        _active = false;
        if (!I2CBus::instance().probe(address)) return false;
        // 2 KB of heap that only a robot with a display spends.
        if (!_buffers) _buffers.reset(new (std::nothrow) Buffers());
        if (!_buffers) return false;
        _address = address;
        const uint8_t setup[] = {
            DISPLAY_OFF,
            0xD5, 0x80,                             // clock: the default
            0xA8, 0x3F,                             // 64 rows
            0xD3, 0x00,                             // no vertical offset
            0x40,                                   // from memory row 0
            0x8D, 0x14,                             // the charge pump makes the panel's voltage from 3.3 V
            0x20, 0x02,                             // page addressing
            uint8_t(flipped ? 0xA0 : 0xA1),         // columns, and
            uint8_t(flipped ? 0xC0 : 0xC8),         // rows, turned together
            0xDA, 0x12,                             // the 128 x 64 panel's row wiring
            0x81, 0x7F,                             // half contrast: a picture that hardly changes burns in
            0xD9, 0xF1, 0xDB, 0x40,                 // precharge and deselect level for the charge pump
            0x2E, 0xA4, 0xA6,                       // no scrolling, show the memory, not inverted
        };
        if (!commands(setup, sizeof(setup))) return false;
        _stale = ALL_STALE;
        _next = 0;
        _lit = false;
        _active = true;
        return true;
    }

    /** Darkens the panel, which would go on showing its last picture, and gives the memory back. */
    void stop() {
        if (_active) commands(&DISPLAY_OFF, 1);
        _active = false;
        _buffers.reset();
    }

    bool active() const { return _active; }

    /** The picture to draw into; only while active. */
    Canvas &frame() { return _buffers->frame; }

    /** Sends the next piece that changed, if any. False when the display stopped answering, which ends it. */
    bool flush() {
        if (!_active) return false;
        for (int i = 0; i < CHUNKS; i++) {
            const int chunk = (_next + i) % CHUNKS;
            if (!changed(chunk)) continue;
            _next = (chunk + 1) % CHUNKS;
            return _active = send(chunk);
        }
        if (!_lit) _active = _lit = commands(&DISPLAY_ON, 1);
        return _active;
    }

  private:
    static constexpr uint8_t DISPLAY_OFF = 0xAE, DISPLAY_ON = 0xAF;
    // Control bytes: what follows is all commands, one command, or all picture.
    static constexpr uint8_t COMMANDS = 0x00, ONE_COMMAND = 0x80, DATA = 0x40;
    static constexpr uint64_t ALL_STALE = ~0ULL;
    static_assert(CHUNKS == 64, "a bit of _stale for each chunk");

    struct Buffers {
        Canvas frame, shown;
    };

    static uint8_t *at(Canvas &canvas, int chunk) { return &canvas.pages[0][0] + chunk * CHUNK; }

    bool changed(int chunk) {
        return (_stale >> chunk & 1) || memcmp(at(_buffers->frame, chunk), at(_buffers->shown, chunk), CHUNK) != 0;
    }

    // The position and the picture in one transfer, so nothing on the bus comes between them.
    bool send(int chunk) {
        const int page = chunk * CHUNK / Canvas::WIDTH, column = chunk * CHUNK % Canvas::WIDTH;
        uint8_t bytes[6 + CHUNK] = {uint8_t(0xB0 | page),          ONE_COMMAND, uint8_t(column & 0x0F),
                                    ONE_COMMAND, uint8_t(0x10 | column >> 4), DATA};
        memcpy(bytes + 6, at(_buffers->frame, chunk), CHUNK);
        if (I2CBus::instance().writeReg(_address, ONE_COMMAND, bytes, sizeof(bytes)) != ESP_OK) return false;
        memcpy(at(_buffers->shown, chunk), bytes + 6, CHUNK);
        _stale &= ~(1ULL << chunk);
        return true;
    }

    bool commands(const uint8_t *bytes, size_t length) {
        return I2CBus::instance().writeReg(_address, COMMANDS, bytes, length) == ESP_OK;
    }

    std::unique_ptr<Buffers> _buffers;
    uint8_t _address = 0;
    bool _active = false;
    bool _lit = false;
    uint64_t _stale = ALL_STALE; // chunks of the panel's memory that are unknown
    int _next = 0;               // where the search starts, so a part that keeps changing cannot hold up the rest
};
