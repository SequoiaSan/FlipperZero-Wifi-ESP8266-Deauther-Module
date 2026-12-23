/* Checks the drop-in Wire replacement: an SSD1306 command and data stream goes
 * in, and the Flipper app's own parser must end up with the same framebuffer.
 * Both the library and the app's parser are the real shipping code. */
#include "arduino_stubs.h"

std::vector<uint8_t> g_wire;
uint32_t g_millis = 0;
SerialStub Serial;

#include "FlipperMirrorWire.h"

#include <cassert>
#include <cstdio>
#include <random>

extern "C" {
void th_reset(void);
void th_feed(const uint8_t* data, size_t len);
void th_feed_handshake(const char* text);
const uint8_t* th_screen(void);
int th_screen_valid(void);
uint32_t th_frames(void);
uint32_t th_errors(void);
}

static FlipperMirrorWire wire;
static uint8_t frame[FZ_SCREEN_BYTES];

static void pump() {
    th_feed(g_wire.data(), g_wire.size());
    g_wire.clear();
}

static void commands(const uint8_t* bytes, size_t length) {
    wire.beginTransmission(0x3C);
    wire.write((uint8_t)0x00);
    wire.write(bytes, length);
    wire.endTransmission();
}

// How Adafruit_SSD1306::display() writes: address the whole screen, then the
// pixels, in horizontal addressing mode.
static void write_horizontal(const uint8_t* framebuffer) {
    const uint8_t window[] = {0x20, 0x00, 0x21, 0, FZ_SCREEN_WIDTH - 1, 0x22, 0, FZ_SCREEN_PAGES - 1};
    commands(window, sizeof(window));
    wire.beginTransmission(0x3C);
    wire.write((uint8_t)0x40);
    wire.write(framebuffer, FZ_SCREEN_BYTES);
    wire.endTransmission();
}

// How a page-mode driver (SH1106, several U8g2 paths) writes: one page at a
// time, each in its own transmission.
static void write_page_mode(const uint8_t* framebuffer) {
    const uint8_t mode[] = {0x20, 0x02};
    commands(mode, sizeof(mode));
    for(uint8_t page = 0; page < FZ_SCREEN_PAGES; page++) {
        const uint8_t addr[] = {(uint8_t)(0xB0 | page), 0x00, 0x10};
        commands(addr, sizeof(addr));
        wire.beginTransmission(0x3C);
        wire.write((uint8_t)0x40);
        wire.write(framebuffer + (uint16_t)page * FZ_SCREEN_WIDTH, FZ_SCREEN_WIDTH);
        wire.endTransmission();
    }
}

int main() {
    std::mt19937 rng(99);
    int checks = 0;

    // 1. The handshake the library sends is the one the app expects.
    th_reset();
    g_wire.clear();
    wire.announce();
    std::string hello((const char*)g_wire.data(), g_wire.size());
    assert(hello == std::string(MODULE_CONTEXT_INITIALIZATION) + "\n");
    th_feed_handshake(hello.c_str());
    assert(th_screen_valid() == 0);
    g_wire.clear();
    checks++;

    // 2. Horizontal addressing, the Adafruit path.
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) frame[i] = rng() & 0xFF;
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    write_horizontal(frame);
    assert(!g_wire.empty());
    pump();
    assert(th_screen_valid());
    assert(memcmp(th_screen(), frame, FZ_SCREEN_BYTES) == 0);
    assert(th_errors() == 0);
    checks++;

    // 3. Page addressing, one transmission per page.
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) frame[i] = rng() & 0xFF;
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    write_page_mode(frame);
    pump();
    assert(memcmp(th_screen(), frame, FZ_SCREEN_BYTES) == 0);
    assert(th_errors() == 0);
    checks++;

    // 4. 200 random screens through the horizontal path stay in sync, and only
    //    what changed is sent.
    size_t full_screen_frame = FZ_FRAME_HEADER_SIZE + 2 + FZ_SCREEN_BYTES + 1;
    size_t smallest = full_screen_frame;
    for(int round = 0; round < 200; round++) {
        int edits = 1 + (rng() % 30);
        for(int e = 0; e < edits; e++) frame[rng() % FZ_SCREEN_BYTES] = rng() & 0xFF;
        g_millis += 50; // under the full-frame interval
        write_horizontal(frame);
        if(!g_wire.empty() && g_wire.size() < smallest) smallest = g_wire.size();
        pump();
        assert(memcmp(th_screen(), frame, FZ_SCREEN_BYTES) == 0);
    }
    assert(smallest < full_screen_frame); // dirty-page tracking really is used
    assert(th_errors() == 0);
    checks++;

    // 5. An inverted display (0xA7) arrives inverted.
    const uint8_t invert[] = {0xA7};
    commands(invert, sizeof(invert));
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) frame[i] = rng() & 0xFF;
    g_millis += 5000; // force a full frame
    write_horizontal(frame);
    pump();
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) assert(th_screen()[i] == (uint8_t)~frame[i]);
    checks++;

    // 6. Writes to another I2C address are ignored once one is named.
    wire.setDisplayAddress(0x3C);
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    uint32_t frames_before = th_frames();
    wire.beginTransmission(0x3D);
    wire.write((uint8_t)0x40);
    wire.write(frame, FZ_SCREEN_BYTES);
    wire.endTransmission();
    assert(g_wire.empty());
    assert(th_frames() == frames_before);
    checks++;

    // 7. The link rate-limits, and nothing is lost by it: a driver redrawing
    //    faster than 230400 baud can carry gets its pixels through on the next
    //    frame rather than dropped.
    wire.setDisplayAddress(0x3C);
    const uint8_t uninvert[] = {0xA6};
    commands(uninvert, sizeof(uninvert));
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) frame[i] = rng() & 0xFF;
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    write_horizontal(frame);
    pump();

    frame[500] ^= 0xFF;
    write_horizontal(frame); // same millisecond: too soon for the link
    assert(g_wire.empty());
    pump();
    assert(th_screen()[500] != frame[500]); // not there yet

    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    write_horizontal(frame);
    pump();
    assert(memcmp(th_screen(), frame, FZ_SCREEN_BYTES) == 0); // and now it is
    assert(th_errors() == 0);
    checks++;

    printf("wire interception: %d checks passed\n", checks);
    return 0;
}
