# FlipperScreenLink

Mirror an Arduino module's 128x64 display to a Flipper Zero over one UART wire.

The Flipper's screen is 128x64, one bit per pixel, laid out exactly like an SSD1306's memory, so a
module built around such a display can hand its framebuffer over as it is. This library is the
module's half of that: framing, a boot handshake and dirty-page updates. The Flipper's half is the
app in `FlipperZeroModule/FlipperZero-ESP8266-Deauth-App`.

## Which front-end

**Your sketch drives an I2C display (Adafruit_SSD1306, U8g2, a hand-rolled driver):** use
`FlipperMirrorWire`, a drop-in replacement for `Wire`. It accepts the SSD1306 command and data
stream, decodes it into a framebuffer and forwards the frame. Your display code does not change.

```cpp
#include <FlipperMirrorWire.h>
FlipperMirrorWire FlipperWire;
Adafruit_SSD1306 display(128, 64, &FlipperWire, -1);

void setup() {
    Serial.begin(FLIPPERZERO_SERIAL_BAUD);
    FlipperWire.begin();
    FlipperWire.announce();
    display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
}
```

Horizontal, vertical and page addressing modes are all handled, as is `0xA7` invert. It is
write-only: a driver that reads the panel back is not supported, and none of the common ones do.

**Your sketch is built on esp8266-oled-ssd1306 / ThingPulse `OLEDDisplay`:** use
`FlipperMirrorDisplay` in place of `SSD1306Wire` or `SH1106Wire`. It reuses that library's own back
buffer for dirty tracking, so mirroring costs no extra RAM.

```cpp
#include <FlipperMirrorDisplay.h>
FlipperMirrorDisplay display;
```

**Something else:** use `FlipperScreenLink` directly - give it 1 KB of scratch and call
`mirror(framebuffer)` whenever you would have pushed to the panel.

## Wiring

Module TX to Flipper pin 14, module RX to pin 13, grounds together, and 5 V from pin 1 or 3.3 V
from pin 9. `Serial.begin(FLIPPERZERO_SERIAL_BAUD)` - 230400 - and nothing else may print to that
port.

## On the wire

`A5 5A | type | length (16 bit LE) | payload | xor`, with a full frame at least every two seconds
so a lost frame cannot leave a stale picture. `FlipperScreenProtocol.h` is the single definition of
it and is shared with the Flipper app. `tools/protocol_test/run.sh` compiles this library and the
app's parser for the host and checks that what a module sends is what the app draws.
