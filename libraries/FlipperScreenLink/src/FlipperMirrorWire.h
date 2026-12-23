/* FlipperMirrorWire - a drop-in replacement for Wire that mirrors an SSD1306 /
 * SH1106 display to a Flipper Zero instead of to a panel.
 *
 * Any sketch that drives its OLED over I2C - Adafruit_SSD1306, U8g2 in its
 * Arduino I2C mode, esp8266-oled-ssd1306, a hand-rolled driver - writes the
 * same command and data stream. This class accepts that stream, decodes it into
 * a framebuffer and sends the frame on to the Flipper, so the display code
 * itself does not change. Pass it where the sketch passes Wire:
 *
 *     #include <FlipperMirrorWire.h>
 *     FlipperMirrorWire FlipperWire;
 *     Adafruit_SSD1306 display(128, 64, &FlipperWire, -1);
 *
 *     void setup() {
 *         Serial.begin(FLIPPERZERO_SERIAL_BAUD);
 *         FlipperWire.begin();          // instead of Wire.begin()
 *         display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
 *     }
 *
 * A frame is sent when the addressed window has been filled, which is what one
 * display() call does, plus a timeout for drivers that write page by page.
 *
 * It is write-only: requestFrom() returns nothing, so a driver that reads the
 * panel back is not supported. None of the common ones do.
 */

#ifndef FLIPPER_MIRROR_WIRE_H
#define FLIPPER_MIRROR_WIRE_H

#include <Arduino.h>
#include <Stream.h>
#include "FlipperScreenLink.h"

#ifndef FLIPPER_MIRROR_WIRE_IDLE_FLUSH_MS
// A driver that writes one page per transmission gets its frame sent after this
// long without further data.
#define FLIPPER_MIRROR_WIRE_IDLE_FLUSH_MS 20
#endif

class FlipperMirrorWire : public Stream {
  public:
    explicit FlipperMirrorWire(Stream& out = Serial) : _link(_shadow, out) {}

    // --- the bits of the TwoWire API a display driver uses ---
    void begin() {}
    void begin(int sda, int scl) { (void)sda; (void)scl; }
    void setClock(uint32_t hz) { (void)hz; }
    void beginTransmission(uint8_t address) {
        _addressed = (_i2cAddress == 0 || address == _i2cAddress);
        _control = 0xFF;
    }
    uint8_t endTransmission(uint8_t sendStop = true) {
        (void)sendStop;
        return 0; // success: a display driver only checks for 0
    }
    uint8_t requestFrom(uint8_t address, uint8_t count) {
        (void)address;
        (void)count;
        return 0; // write-only
    }

    // --- Stream / Print ---
    size_t write(uint8_t value) override {
        if (!_addressed) return 1;

        if (_control == 0xFF) { // first byte of a transmission is the control byte
            _control = value;
            return 1;
        }
        if (_control & 0x40) {
            data(value);
        } else {
            command(value);
        }
        // Co bit clear means the rest of the transmission is all of one kind,
        // which is how every driver sends it.
        return 1;
    }
    size_t write(const uint8_t* buffer, size_t size) override {
        for (size_t i = 0; i < size; i++) write(buffer[i]);
        return size;
    }
    int available() override { return 0; }
    int read() override { return -1; }
    int peek() override { return -1; }
    void flush() override {}

    /* Call from loop() if your driver writes page by page: it sends a screen
     * that has gone quiet, and retries one the link was too busy to take. A
     * driver that sets a window and fills it needs nothing. */
    void update() {
        if (_dirty && (uint32_t)(millis() - _lastData) >= FLIPPER_MIRROR_WIRE_IDLE_FLUSH_MS) {
            send();
        }
    }

    /* Mirror only this I2C address; 0 (the default) mirrors every address. */
    void setDisplayAddress(uint8_t address) { _i2cAddress = address; }

    void announce() { _link.announce(); }
    const uint8_t* framebuffer() const { return _buffer; }
    bool inverted() const { return _inverted; }

