/**
 * The MIT License (MIT)
 *
 * Copyright (c) 2018 by ThingPulse, Daniel Eichhorn
 * Copyright (c) 2018 by Fabrice Weinberg
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 * ThingPulse invests considerable time and money to develop these open source libraries.
 * Please support us by buying our products (and not the clones) from
 * https://thingpulse.com
 *
 */

#ifndef FlipperZeroSerial_h
#define FlipperZeroSerial_h

#include "../esp8266-oled-ssd1306-4.1.0/OLEDDisplay.h"
#include "../../FlipperZeroWiFiDeauthModuleDefines.h"

//--------------------------------------

// Send a complete screen at least this often, even when nothing changed, so a
// frame lost to noise cannot leave the Flipper showing a stale picture.
#define FLIPPERZERO_FULL_FRAME_INTERVAL_MS 2000

class FlipperZeroSerial : public OLEDDisplay {
  private:
    uint32_t lastFullFrame = 0;

    void sendFrame(uint8_t type, const uint8_t* head, uint8_t headLen,
                   const uint8_t* pixels, uint16_t pixelLen) {
      uint16_t len = headLen + pixelLen;
      uint8_t checksum = type ^ (uint8_t)(len & 0xFF) ^ (uint8_t)(len >> 8);

      uint8_t header[FZ_FRAME_HEADER_SIZE] = {
        FZ_FRAME_MAGIC_0, FZ_FRAME_MAGIC_1, type,
        (uint8_t)(len & 0xFF), (uint8_t)(len >> 8)
      };
      Serial.write(header, sizeof(header));

      for (uint8_t i = 0; i < headLen; i++) checksum ^= head[i];
      if (headLen > 0) Serial.write(head, headLen);

      for (uint16_t i = 0; i < pixelLen; i++) checksum ^= pixels[i];
      Serial.write(pixels, pixelLen);

      Serial.write(&checksum, 1);
    }

    void sendFullFrame() {
      sendFrame(FZ_FRAME_TYPE_FULL, NULL, 0, buffer, FZ_SCREEN_BYTES);
      lastFullFrame = millis();
    }

  public:
    FlipperZeroSerial(OLEDDISPLAY_GEOMETRY g = GEOMETRY_128_64) {
      setGeometry(g);
    }

    bool connect() {
      return true;
    }

    void display(void) {
      // The Flipper app expects exactly this geometry; anything else would be
      // misinterpreted on the other side.
      if ((displayWidth != FZ_SCREEN_WIDTH) || (displayHeight != FZ_SCREEN_HEIGHT)) return;

      bool fullFrameDue = (uint32_t)(millis() - lastFullFrame) >= FLIPPERZERO_FULL_FRAME_INTERVAL_MS;

      #ifdef OLEDDISPLAY_DOUBLE_BUFFER
        // Find the range of 8-pixel-high pages that changed and copy the front
        // buffer to the back buffer while we are at it.
        uint8_t firstPage = UINT8_MAX;
        uint8_t lastPage  = 0;

        for (uint8_t page = 0; page < FZ_SCREEN_PAGES; page++) {
          const uint16_t base = page * FZ_SCREEN_WIDTH;
          bool changed = false;

          for (uint8_t x = 0; x < FZ_SCREEN_WIDTH; x++) {
            if (buffer[base + x] != buffer_back[base + x]) {
              buffer_back[base + x] = buffer[base + x];
              changed = true;
            }
          }

          if (changed) {
            if (firstPage == UINT8_MAX) firstPage = page;
            lastPage = page;
          }
          yield();
        }

        if (fullFrameDue) {
          sendFullFrame();
        } else if (firstPage != UINT8_MAX) {
          uint8_t head[2] = { firstPage, lastPage };
          sendFrame(FZ_FRAME_TYPE_PAGES, head, sizeof(head),
                    buffer + (uint16_t)firstPage * FZ_SCREEN_WIDTH,
                    (uint16_t)(lastPage - firstPage + 1) * FZ_SCREEN_WIDTH);
        }
      #else
        (void)fullFrameDue;
        sendFullFrame();
      #endif
    }

    private:
      int getBufferOffset(void) {
        return 0;
      }
};

#endif
