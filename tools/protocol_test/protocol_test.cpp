// Round-trip test: the module's real encoder (FlipperScreenLink, through its
// OLEDDisplay front-end) feeding the app's real frame parser (esp8266_deauth.c),
// both compiled for the host.
#include "esp_side.h"

std::vector<uint8_t> g_wire;
uint32_t g_millis = 0;
SerialStub Serial;

#include "FlipperMirrorDisplay.h"

#include <cassert>
#include <cstdio>
#include <random>
#include <string>

extern "C" {
void th_reset(void);
void th_feed(const uint8_t* data, size_t len);
void th_feed_handshake(const char* text);
const uint8_t* th_screen(void);
int th_screen_valid(void);
uint32_t th_frames(void);
uint32_t th_errors(void);
int th_state(void);
int th_handshake_done(void);
int th_state_active(void);
int th_state_outdated(void);
}

static void pump() {
    th_feed(g_wire.data(), g_wire.size());
    g_wire.clear();
}

int main() {
    FlipperMirrorDisplay disp;
    std::mt19937 rng(1234);
    int checks = 0;

    // 1. The first frame after boot is a full frame and reproduces the screen.
    th_reset();
    g_wire.clear();
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) disp.buffer[i] = rng() & 0xFF;
    g_millis = 100000; // past the full-frame interval
    disp.display();
    assert(g_wire.size() == FZ_FRAME_HEADER_SIZE + FZ_SCREEN_BYTES + 1);
    assert(g_wire[0] == FZ_FRAME_MAGIC_0 && g_wire[1] == FZ_FRAME_MAGIC_1);
    assert(g_wire[2] == FZ_FRAME_TYPE_FULL);
    pump();
    assert(th_screen_valid());
    assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    assert(th_frames() == 1 && th_errors() == 0);
    checks++;

    // 2. A one-byte change sends one page only, and still matches.
    disp.buffer[3 * FZ_SCREEN_WIDTH + 7] ^= 0xFF;
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    disp.display();
    assert(g_wire.size() == FZ_FRAME_HEADER_SIZE + 2 + FZ_SCREEN_WIDTH + 1);
    assert(g_wire[2] == FZ_FRAME_TYPE_PAGES);
    pump();
    assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    assert(th_frames() == 2 && th_errors() == 0);
    checks++;

    // 3. Nothing changed -> nothing on the wire.
    g_millis += FLIPPER_SCREEN_LINK_MIN_FRAME_INTERVAL_MS;
    disp.display();
    assert(g_wire.empty());
    checks++;

    // 4. 500 rounds of random edits stay in sync.
    for(int round = 0; round < 500; round++) {
        int edits = 1 + (rng() % 40);
        for(int e = 0; e < edits; e++) disp.buffer[rng() % FZ_SCREEN_BYTES] = rng() & 0xFF;
        g_millis += 50; // under the full-frame interval
        disp.display();
        pump();
        assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    }
    assert(th_errors() == 0);
    checks++;

    // 5. A byte corrupted in flight costs one frame; the next full frame heals it.
    uint32_t frames_before = th_frames();
    disp.buffer[0] ^= 0x55;
    g_millis += 50;
    disp.display();
    assert(!g_wire.empty());
    g_wire[FZ_FRAME_HEADER_SIZE + 2] ^= 0x01;
    pump();
    assert(th_frames() == frames_before);
    assert(th_errors() == 1);
    g_millis += FLIPPER_SCREEN_LINK_FULL_FRAME_INTERVAL_MS;
    disp.display();
    pump();
    assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    checks++;

    // 6. Garbage before a frame does not break the parser.
    th_reset();
    g_wire.clear();
    for(int i = 0; i < 64; i++) g_wire.push_back(rng() & 0xFF);
    g_wire.push_back(FZ_FRAME_MAGIC_0);
    g_wire.push_back(FZ_FRAME_MAGIC_0); // A5 A5 5A still starts a frame
    pump();
    g_millis += 100000;
    disp.display();
    pump();
    assert(th_screen_valid());
    assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    checks++;

    // 7. Handshake: the current one starts the app, the old one is reported.
    th_reset();
    th_feed_handshake(MODULE_CONTEXT_INITIALIZATION "\n");
    assert(th_handshake_done() && th_state() == th_state_active());
    th_reset();
    th_feed_handshake(WIFI_MODULE_INIT_LEGACY "\n");
    assert(th_handshake_done() && th_state() == th_state_outdated());
    th_reset();
    th_feed_handshake("WFDM_9.9\nnoise\n");
    assert(!th_handshake_done());
    checks++;

    // 8. The handshake still matches through the ESP's boot banner, which is
    //    printed at 74880 baud and read here as binary noise. Both shapes seen
    //    on real hardware: noise glued to the front, and noise long enough to
    //    overrun the line buffer.
    th_reset();
    th_feed_handshake(">>g" MODULE_CONTEXT_INITIALIZATION "\n");
    assert(th_handshake_done() && th_state() == th_state_active());

    th_reset();
    std::string long_noise(200, 'x');
    th_feed_handshake((long_noise + MODULE_CONTEXT_INITIALIZATION + "\n").c_str());
    assert(th_handshake_done() && th_state() == th_state_active());

    // Non-printable bytes end the line, so noise cannot split the token either.
    th_reset();
    {
        const char noisy[] = "\x80\xfe\x01" "WFDM_0.2\n";
        for(size_t i = 0; i < sizeof(noisy) - 1; i++) {
            const char one[2] = {noisy[i], 0};
            th_feed_handshake(one);
        }
    }
    assert(th_handshake_done() && th_state() == th_state_active());
    checks++;

    // 9. A module that is already running when the app starts: its one-shot
    //    handshake is long gone, so good frames alone must bring the link up.
    th_reset();
    g_wire.clear();
    for(int i = 0; i < FZ_SCREEN_BYTES; i++) disp.buffer[i] = rng() & 0xFF;
    g_millis += 100000;
    disp.display(); // frame 1
    pump();
    assert(!th_handshake_done()); // one frame is not yet proof
    disp.buffer[10] ^= 0xFF;
    g_millis += 50;
    disp.display(); // frame 2
    pump();
    assert(th_handshake_done() && th_state() == th_state_active());
    assert(memcmp(th_screen(), disp.buffer, FZ_SCREEN_BYTES) == 0);
    assert(th_errors() == 0);
    checks++;

    printf("protocol round-trip: %d checks passed\n", checks);
    return 0;
}
