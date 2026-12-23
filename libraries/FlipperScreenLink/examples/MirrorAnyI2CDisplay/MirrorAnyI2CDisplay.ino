/* Mirror an existing I2C display sketch to a Flipper Zero.
 *
 * The display code below is whatever the sketch already had. The only changes
 * are the three marked lines: the include, the Wire replacement passed to the
 * driver, and announce() in setup().
 *
 * This example drives the panel by hand so that it compiles without pulling in
 * a display library; with Adafruit_SSD1306 it is
 *     Adafruit_SSD1306 display(128, 64, &FlipperWire, -1);
 * and with U8g2 a U8G2_SSD1306_128X64_NONAME_F_SW_I2C wired to FlipperWire.
 */
#include <FlipperMirrorWire.h>    // 1: the library

FlipperMirrorWire FlipperWire;    // 2: stands in for Wire

/* Stands in for the display driver the sketch would normally use. */
struct Panel {
    static void commands(const uint8_t* bytes, size_t length) {
        FlipperWire.beginTransmission(0x3C);
        FlipperWire.write((uint8_t)0x00); // control byte: commands follow
        FlipperWire.write(bytes, length);
        FlipperWire.endTransmission();
    }

    static void frame(const uint8_t* framebuffer) {
        const uint8_t window[] = { 0x21, 0, 127, 0x22, 0, 7 };
        commands(window, sizeof(window));

        FlipperWire.beginTransmission(0x3C);
        FlipperWire.write((uint8_t)0x40); // control byte: pixel data follows
        FlipperWire.write(framebuffer, 1024);
        FlipperWire.endTransmission();
    }
};

uint8_t framebuffer[1024];

void setup() {
    Serial.begin(FLIPPERZERO_SERIAL_BAUD);
    FlipperWire.begin();
    FlipperWire.announce();       // 3: tell the Flipper app we are here

    const uint8_t init[] = { 0x20, 0x00, 0xA6, 0x8D, 0x14, 0xAF };
    Panel::commands(init, sizeof(init));
}

void loop() {
    static uint8_t column = 0;

    memset(framebuffer, 0, sizeof(framebuffer));
    for (uint8_t page = 0; page < 8; page++) {
        framebuffer[(uint16_t)page * 128 + column] = 0xFF;
    }
    column = (uint8_t)((column + 1) % 128);

    Panel::frame(framebuffer);
    FlipperWire.update();
    delay(50);
}
