/* Host stub for the display library the module's sketch uses: the slice of
 * esp8266-oled-ssd1306 / ThingPulse OLEDDisplay that FlipperMirrorDisplay
 * builds on. */
#pragma once
#include "arduino_stubs.h"

enum OLEDDISPLAY_GEOMETRY { GEOMETRY_128_64 };
#define OLEDDISPLAY_DOUBLE_BUFFER

class OLEDDisplay {
  public:
    virtual ~OLEDDisplay() {}
    uint8_t* buffer = _front;
    uint8_t* buffer_back = _back;
    uint16_t displayWidth = 128, displayHeight = 64;
    void setGeometry(OLEDDISPLAY_GEOMETRY) {
        memset(_front, 0, sizeof(_front));
        memset(_back, 0, sizeof(_back));
    }

  private:
    uint8_t _front[1024];
    uint8_t _back[1024];
};
