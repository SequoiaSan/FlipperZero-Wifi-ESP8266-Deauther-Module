/* FlipperMirrorDisplay - OLEDDisplay front-end for FlipperScreenLink.
 *
 * For a sketch built on the esp8266-oled-ssd1306 / ThingPulse library (SSD1306,
 * SH1106 and friends): use this class in place of SSD1306Wire or SH1106Wire and
 * the rest of the display code is untouched.
 *
 *     #include <FlipperMirrorDisplay.h>
 *     FlipperMirrorDisplay display;
 *
 *     void setup() {
 *         Serial.begin(FLIPPERZERO_SERIAL_BAUD);
 *         display.init();
 *         display.announce();
 *     }
 *
 * Include OLEDDisplay.h (or your display library) before this header.
 */

#ifndef FLIPPER_MIRROR_DISPLAY_H
#define FLIPPER_MIRROR_DISPLAY_H

#include "FlipperScreenLink.h"

class FlipperMirrorDisplay : public OLEDDisplay {
  public:
    explicit FlipperMirrorDisplay(OLEDDISPLAY_GEOMETRY g = GEOMETRY_128_64, Stream& out = Serial)
        : _link(NULL, out) {
        setGeometry(g);
    }

    bool connect() { return true; }
    void announce() { _link.announce(); }

    void display(void) {
        // The Flipper app expects exactly this geometry.
        if ((displayWidth != FZ_SCREEN_WIDTH) || (displayHeight != FZ_SCREEN_HEIGHT)) return;

        // buffer_back is the display library's own dirty-tracking buffer, and it
        // is allocated in init(), after this object is constructed. Reusing it
        // means mirroring to the Flipper costs no extra RAM.
        if (!_shadowSet && buffer_back != NULL) {
            _link.setShadow(buffer_back);
            _shadowSet = true;
        }

        _link.mirror(buffer);
    }

  private:
    int getBufferOffset(void) { return 0; }

    FlipperScreenLink _link;
    bool _shadowSet = false;
};

#endif /* FLIPPER_MIRROR_DISPLAY_H */