  private:
    void command(uint8_t value) {
        if (_pending > 0) { // argument of a multi-byte command
            _pending--;
            if (_commandCode == 0x20) {
                _addressMode = value & 0x03;
            } else if (_commandCode == 0x21 || _commandCode == 0x22) {
                windowArgument(value);
            }
            return;
        }

        switch (value) {
        case 0x21: // set column address: start, end
            _commandCode = value;
            _pending = 2;
            _argStage = 0;
            break;
        case 0x22: // set page address: start, end
            _commandCode = value;
            _pending = 2;
            _argStage = 0;
            break;
        case 0x20: // memory addressing mode
        case 0x81: // contrast
        case 0xA8: // multiplex ratio
        case 0xD3: // display offset
        case 0xD5: // clock divide
        case 0xD9: // pre-charge
        case 0xDA: // COM pins
        case 0xDB: // VCOM deselect
        case 0x8D: // charge pump
            _commandCode = value;
            _pending = 1;
            break;
        case 0xA6:
            _inverted = false;
            break;
        case 0xA7:
            _inverted = true;
            break;
        default:
            if (value <= 0x0F) { // page mode: low column nibble
                _column = (_column & 0xF0) | value;
            } else if (value >= 0x10 && value <= 0x1F) { // page mode: high nibble
                _column = (_column & 0x0F) | (uint8_t)((value & 0x0F) << 4);
            } else if (value >= 0xB0 && value <= 0xB7) { // page mode: page
                _page = value & 0x07;
                _pageStart = _page;
                _pageEnd = _page;
                _columnStart = _column;
                _columnEnd = FZ_SCREEN_WIDTH - 1;
            }
            break;
        }
    }

    /* 0x21/0x22 arguments arrive through command(); capture them here instead of
     * in the generic path so the window stays consistent. */
    void windowArgument(uint8_t value) {
        if (_commandCode == 0x21) {
            if (_argStage == 0) {
                _columnStart = value;
            } else {
                _columnEnd = value;
                _column = _columnStart;
            }
        } else {
            if (_argStage == 0) {
                _pageStart = value;
            } else {
                _pageEnd = value;
                _page = _pageStart;
            }
        }
        _argStage++;
    }

    void data(uint8_t value) {
        if (_page < FZ_SCREEN_PAGES && _column < FZ_SCREEN_WIDTH) {
            _buffer[(uint16_t)_page * FZ_SCREEN_WIDTH + _column] = value;
            _dirty = true;
        }
        _lastData = millis();

        if (_addressMode == 0x01) { // vertical: down the page column first
            if (_page >= _pageEnd) {
                _page = _pageStart;
                if (_column >= _columnEnd) {
                    _column = _columnStart;
                    send();
                } else {
                    _column++;
                }
            } else {
                _page++;
            }
        } else { // horizontal (0x00) and page (0x02) mode
            if (_column >= _columnEnd) {
                _column = _columnStart;
                if (_addressMode == 0x00) {
                    if (_page >= _pageEnd) {
                        _page = _pageStart;
                        send();
                    } else {
                        _page++;
                    }
                } else if (_page >= FZ_SCREEN_PAGES - 1) {
                    /* Page mode: the driver sets one page at a time, so wait for
                     * the sweep to reach the last page and send the screen in
                     * one go. A driver that touches only some pages, and so
                     * never reaches page 7, is covered by update(). */
                    send();
                }
            } else {
                _column++;
            }
        }
    }

    void send() {
        if (!_dirty) return;

        bool sent;
        if (_inverted) {
            uint8_t flipped[FZ_SCREEN_BYTES];
            for (uint16_t i = 0; i < FZ_SCREEN_BYTES; i++) flipped[i] = (uint8_t)~_buffer[i];
            sent = _link.mirror(flipped);
        } else {
            sent = _link.mirror(_buffer);
        }

        // The link rate-limits, so a frame may not have gone out. Stay dirty and
        // try again from update() or when the next window completes, otherwise
        // these pixels would never reach the Flipper.
        if (sent) _dirty = false;
    }

    uint8_t _shadow[FZ_SCREEN_BYTES] = { 0 };
    FlipperScreenLink _link;
    uint8_t _buffer[FZ_SCREEN_BYTES] = { 0 };

    uint8_t _i2cAddress = 0;
    bool _addressed = true;
    uint8_t _control = 0xFF;

    uint8_t _commandCode = 0;
    uint8_t _pending = 0;
    uint8_t _argStage = 0;

    uint8_t _addressMode = 0x02; // SSD1306 resets into page mode
    uint8_t _column = 0, _page = 0;
    uint8_t _columnStart = 0, _columnEnd = FZ_SCREEN_WIDTH - 1;
    uint8_t _pageStart = 0, _pageEnd = FZ_SCREEN_PAGES - 1;

    bool _inverted = false;
    bool _dirty = false;
    uint32_t _lastData = 0;

    friend class FlipperMirrorWireTest;
};

#endif /* FLIPPER_MIRROR_WIRE_H */
