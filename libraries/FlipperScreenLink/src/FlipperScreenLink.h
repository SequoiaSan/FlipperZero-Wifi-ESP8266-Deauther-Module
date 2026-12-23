/* FlipperScreenLink - mirror an Arduino module's 128x64 display to a Flipper Zero.
 *
 * This header is the whole protocol side: framing, the boot handshake and
 * dirty-page tracking. It knows nothing about any display library, so it is
 * shared by every front-end in this library.
 *
 * MIT licensed, like the rest of this repository.
 */

#ifndef FLIPPER_SCREEN_LINK_H
#define FLIPPER_SCREEN_LINK_H

#include <Arduino.h>
#include "FlipperScreenProtocol.h"

#ifndef FLIPPER_SCREEN_LINK_FULL_FRAME_INTERVAL_MS
// Send a complete screen at least this often, even when nothing changed, so a
// frame lost to noise cannot leave the Flipper showing a stale picture.
#define FLIPPER_SCREEN_LINK_FULL_FRAME_INTERVAL_MS 2000
#endif

#ifndef FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS
/* A full frame is 1030 bytes, which takes 45 ms at 230400 baud, so a sketch that
 * redraws an animation as fast as it can would otherwise fill the link and leave
 * the Flipper no time to parse. Changes that are skipped are not lost: the
 * comparison against the shadow buffer only runs when a frame is actually sent,
 * so they go out with the next one. */
#define FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS 50
#endif

class FlipperScreenLink {
  public:
    /* shadow points at FZ_SCREEN_BYTES of scratch memory used to work out which
     * pages changed. The link does not own it: a display library that already
     * keeps a back buffer can hand that one over and pay nothing extra. */
    FlipperScreenLink(uint8_t* shadow = NULL, Stream& out = Serial) : _out(out), _shadow(shadow) {}

    /* For a front-end whose buffer is allocated later than the constructor. */
    void setShadow(uint8_t* shadow) { _shadow = shadow; }

    /* Call once from setup(), after Serial.begin(FLIPPERZERO_SERIAL_BAUD).
     * The Flipper app waits for this line before it draws anything. */
    void announce() {
        _out.write((const uint8_t*)(MODULE_CONTEXT_INITIALIZATION "\n"),
                   sizeof(MODULE_CONTEXT_INITIALIZATION));
        _lastFullFrame = millis();
    }

    /* Hand over a 1024-byte framebuffer in SSD1306 layout: 8 pages of 128
     * bytes, one byte = 8 vertically stacked pixels, LSB on top. Only the pages
     * that changed since the last call go out, with a full frame at least every
     * FLIPPER_SCREEN_LINK_FULL_FRAME_INTERVAL_MS. Returns true if anything was
     * sent. */
    bool mirror(const uint8_t* framebuffer) {
        if ((uint32_t)(millis() - _lastFrame) < FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS) {
            return false;
        }

        if (_shadow == NULL) { // no dirty tracking: send everything
            sendFrame(FZ_FRAME_TYPE_FULL, NULL, 0, framebuffer, FZ_SCREEN_BYTES);
            _lastFullFrame = millis();
            return true;
        }

        uint8_t firstPage = 0xFF;
        uint8_t lastPage = 0;

        for (uint8_t page = 0; page < FZ_SCREEN_PAGES; page++) {
            const uint16_t base = (uint16_t)page * FZ_SCREEN_WIDTH;
            bool changed = false;

            for (uint8_t x = 0; x < FZ_SCREEN_WIDTH; x++) {
                if (_shadow[base + x] != framebuffer[base + x]) {
                    _shadow[base + x] = framebuffer[base + x];
                    changed = true;
                }
            }

            if (changed) {
                if (firstPage == 0xFF) firstPage = page;
                lastPage = page;
            }
            yield();
        }

        if ((uint32_t)(millis() - _lastFullFrame) >= FLIPPER_SCREEN_LINK_FULL_FRAME_INTERVAL_MS) {
            sendFullFrame(framebuffer);
            return true;
        }
        if (firstPage == 0xFF) return false;

        const uint8_t head[2] = { firstPage, lastPage };
        sendFrame(FZ_FRAME_TYPE_PAGES, head, sizeof(head),
                  framebuffer + (uint16_t)firstPage * FZ_SCREEN_WIDTH,
                  (uint16_t)(lastPage - firstPage + 1) * FZ_SCREEN_WIDTH);
        return true;
    }

    /* Send the whole screen whatever changed. */
    void sendFullFrame(const uint8_t* framebuffer) {
        if (_shadow != NULL) memcpy(_shadow, framebuffer, FZ_SCREEN_BYTES);
        sendFrame(FZ_FRAME_TYPE_FULL, NULL, 0, framebuffer, FZ_SCREEN_BYTES);
        _lastFullFrame = millis();
    }

  private:
    void sendFrame(uint8_t type, const uint8_t* head, uint8_t headLen,
                   const uint8_t* pixels, uint16_t pixelLen) {
        const uint16_t len = headLen + pixelLen;
        uint8_t checksum = type ^ (uint8_t)(len & 0xFF) ^ (uint8_t)(len >> 8);

        const uint8_t header[FZ_FRAME_HEADER_SIZE] = {
            FZ_FRAME_MAGIC_0, FZ_FRAME_MAGIC_1, type,
            (uint8_t)(len & 0xFF), (uint8_t)(len >> 8)
        };
        _out.write(header, sizeof(header));

        for (uint8_t i = 0; i < headLen; i++) checksum ^= head[i];
        if (headLen > 0) _out.write(head, (size_t)headLen);

        for (uint16_t i = 0; i < pixelLen; i++) checksum ^= pixels[i];
        _out.write(pixels, (size_t)pixelLen);

        _out.write(&checksum, (size_t)1);
        _lastFrame = millis();
    }

    Stream& _out;
    uint8_t* _shadow;
    uint32_t _lastFullFrame = 0;
    uint32_t _lastFrame = 0;
};

#endif /* FLIPPER_SCREEN_LINK_H */
