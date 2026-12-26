/**
 * DSTIKE Deauther - Flipper Zero app for the ESP8266 deauther module.
 *
 * The module mirrors its 128x64 OLED screen to the Flipper over UART and the
 * Flipper drives four of the module's button inputs with GPIO lines, so the
 * Flipper acts as screen and keypad for the deauther firmware.
 *
 * Wiring (unchanged from the original board):
 *   Flipper pin 13 (TX)  -> ESP RX          Flipper pin 14 (RX) <- ESP TX
 *   Flipper pin 1 (5V)   -> ESP 5V/VIN      GND <-> GND
 *   PC3 -> GPIO14 (UP)   PB2 -> GPIO12 (DOWN)
 *   PB3 -> GPIO13 (OK)   PA4 -> GPIO15 (BACK, active high - see below)
 *   PC0 <- module ground, used as "module attached" detect
 *
 * UP/DOWN/OK idle high and are pulled low while pressed (the module reads them
 * with INPUT_PULLUP). BACK sits on the ESP's GPIO15, which must be low while the
 * ESP boots, so that line idles low and is driven high while pressed; the module
 * reads it as an active-high input.
 *
 * Data path:
 *   USART IRQ (ISR) -> FuriStreamBuffer -> the ViewDispatcher's event loop ->
 *   frame parser -> view model -> redraw.
 */
#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <expansion/expansion.h>
#include <power/power_service/power.h>

#include "FlipperZeroWiFiDeauthModuleDefines.h"

#define TAG "Esp8266Deauth"

#define DEAUTH_SERIAL_ID FuriHalSerialIdUsart // pins 13 (TX) / 14 (RX)
/* A full frame is FZ_FRAME_HEADER_SIZE + FZ_SCREEN_BYTES + 1 = 1030 bytes on the
 * wire, and the module sends them back to back, so the buffer needs room for
 * several: with only one frame's worth, any hesitation on the app thread makes
 * the interrupt drop bytes and no frame ever completes. */
#define DEAUTH_RX_BUF_SIZE 4096
#define DEAUTH_POLL_PERIOD_MS 100
#define DEAUTH_HANDSHAKE_LEN 32

/* The handshake is sent once, when the module boots. If the app starts while the
 * module is already running - it is powered over its own USB, or the 5 V rail was
 * already on - that line is long gone. This many good frames in a row are proof
 * enough on their own: a frame carries the magic, a length and a checksum, and
 * the old unframed firmware cannot produce one. */
#define DEAUTH_FRAMES_IMPLY_LINK 2

/* 1: power the module from pin 1 (5 V OTG) while the app runs.
 * 0: the module is powered externally. */
#define DEAUTH_ENABLE_MODULE_POWER 1
/* 1: wait for PC0 (pin 16) to be pulled low before powering the module up, and
 * go back to waiting when it goes high again. Only turn this on if the module
 * really does tie that pin to ground - on a board that leaves it floating the
 * reading is a coin flip and the app can sit on "Attach the module" for ever.
 * With it off, the module is powered as soon as the app starts and the link is
 * judged by whether frames keep arriving. */
#define DEAUTH_ENABLE_MODULE_DETECTION 0

/* No frame for this long means the module is gone or silent. It sends a full
 * frame every 2 s even when its screen does not change. */
#define DEAUTH_LINK_TIMEOUT_MS 5000

/* The app listens at the protocol's baud rate, but a module whose clock is set
 * up differently can end up transmitting at a fraction of what its sketch asked
 * for, which looks like a steady stream that never parses. Rather than fail
 * silently, try the alternatives in turn until something frames. */
#define DEAUTH_BAUD_HUNT_MS 5000

/* How long to let the module's 5 V rail rise before the Flipper drives anything
 * into it. The charger's boost soft-starts into the module's bulk capacitance,
 * and the module's own regulator follows it. */
#define DEAUTH_RAIL_SETTLE_MS 150

/* How many times to ask for the rail before leaving it off and saying so. */
#define DEAUTH_RAIL_MAX_TRIES 5

/* Reading the rail has to go to the charger's registers directly. The firmware's
 * own furi_hal_power_get_usb_voltage() returns 0 unless REG11's VBUS_GD bit is
 * set, and that bit means "a good source is attached to VBUS" - it is never set
 * while the charger is the one driving VBUS, which is exactly the case the
 * module runs in. So the convenience call reads 0 whenever the Flipper is
 * powering the module, whatever the rail is doing. The ADC conversion in the
 * same register is valid either way. */
#define DEAUTH_BQ25896_ADDR 0xD6
#define DEAUTH_BQ25896_REG_FAULT 0x0C
#define DEAUTH_BQ25896_REG_VBUS 0x11
#define DEAUTH_BQ25896_BOOST_FAULT (1 << 6)
#define DEAUTH_I2C_TIMEOUT_MS 50

/* Bench switches for finding out which line stops a module from starting. The
 * app normally drives the module's four button inputs and the Flipper's UART TX
 * into the module's RX; set either to 0 to leave those pins high-impedance and
 * see whether the module then boots. */
#define DEAUTH_ENABLE_BUTTONS 1
#define DEAUTH_DRIVE_SERIAL_TX 1

/* The bench readouts: received byte count, listening rate, the newest line the
 * module sent, and the 5 V rail read from the charger. They belong to a session
 * spent finding out why a module would not start, and they are noise once it
 * does, so the normal build leaves them out. Set to 1 to get them back, which
 * also puts the listening rate under left and right. */
#define DEAUTH_DEBUG_SCREEN 0

/* Two rates, and the second is not a guess at the module's data rate: when an
 * ESP8266 panics, its postmortem handler prints the exception and a stack dump
 * at the core's debug rate, whatever the sketch set. So listening there tells a
 * crashed module from a silent one. */
#define DEAUTH_BAUD_CRASH_DUMP 115200

/* The ESP8266's boot ROM prints its reset banner at 74880 baud, because it runs
 * from the 26 MHz crystal before the sketch retunes the clock. That banner names
 * the reset cause, so it tells a chip that boots and dies from one that never
 * starts - which is the difference the 5 V question turns on. */
#define DEAUTH_BAUD_BOOT_ROM 74880

static const uint32_t deauth_baud_rates[] = {
    FLIPPERZERO_SERIAL_BAUD,
    DEAUTH_BAUD_CRASH_DUMP,
    DEAUTH_BAUD_BOOT_ROM,
};

typedef enum {
    DeauthViewMain,
} DeauthViewId;

typedef enum {
    DeauthStateWaitingForModule, // detect pin high, nothing attached
    DeauthStateInitializing, // powered, waiting for the handshake
    DeauthStateModuleActive, // mirroring the module's screen
    DeauthStateModuleSilent, // handshake seen, but the frames stopped
    DeauthStateModuleOutdated, // module speaks the old, unframed protocol
    DeauthStateModuleCrashed, // the module is panicking and dumping its stack
    DeauthStateSerialBusy, // another app holds the UART
} DeauthState;

typedef struct {
    DeauthState state;
    uint8_t screen[FZ_SCREEN_BYTES];
    bool screen_valid;
    uint32_t frames;
    uint32_t frame_errors;
    char rx_text[64]; // the first bytes, as text, for the status screen
    char last_line[48]; // the newest complete line of text
    char rx_hex[27]; // the same bytes in hex: readable whatever they are
    uint32_t rx_bytes; // what has arrived on the UART, at any rate
    uint32_t baud; // the rate it is being read at right now
    bool baud_manual;
    uint16_t rail_mv; // Flipper 5 V pin, as the charger's ADC measures it
    bool rail_fault; // the boost reported a fault and shut itself down
    bool rail_otg; // the boost is meant to be driving the pin
    bool rail_requested;
    uint8_t rail_tries;
} DeauthModel;

typedef enum {
    DeauthFrameWaitMagic0,
    DeauthFrameWaitMagic1,
    DeauthFrameType,
    DeauthFrameLenLo,
    DeauthFrameLenHi,
    DeauthFramePayload,
    DeauthFrameChecksum,
} DeauthFrameStage;

typedef struct {
    const GpioPin* up;
    const GpioPin* down;
    const GpioPin* ok;
    const GpioPin* back;
} DeauthGpioButtons;

typedef struct {
    Gui* gui;
    Expansion* expansion;
    ViewDispatcher* view_dispatcher;
    View* view;
    FuriEventLoopTimer* poll_timer;
#if DEAUTH_ENABLE_MODULE_POWER
    Power* power;
    bool otg_enabled_by_app;
#endif

    FuriHalSerialHandle* serial; // NULL if the port could not be acquired
    FuriStreamBuffer* rx_stream; // ISR -> app thread

    DeauthGpioButtons buttons;

    // Written in ISR context, read on the app thread (32-bit aligned: atomic here).
    volatile uint32_t isr_dropped;

    // App thread only.
    uint16_t rail_mv;
    bool rail_fault; // sticky: the fault register is read-clear, and the power
                     // service reads it every second, so a fault is easy to miss
    bool rail_otg;
    bool rail_requested; // the power service still believes the rail was asked for
    uint8_t rail_tries;
    bool baud_manual; // the rate is being stepped by hand, so stop hunting
    DeauthState state;
    bool module_attached;
    bool handshake_done;

    char handshake[DEAUTH_HANDSHAKE_LEN];
    size_t handshake_len;
    uint32_t handshake_log_tick;

    DeauthFrameStage stage;
    uint8_t frame_type;
    uint16_t frame_len;
    uint16_t frame_pos;
    uint8_t frame_checksum;
    uint8_t frame_payload[FZ_FRAME_MAX_PAYLOAD];
    uint32_t frames;
    uint32_t frame_errors;
    uint32_t last_frame_tick;
    uint32_t rx_bytes;
    uint32_t stat_tick;
    uint8_t rx_sample[16]; // a peek at the stream, for the heartbeat
    size_t rx_sample_len;
    uint32_t rx_odd; // bytes with bit 0 set: zero over megabytes means a stuck LSB
    /* The frame magic as it would arrive under each way a byte can be mangled:
     * bit 0 forced low, shifted left one or two, shifted right one. Counting all
     * of them at once beats testing one theory per round trip. */
    uint32_t rx_magic_variant[4];
    uint8_t rx_mid[256]; // a raw window from the middle of the stream
    size_t rx_mid_len;
    bool rx_mid_logged;
    char line[48]; // the line being assembled
    size_t line_len;
    char last_line[48]; // the newest complete one, for the screen
    uint8_t rx_first[64]; // the first bytes after the port opens: the boot banner
    size_t rx_first_len;
    bool rx_first_logged;
    uint8_t rx_prev;
    char crash_line[96]; // a line of the module's postmortem output
    size_t crash_line_len;
    uint32_t crash_dump_lines;
    uint32_t crash_log_tick;
    uint8_t baud_index;
    uint32_t baud_switch_tick;
    uint32_t rx_hist[256]; // value histogram: real screen content spreads, a waveform does not
    bool redraw_pending;
} DeauthApp;

// ---------------------------------------------------------------------------
// ISR context: no malloc, no logging, no mutexes, no GUI, timeout 0 only.
// ---------------------------------------------------------------------------
static void
    deauth_serial_rx_callback(FuriHalSerialHandle* handle, FuriHalSerialRxEvent event, void* ctx) {
    DeauthApp* app = ctx;

    if(event & FuriHalSerialRxEventData) {
        while(furi_hal_serial_async_rx_available(handle)) {
            uint8_t byte = furi_hal_serial_async_rx(handle);
            if(furi_stream_buffer_send(app->rx_stream, &byte, 1, 0) != 1) {
                app->isr_dropped++;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// App thread (the ViewDispatcher's event loop) from here on.
// ---------------------------------------------------------------------------
static void deauth_set_state(DeauthApp* app, DeauthState state) {
    if(app->state == state) return;
    app->state = state;
    with_view_model(app->view, DeauthModel * model, { model->state = state; }, true);
}

static void deauth_apply_frame(DeauthApp* app) {
    uint8_t page_first;
    uint8_t page_last;
    const uint8_t* pixels;

    if(app->frame_type == FZ_FRAME_TYPE_FULL) {
        if(app->frame_len != FZ_SCREEN_BYTES) {
            FURI_LOG_D(TAG, "full frame with length %u", app->frame_len);
            app->frame_errors++;
            return;
        }
        page_first = 0;
        page_last = FZ_SCREEN_PAGES - 1;
        pixels = app->frame_payload;
    } else { // FZ_FRAME_TYPE_PAGES
        if(app->frame_len < 3) {
            FURI_LOG_D(TAG, "page frame too short: %u", app->frame_len);
            app->frame_errors++;
            return;
        }
        page_first = app->frame_payload[0];
        page_last = app->frame_payload[1];
        pixels = app->frame_payload + 2;
        if(page_first > page_last || page_last >= FZ_SCREEN_PAGES ||
           app->frame_len != 2u + (page_last - page_first + 1u) * FZ_SCREEN_WIDTH) {
            FURI_LOG_D(
                TAG, "page frame %u..%u, length %u", page_first, page_last, app->frame_len);
            app->frame_errors++;
            return;
        }
    }

    size_t offset = (size_t)page_first * FZ_SCREEN_WIDTH;
    size_t length = (size_t)(page_last - page_first + 1) * FZ_SCREEN_WIDTH;
    app->frames++;

    if(!app->handshake_done && app->frames >= DEAUTH_FRAMES_IMPLY_LINK) {
        FURI_LOG_I(TAG, "no handshake, but %lu good frames: module is up", app->frames);
        app->handshake_done = true;
        app->handshake_len = 0;
        deauth_set_state(app, DeauthStateModuleActive);
    }

    app->last_frame_tick = furi_get_tick();
    if(app->state == DeauthStateModuleSilent) deauth_set_state(app, DeauthStateModuleActive);

    with_view_model(
        app->view,
        DeauthModel * model,
        {
            memcpy(model->screen + offset, pixels, length);
            model->screen_valid = true;
            model->frames = app->frames;
            model->frame_errors = app->frame_errors + app->isr_dropped;
        },
        false); // the poll timer asks for the redraw, see below

    /* The module can send ten or more frames a second. Redrawing on every one
     * of them would keep the GUI thread copying the screen instead of letting
     * this thread drain the serial buffer, so redraws are coalesced. */
    app->redraw_pending = true;
}

/* Frame parser. Anything that is not a well-formed frame is dropped and the
 * parser resynchronises on the next magic sequence, so noise and the ESP's boot
 * ROM chatter cost at most one frame. */
static void deauth_parse_byte(DeauthApp* app, uint8_t byte) {
    switch(app->stage) {
    case DeauthFrameWaitMagic0:
        if(byte == FZ_FRAME_MAGIC_0) app->stage = DeauthFrameWaitMagic1;
        break;

    case DeauthFrameWaitMagic1:
        if(byte == FZ_FRAME_MAGIC_1) {
            app->stage = DeauthFrameType;
        } else if(byte == FZ_FRAME_MAGIC_0) {
            // stay here: 0xA5 0xA5 0x5A is still a valid start
        } else {
            app->stage = DeauthFrameWaitMagic0;
        }
        break;

    case DeauthFrameType:
        if(byte == FZ_FRAME_TYPE_FULL || byte == FZ_FRAME_TYPE_PAGES) {
            app->frame_type = byte;
            app->frame_checksum = byte;
            app->stage = DeauthFrameLenLo;
        } else {
            FURI_LOG_D(TAG, "unknown frame type 0x%02X", byte);
            app->frame_errors++;
            app->stage = DeauthFrameWaitMagic0;
        }
        break;

    case DeauthFrameLenLo:
        app->frame_len = byte;
        app->frame_checksum ^= byte;
        app->stage = DeauthFrameLenHi;
        break;

    case DeauthFrameLenHi:
        app->frame_len |= (uint16_t)byte << 8;
        app->frame_checksum ^= byte;
        if(app->frame_len == 0 || app->frame_len > FZ_FRAME_MAX_PAYLOAD) {
            FURI_LOG_D(TAG, "frame length %u out of range", app->frame_len);
            app->frame_errors++;
            app->stage = DeauthFrameWaitMagic0;
        } else {
            app->frame_pos = 0;
            app->stage = DeauthFramePayload;
        }
        break;

    case DeauthFramePayload:
        app->frame_payload[app->frame_pos++] = byte;
        app->frame_checksum ^= byte;
        if(app->frame_pos == app->frame_len) app->stage = DeauthFrameChecksum;
        break;

    case DeauthFrameChecksum:
        if(byte == app->frame_checksum) {
            deauth_apply_frame(app);
        } else {
            app->frame_errors++;
            FURI_LOG_D(TAG, "frame checksum mismatch");
        }
        app->stage = DeauthFrameWaitMagic0;
        break;

    default:
        app->stage = DeauthFrameWaitMagic0;
        break;
    }
}

/* Until the handshake arrives, printable bytes are collected into a line buffer.
 *
 * An ESP8266 prints its boot banner at 74880 baud, which read at 230400 is
 * binary noise, so the line this sees is usually the handshake with junk glued
 * to the front. Hence: any byte that cannot be part of the (pure ASCII)
 * handshake ends the line, an over-long line keeps its tail rather than being
 * dropped, and the token is matched against the end of the line.
 *
 * A module with the old firmware announces itself as WFDM_0.1 and then sends
 * unframed screen data, which this app cannot use - say so instead of waiting
 * for ever. */
static bool deauth_line_ends_with(const char* line, size_t len, const char* token) {
    size_t token_len = strlen(token);
    return len >= token_len && strcmp(line + len - token_len, token) == 0;
}

static void deauth_handshake_line_end(DeauthApp* app) {
    if(app->handshake_len == 0) return;
    app->handshake[app->handshake_len] = '\0';

    if(deauth_line_ends_with(app->handshake, app->handshake_len, MODULE_CONTEXT_INITIALIZATION)) {
        FURI_LOG_I(TAG, "module ready: %s", app->handshake);
        app->handshake_done = true;
        deauth_set_state(app, DeauthStateModuleActive);
    } else if(deauth_line_ends_with(app->handshake, app->handshake_len, WIFI_MODULE_INIT_LEGACY)) {
        FURI_LOG_W(TAG, "module runs the old protocol: %s", app->handshake);
        app->handshake_done = true;
        deauth_set_state(app, DeauthStateModuleOutdated);
    } else {
        /* A module that is already streaming feeds a continuous binary stream
         * through here, and every non-printable byte ends a "line". Logging each
         * one is a blocking write to a 115200 CLI, which costs several times
         * realtime and starves the serial buffer, so the log destroys what it is
         * measuring. Keep only lines long enough to be a real announcement, at
         * most two a second. */
        uint32_t now = furi_get_tick();
        if(app->handshake_len >= 4 &&
           (app->handshake_log_tick == 0 ||
            now - app->handshake_log_tick >= furi_ms_to_ticks(500))) {
            app->handshake_log_tick = now;
            FURI_LOG_D(TAG, "unexpected line: %s", app->handshake);
        }
    }

    app->handshake_len = 0;
}

static void deauth_parse_handshake_byte(DeauthApp* app, uint8_t byte) {
    if(byte < 0x20 || byte >= 0x7F) { // '\n', '\r' and boot-ROM noise alike
        deauth_handshake_line_end(app);
        return;
    }

    if(app->handshake_len >= DEAUTH_HANDSHAKE_LEN - 1) {
        // Keep the tail: what we are looking for is at the end of the line.
        memmove(app->handshake, app->handshake + 1, DEAUTH_HANDSHAKE_LEN - 2);
        app->handshake_len = DEAUTH_HANDSHAKE_LEN - 2;
    }
    app->handshake[app->handshake_len++] = (char)byte;
}

/* A postmortem stack dump is a run of "3fffeb40:  xxxxxxxx xxxxxxxx ..." lines.
 * Seeing several of them is proof the module is panicking rather than quiet. */
static bool deauth_line_is_dump_address(const char* line, size_t len) {
    if(len < 10 || line[8] != ':') return false;
    for(size_t i = 0; i < 8; i++) {
        if(!isxdigit((unsigned char)line[i])) return false;
    }
    return true;
}

static void deauth_crash_line_end(DeauthApp* app) {
    size_t len = app->crash_line_len;
    app->crash_line_len = 0;
    if(len < 6) return;
    app->crash_line[len] = '\0';

    if(deauth_line_is_dump_address(app->crash_line, len)) {
        app->crash_dump_lines++;
        if(app->crash_dump_lines >= 3 && app->state != DeauthStateModuleCrashed) {
            FURI_LOG_W(TAG, "module is dumping its stack: it has crashed");
            deauth_set_state(app, DeauthStateModuleCrashed);
        }
        return;
    }

    /* Everything else at this rate is the part worth reading, and the lines that
     * actually name the fault arrive in the same breath as the decoder banner.
     * Rate-limiting them equally loses the one line that matters, so these are
     * always logged and the rest only when the budget allows. */
    static const char* const interesting[] = {
        "xception", "epc1", "excvaddr", "rst cause", "wdt", "Fatal", "Panic", "abort"};
    for(size_t i = 0; i < COUNT_OF(interesting); i++) {
        if(strstr(app->crash_line, interesting[i])) {
            FURI_LOG_W(TAG, "module says: %s", app->crash_line);
            return;
        }
    }

    uint32_t now = furi_get_tick();
    if(app->crash_log_tick == 0 || now - app->crash_log_tick >= furi_ms_to_ticks(100)) {
        app->crash_log_tick = now;
        FURI_LOG_I(TAG, "module says: %s", app->crash_line);
    }
}

static void deauth_parse_crash_byte(DeauthApp* app, uint8_t byte) {
    if(byte < 0x20 || byte >= 0x7F) {
        deauth_crash_line_end(app);
        return;
    }
    if(app->crash_line_len >= sizeof(app->crash_line) - 1) {
        deauth_crash_line_end(app);
    }
    app->crash_line[app->crash_line_len++] = (char)byte;
}

// Level-triggered: called while the stream buffer holds data, so drain it.
static void deauth_rx_stream_callback(FuriEventLoopObject* object, void* context) {
    DeauthApp* app = context;
    FuriStreamBuffer* stream = object;
    uint8_t chunk[64];
    size_t received;

    while((received = furi_stream_buffer_receive(stream, chunk, sizeof(chunk), 0)) > 0) {
        app->rx_bytes += received;
        if(app->rx_sample_len == 0) {
            app->rx_sample_len = MIN(received, sizeof(app->rx_sample));
            memcpy(app->rx_sample, chunk, app->rx_sample_len);
        }
        if(app->rx_bytes > 8000 && app->rx_mid_len < sizeof(app->rx_mid)) {
            size_t room = sizeof(app->rx_mid) - app->rx_mid_len;
            size_t take = MIN(received, room);
            memcpy(app->rx_mid + app->rx_mid_len, chunk, take);
            app->rx_mid_len += take;
        }
        if(app->rx_first_len < sizeof(app->rx_first)) {
            size_t room = sizeof(app->rx_first) - app->rx_first_len;
            size_t take = MIN(received, room);
            memcpy(app->rx_first + app->rx_first_len, chunk, take);
            app->rx_first_len += take;
        }
        for(size_t i = 0; i < received; i++) {
            /* The newest complete line of text. The first bytes after a reset
             * are always the boot ROM's banner, which is the one thing we no
             * longer need to see; whatever the sketch says afterwards - its
             * handshake, or a crash postmortem - arrives further down the
             * stream, and this is the window that holds it. */
            uint8_t b = chunk[i];
            if(b == '\n' || b == '\r') {
                if(app->line_len >= 4) {
                    memcpy(app->last_line, app->line, app->line_len);
                    app->last_line[app->line_len] = '\0';
                }
                app->line_len = 0;
            } else if(app->line_len < sizeof(app->line) - 1) {
                app->line[app->line_len++] = (b >= 0x20 && b < 0x7F) ? (char)b : '.';
            }
            app->rx_hist[chunk[i]]++;
            if(chunk[i] & 1) app->rx_odd++;
            if(app->rx_prev == 0xA4 && chunk[i] == 0x5A) app->rx_magic_variant[0]++;
            if(app->rx_prev == 0x4A && chunk[i] == 0xB4) app->rx_magic_variant[1]++;
            if(app->rx_prev == 0x94 && chunk[i] == 0x68) app->rx_magic_variant[2]++;
            if(app->rx_prev == 0x52 && chunk[i] == 0x2D) app->rx_magic_variant[3]++;
            app->rx_prev = chunk[i];
        }
        for(size_t i = 0; i < received; i++) {
            if(deauth_baud_rates[app->baud_index] == DEAUTH_BAUD_CRASH_DUMP) {
                deauth_parse_crash_byte(app, chunk[i]);
            } else {
                if(!app->handshake_done) deauth_parse_handshake_byte(app, chunk[i]);
                deauth_parse_byte(app, chunk[i]);
            }
        }
    }
}

static void deauth_buttons_idle(const DeauthGpioButtons* buttons) {
    furi_hal_gpio_write(buttons->up, true);
    furi_hal_gpio_write(buttons->down, true);
    furi_hal_gpio_write(buttons->ok, true);
    furi_hal_gpio_write(buttons->back, false); // ESP GPIO15: boot fails if held high
}

static void deauth_buttons_init(const DeauthGpioButtons* buttons) {
    furi_hal_gpio_init_simple(buttons->up, GpioModeOutputPushPull);
    furi_hal_gpio_init_simple(buttons->down, GpioModeOutputPushPull);
    furi_hal_gpio_init_simple(buttons->ok, GpioModeOutputPushPull);
    furi_hal_gpio_init_simple(buttons->back, GpioModeOutputPushPull);
    deauth_buttons_idle(buttons);
}

static void deauth_buttons_deinit(const DeauthGpioButtons* buttons) {
#if !DEAUTH_ENABLE_BUTTONS
    UNUSED(buttons);
    return;
#else
    deauth_buttons_idle(buttons);
    furi_hal_gpio_init_simple(buttons->up, GpioModeAnalog);
    furi_hal_gpio_init_simple(buttons->down, GpioModeAnalog);
    furi_hal_gpio_init_simple(buttons->ok, GpioModeAnalog);
    furi_hal_gpio_init_simple(buttons->back, GpioModeAnalog);
#endif
}

/* The 5 V pin, measured at the charger. REG11's low seven bits are the VBUS ADC
 * in 100 mV steps above 2600 mV, and read zero when there is nothing there. */
static void deauth_read_rail(DeauthApp* app) {
    uint8_t vbus = 0;
    uint8_t fault = 0;
    furi_hal_i2c_acquire(&furi_hal_i2c_handle_power);
    bool ok = furi_hal_i2c_read_reg_8(
        &furi_hal_i2c_handle_power,
        DEAUTH_BQ25896_ADDR,
        DEAUTH_BQ25896_REG_VBUS,
        &vbus,
        DEAUTH_I2C_TIMEOUT_MS);
    ok &= furi_hal_i2c_read_reg_8(
        &furi_hal_i2c_handle_power,
        DEAUTH_BQ25896_ADDR,
        DEAUTH_BQ25896_REG_FAULT,
        &fault,
        DEAUTH_I2C_TIMEOUT_MS);
    furi_hal_i2c_release(&furi_hal_i2c_handle_power);

    uint8_t counts = vbus & 0x7F;
    app->rail_mv = (ok && counts) ? (uint16_t)(counts * 100 + 2600) : 0;
    if(ok && (fault & DEAUTH_BQ25896_BOOST_FAULT)) app->rail_fault = true;
    app->rail_otg = furi_hal_power_is_otg_enabled();
#if DEAUTH_ENABLE_MODULE_POWER
    app->rail_requested = power_is_otg_enabled(app->power);
#endif
}

static void deauth_module_power(DeauthApp* app, bool on) {
#if DEAUTH_ENABLE_MODULE_POWER
    if(on) {
        /* Ask the hardware, not the power service's request flag: the service
         * clears that flag itself when its own tick finds a boost fault, and it
         * never asks again. Checking the flag would then read "already on" while
         * the pin is dead. */
        if(!furi_hal_power_is_otg_enabled()) {
            app->rail_tries++;
            power_enable_otg(app->power, true);
            app->otg_enabled_by_app = true;
        }
    } else if(app->otg_enabled_by_app) {
        power_enable_otg(app->power, false);
        app->otg_enabled_by_app = false;
    }
#else
    UNUSED(app);
    UNUSED(on);
#endif
}


/* Nothing has framed at the current rate: try the next one.
 *
 * Changing the rate under a running receiver leaves it mid-character and leaves
 * bytes from the old rate queued, so stop the receiver, re-initialise the port,
 * throw away what is buffered and start the parser and the statistics clean. */
static void deauth_baud_next(DeauthApp* app) {
    if(!app->serial) return;

    app->baud_index = (app->baud_index + 1) % COUNT_OF(deauth_baud_rates);
    uint32_t baud = deauth_baud_rates[app->baud_index];

    furi_hal_serial_async_rx_stop(app->serial);
    furi_hal_serial_deinit(app->serial);
    furi_hal_serial_init(app->serial, baud);
    furi_hal_serial_async_rx_start(app->serial, deauth_serial_rx_callback, app, true);
    furi_stream_buffer_reset(app->rx_stream);

    app->stage = DeauthFrameWaitMagic0;
    app->handshake_len = 0;
    app->rx_prev = 0;
    app->crash_line_len = 0;
    app->crash_dump_lines = 0;

    /* Per-rate, so each line can be read on its own instead of by differencing. */
    app->rx_bytes = 0;
    app->rx_odd = 0;
    app->rx_sample_len = 0;
    app->rx_first_len = 0;
    app->rx_first_logged = false;
    app->line_len = 0;
    app->last_line[0] = '\0';
    app->rx_mid_len = 0;
    app->rx_mid_logged = false;
    app->isr_dropped = 0;
    memset(app->rx_hist, 0, sizeof(app->rx_hist));
    memset(app->rx_magic_variant, 0, sizeof(app->rx_magic_variant));

    app->baud_switch_tick = furi_get_tick();
    FURI_LOG_I(TAG, "nothing framed, listening at %lu baud", baud);
}

/* Runs on the event loop: module detection and the error counters. */
static void deauth_poll_timer_callback(void* context) {
    DeauthApp* app = context;

    if(app->state == DeauthStateSerialBusy) return;

#if DEAUTH_ENABLE_MODULE_DETECTION
    bool attached = furi_hal_gpio_read(&gpio_ext_pc0) == false;

    if(attached && !app->module_attached) {
        FURI_LOG_I(TAG, "module attached");
        app->module_attached = true;
        deauth_module_power(app, true);
        deauth_set_state(app, DeauthStateInitializing);
    } else if(!attached && app->module_attached) {
        FURI_LOG_I(TAG, "module detached");
        app->module_attached = false;
        app->handshake_done = false;
        app->handshake_len = 0;
        app->stage = DeauthFrameWaitMagic0;
        deauth_module_power(app, false);
        deauth_set_state(app, DeauthStateWaitingForModule);
        with_view_model(app->view, DeauthModel * model, { model->screen_valid = false; }, false);
    }
#endif

    if(app->state == DeauthStateModuleActive && app->frames > 0 &&
       (furi_get_tick() - app->last_frame_tick) > furi_ms_to_ticks(DEAUTH_LINK_TIMEOUT_MS)) {
        FURI_LOG_W(TAG, "no frame for %d ms", DEAUTH_LINK_TIMEOUT_MS);
        deauth_set_state(app, DeauthStateModuleSilent);
    }

    /* A module that transmits at another rate gives a stream that never frames.
     * Keep moving through the candidates until one of them does. */
    if(!app->handshake_done && app->frames == 0 && !app->baud_manual &&
       app->state != DeauthStateModuleCrashed &&
       (furi_get_tick() - app->baud_switch_tick) > furi_ms_to_ticks(DEAUTH_BAUD_HUNT_MS)) {
        deauth_baud_next(app);
    }

    /* One line every two seconds at info level, so the link can be measured
     * without the log itself starving the serial buffer. */
    uint32_t now = furi_get_tick();
    if(now - app->stat_tick >= furi_ms_to_ticks(2000)) {
        app->stat_tick = now;

        /* What the 5 V pin is actually doing. Reading the Flipper's log needs the
         * USB cable that stops the module, so the only instrument left is the
         * screen: put the rail on it. The charger measures its own VBUS node,
         * which is the node pin 1 sits on, and latches a fault if the boost shut
         * down. A healthy rail reads about 5.0 V with no fault. */
        deauth_read_rail(app);

        /* A boost that shuts down into the module takes the power service's
         * request flag with it, and nothing asks again. While the module has
         * said nothing, ask again - a bounded number of times, because if the
         * rail really cannot start into this load, repeating it forever only
         * hides that. The count is on the screen: "boost off" after several
         * tries, with a fault seen, is the rail failing into the module, not
         * software forgetting to switch it on. */
        if(app->module_attached && !app->handshake_done && !app->rail_otg &&
           app->rail_tries < DEAUTH_RAIL_MAX_TRIES) {
            deauth_module_power(app, true);
            deauth_read_rail(app);
        }
        /* While nothing has parsed, show what the bytes actually look like: it
         * separates the real stream read wrong (frame magic present but never
         * at a byte boundary) from noise (no structure at all). */
        if(app->frames == 0 && app->rx_sample_len > 0) {
            char hex[sizeof(app->rx_sample) * 3 + 1];
            for(size_t i = 0; i < app->rx_sample_len; i++) {
                snprintf(hex + i * 3, 4, "%02X ", app->rx_sample[i]);
            }
            FURI_LOG_I(TAG, "rx sample: %s", hex);
            app->rx_sample_len = 0; // take a fresh one for the next heartbeat
        }

        /* The first bytes after the port opened. If the module cold-booted with
         * the app already listening, its announcement is in here - and if a bit
         * is being lost on the way in, this is where it shows as text. */
        if(!app->rx_first_logged && app->rx_first_len >= sizeof(app->rx_first)) {
            app->rx_first_logged = true;
            char hex[sizeof(app->rx_first) * 3 + 1];
            char ascii[sizeof(app->rx_first) + 1];
            for(size_t i = 0; i < app->rx_first_len; i++) {
                snprintf(hex + i * 3, 4, "%02X ", app->rx_first[i]);
                uint8_t b = app->rx_first[i];
                ascii[i] = (b >= 0x20 && b < 0x7F) ? (char)b : '.';
            }
            ascii[app->rx_first_len] = '\0';
            FURI_LOG_I(TAG, "first bytes: %s", hex);
            FURI_LOG_I(TAG, "first bytes as text: %s", ascii);
        }

        /* How many distinct values the stream uses, and the commonest few. A UI
         * with text on it spreads over scores of values; a periodic waveform
         * that a UART has locked onto collapses onto a handful. */
        if(app->frames == 0 && app->rx_bytes > 0) {
            size_t distinct = 0;
            for(size_t i = 0; i < 256; i++) {
                if(app->rx_hist[i]) distinct++;
            }

            char top[80];
            size_t at = 0;
            size_t picked[6];
            uint32_t picked_count[6];
            int taken = 0;

            for(int n = 0; n < 6; n++) {
                size_t best = 0;
                uint32_t best_count = 0;
                for(size_t i = 0; i < 256; i++) {
                    if(app->rx_hist[i] > best_count) {
                        best_count = app->rx_hist[i];
                        best = i;
                    }
                }
                if(best_count == 0) break;
                picked[taken] = best;
                picked_count[taken] = best_count;
                taken++;
                app->rx_hist[best] = 0; // hide it so the next pass finds the next one
                at += snprintf(
                    top + at,
                    sizeof(top) - at,
                    "%02X:%lu%% ",
                    (unsigned)best,
                    (unsigned long)((uint64_t)best_count * 100 / app->rx_bytes));
            }
            for(int n = 0; n < taken; n++) {
                app->rx_hist[picked[n]] = picked_count[n]; // put the counts back
            }
            FURI_LOG_I(TAG, "values: %u distinct, top %s", (unsigned)distinct, top);
        }

        /* A contiguous window from the middle of the stream, so the whole thing
         * can be taken apart offline instead of one hypothesis per round trip. */
        if(!app->rx_mid_logged && app->rx_mid_len >= sizeof(app->rx_mid)) {
            app->rx_mid_logged = true;
            for(size_t line = 0; line < 4; line++) {
                char hex[64 * 3 + 1];
                for(size_t i = 0; i < 64; i++) {
                    snprintf(hex + i * 3, 4, "%02X ", app->rx_mid[line * 64 + i]);
                }
                FURI_LOG_I(
                    TAG,
                    "mid %u at %lu baud: %s",
                    (unsigned)line,
                    deauth_baud_rates[app->baud_index],
                    hex);
            }
        }

        FURI_LOG_I(
            TAG,
            "%lu baud, rail %u mV%s%s, state %d, rx %lu bytes (%lu odd, magic A4-5A %lu, 4A-B4 %lu, 94-68 %lu, 52-2D %lu), frames %lu, bad frames %lu, isr drops %lu, stage %d",
            deauth_baud_rates[app->baud_index],
            (unsigned)app->rail_mv,
            app->rail_otg        ? " otg" :
            app->rail_requested  ? " no-otg(asked)" :
                                   " no-otg",
            app->rail_fault ? " FAULT" : "",
            (int)app->state,
            app->rx_bytes,
            app->rx_odd,
            app->rx_magic_variant[0],
            app->rx_magic_variant[1],
            app->rx_magic_variant[2],
            app->rx_magic_variant[3],
            app->frames,
            app->frame_errors,
            app->isr_dropped,
            (int)app->stage);

        /* Ask for a redraw. Without the module's frames nothing else does, so
         * every number on the status screens - the rail above all - would sit
         * at whatever it was when the view was created and never change. */
        app->redraw_pending = true;
    }

    uint32_t errors = app->frame_errors + app->isr_dropped;
    bool redraw = app->redraw_pending;
    app->redraw_pending = false;

    with_view_model(
        app->view,
        DeauthModel * model,
        {
            model->frames = app->frames;
            model->frame_errors = errors;
            model->rx_bytes = app->rx_bytes;
            model->baud = deauth_baud_rates[app->baud_index];
            model->baud_manual = app->baud_manual;
            /* The first bytes, printable ones kept, so the screen can say what
             * the module is actually sending rather than only how much. */
            size_t take = MIN(app->rx_first_len, sizeof(model->rx_text) - 1);
            for(size_t i = 0; i < take; i++) {
                uint8_t b = app->rx_first[i];
                model->rx_text[i] = (b >= 0x20 && b < 0x7F) ? (char)b : '.';
            }
            model->rx_text[take] = '\0';
            memcpy(model->last_line, app->last_line, sizeof(model->last_line));
            size_t hex_take = MIN(app->rx_first_len, (size_t)8);
            for(size_t i = 0; i < hex_take; i++) {
                snprintf(model->rx_hex + i * 3, 4, "%02X ", app->rx_first[i]);
            }
            model->rx_hex[hex_take ? hex_take * 3 - 1 : 0] = '\0';
            model->rail_mv = app->rail_mv;
            model->rail_fault = app->rail_fault;
            model->rail_otg = app->rail_otg;
            model->rail_requested = app->rail_requested;
            model->rail_tries = app->rail_tries;
        },
        redraw);
}

/* The rail, on the screen. The Flipper's log is out of reach whenever the module
 * is the thing in question, because reading it needs the USB cable that stops the
 * module, so this is the one place a reading can be taken from. */
#if DEAUTH_DEBUG_SCREEN
static void deauth_draw_rail(Canvas* canvas, const DeauthModel* model) {
    char buf[64];
    canvas_set_font(canvas, FontSecondary);
    snprintf(
        buf,
        sizeof(buf),
        "5V: %u mV, %s, %ux%s",
        (unsigned)model->rail_mv,
        model->rail_otg       ? "boost on" :
        model->rail_requested ? "boost off, asked" :
                                "boost off",
        (unsigned)model->rail_tries,
        model->rail_fault ? ", FAULT" : "");
    canvas_draw_str_aligned(canvas, 64, 62, AlignCenter, AlignCenter, buf);
}
#endif

// GUI thread. Gets the locked model, never the app.
static void deauth_draw_callback(Canvas* canvas, void* _model) {
    DeauthModel* model = _model;
    char buf[40];

    if(model->state == DeauthStateModuleActive && model->screen_valid) {
        // The module's framebuffer has the same layout as the canvas buffer.
        uint8_t* buffer = canvas_get_buffer(canvas);
        size_t size = canvas_get_buffer_size(canvas);
        memcpy(buffer, model->screen, MIN(size, (size_t)FZ_SCREEN_BYTES));
        return;
    }

    canvas_clear(canvas);
    canvas_set_font(canvas, FontPrimary);

    switch(model->state) {
    case DeauthStateWaitingForModule:
        canvas_draw_str_aligned(canvas, 64, 26, AlignCenter, AlignCenter, "Attach the module");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(
            canvas, 64, 40, AlignCenter, AlignCenter, "ESP8266 deauther on the header");
        break;

    case DeauthStateInitializing:
        canvas_draw_str_aligned(canvas, 64, 26, AlignCenter, AlignCenter, "Initializing...");
        canvas_set_font(canvas, FontSecondary);
#if !DEAUTH_DEBUG_SCREEN
        canvas_draw_str_aligned(
            canvas, 64, 42, AlignCenter, AlignCenter, "Waiting for the module");
#else
        /* The byte count is the first question, ahead of the rail: anything at
         * all arriving means the module is alive and talking, whether or not it
         * is being read at the right rate. */
        snprintf(
            buf,
            sizeof(buf),
            "rx %lu B at %lu%s",
            (unsigned long)model->rx_bytes,
            (unsigned long)model->baud,
            model->baud_manual ? " (held)" : " baud");
        canvas_draw_str_aligned(canvas, 64, 22, AlignCenter, AlignCenter, buf);
        if(model->rx_bytes > 0) {
            /* The boot ROM's banner reads as text at 74880 and as rubbish
             * anywhere else, so show both: three lines of text when most of it
             * is printable, the hex otherwise. The banner's "rst cause" and
             * "boot mode" are the two fields worth having. */
            size_t printable = 0, len = strlen(model->rx_text);
            for(size_t i = 0; i < len; i++) {
                if(model->rx_text[i] != '.') printable++;
            }
            if(model->last_line[0]) {
                /* Two lines of the newest one, which beats the banner. */
                char line[25];
                size_t ll = strlen(model->last_line);
                for(size_t l = 0; l < 2; l++) {
                    size_t at = l * 24;
                    if(at >= ll) break;
                    size_t take = MIN(ll - at, (size_t)24);
                    memcpy(line, model->last_line + at, take);
                    line[take] = '\0';
                    canvas_draw_str_aligned(
                        canvas, 64, 40 + (int)l * 9, AlignCenter, AlignCenter, line);
                }
            } else if(len && printable * 2 > len) {
                char line[22];
                for(size_t l = 0; l < 3; l++) {
                    size_t at = l * 21;
                    if(at >= len) break;
                    size_t take = MIN(len - at, (size_t)21);
                    memcpy(line, model->rx_text + at, take);
                    line[take] = '\0';
                    canvas_draw_str_aligned(
                        canvas, 64, 40 + (int)l * 8, AlignCenter, AlignCenter, line);
                }
            } else {
                canvas_draw_str_aligned(canvas, 64, 42, AlignCenter, AlignCenter, model->rx_hex);
            }
        }
        deauth_draw_rail(canvas, model);
#endif
        break;

    case DeauthStateModuleActive: // handshake done, no frame yet
        canvas_draw_str_aligned(canvas, 64, 26, AlignCenter, AlignCenter, "Module ready");
        canvas_set_font(canvas, FontSecondary);
        snprintf(buf, sizeof(buf), "frames %lu, errors %lu", model->frames, model->frame_errors);
        canvas_draw_str_aligned(canvas, 64, 40, AlignCenter, AlignCenter, buf);
        break;

    case DeauthStateModuleSilent:
        canvas_draw_str_aligned(canvas, 64, 22, AlignCenter, AlignCenter, "Module went quiet");
        canvas_set_font(canvas, FontSecondary);
        snprintf(buf, sizeof(buf), "frames %lu, errors %lu", model->frames, model->frame_errors);
        canvas_draw_str_aligned(canvas, 64, 36, AlignCenter, AlignCenter, buf);
#if DEAUTH_DEBUG_SCREEN
        deauth_draw_rail(canvas, model);
#endif
        break;

    case DeauthStateModuleOutdated:
        canvas_draw_str_aligned(canvas, 64, 20, AlignCenter, AlignCenter, "Old module firmware");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(
            canvas, 64, 36, AlignCenter, AlignCenter, "Reflash the ESP8266 with the");
        canvas_draw_str_aligned(
            canvas, 64, 46, AlignCenter, AlignCenter, "sketch from this release");
        break;

    case DeauthStateModuleCrashed:
        canvas_draw_str_aligned(canvas, 64, 20, AlignCenter, AlignCenter, "Module crashed");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(
            canvas, 64, 36, AlignCenter, AlignCenter, "It is dumping its stack and");
        canvas_draw_str_aligned(
            canvas, 64, 46, AlignCenter, AlignCenter, "rebooting. Check its power.");
        break;

    case DeauthStateSerialBusy:
        canvas_draw_str_aligned(canvas, 64, 26, AlignCenter, AlignCenter, "UART is busy");
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(
            canvas, 64, 40, AlignCenter, AlignCenter, "another app holds pins 13/14");
        break;

    default:
        break;
    }
}

/* Input runs on the app thread. UP/DOWN/OK/BACK are mirrored onto the module's
 * button lines; a long BACK leaves the app. */
static bool deauth_input_callback(InputEvent* event, void* context) {
    DeauthApp* app = context;

    if(event->key == InputKeyBack && event->type == InputTypeLong) {
        deauth_buttons_idle(&app->buttons);
        view_dispatcher_stop(app->view_dispatcher);
        return true;
    }

    if(app->state != DeauthStateModuleActive) {
        /* Nothing to drive yet. Left and right step the listening rate by hand:
         * a module that only speaks when its reset button is pressed sends one
         * short burst, and an automatic hunt gives a one-in-three chance of
         * being on the right rate when it arrives. Taking the rate by hand
         * makes the test repeatable - set the rate, press reset, read. */
#if DEAUTH_DEBUG_SCREEN
        if(event->type == InputTypePress &&
           (event->key == InputKeyLeft || event->key == InputKeyRight)) {
            app->baud_manual = true;
            deauth_baud_next(app);
            app->redraw_pending = true;
            return true;
        }
#endif
        // Let Back fall through so the app can be left.
        return false;
    }

    if(event->type != InputTypePress && event->type != InputTypeRelease) return true;
    bool pressed = event->type == InputTypePress;

    switch(event->key) {
    case InputKeyUp:
        furi_hal_gpio_write(app->buttons.up, !pressed);
        return true;
    case InputKeyDown:
        furi_hal_gpio_write(app->buttons.down, !pressed);
        return true;
    case InputKeyOk:
        furi_hal_gpio_write(app->buttons.ok, !pressed);
        return true;
    case InputKeyBack:
        // Active high: GPIO15 on the ESP has to stay low while it boots.
        furi_hal_gpio_write(app->buttons.back, pressed);
        return true;
    default:
        return true;
    }
}

static uint32_t deauth_exit_callback(void* context) {
    UNUSED(context);
    return VIEW_NONE; // leaving to VIEW_NONE stops the dispatcher
}

static DeauthApp* deauth_app_alloc(void) {
    DeauthApp* app = malloc(sizeof(DeauthApp));
    memset(app, 0, sizeof(DeauthApp));

    app->buttons.up = &gpio_ext_pc3;
    app->buttons.down = &gpio_ext_pb2;
    app->buttons.ok = &gpio_ext_pb3;
    app->buttons.back = &gpio_ext_pa4;

    app->gui = furi_record_open(RECORD_GUI);
    app->rx_stream = furi_stream_buffer_alloc(DEAUTH_RX_BUF_SIZE, 1);

    app->view_dispatcher = view_dispatcher_alloc();
    view_dispatcher_attach_to_gui(app->view_dispatcher, app->gui, ViewDispatcherTypeFullscreen);

    app->view = view_alloc();
    view_set_context(app->view, app);
    view_allocate_model(app->view, ViewModelTypeLocking, sizeof(DeauthModel));
    view_set_draw_callback(app->view, deauth_draw_callback);
    view_set_input_callback(app->view, deauth_input_callback);
    view_set_previous_callback(app->view, deauth_exit_callback);
    view_dispatcher_add_view(app->view_dispatcher, DeauthViewMain, app->view);

#if DEAUTH_ENABLE_MODULE_POWER
    app->power = furi_record_open(RECORD_POWER);
#endif

#if DEAUTH_ENABLE_MODULE_DETECTION
    // The module ties this pin to ground; pulled up it reads high when nothing
    // is attached, so the 5 V rail stays off until a module is there.
    furi_hal_gpio_init(&gpio_ext_pc0, GpioModeInput, GpioPullUp, GpioSpeedLow);
    app->state = DeauthStateWaitingForModule;
#else
    app->module_attached = true;
    deauth_module_power(app, true);
    app->state = DeauthStateInitializing;
#endif

    /* Power first, then signals. Every line the Flipper drives into the module -
     * the four button pins and the UART TX - is a 3.3 V push-pull output, and
     * until the module's own rail is up its ESP8266 has 0 V on VDD. A driven pin
     * then sits above VDD + 0.3 V, outside the chip's absolute maximum, and feeds
     * the die through the pin's clamp diode: the board half-wakes, the LED comes
     * on, and the power-on reset never sees a clean rise, so the chip never runs.
     * It is also the one difference between the two configurations on the bench,
     * because a module with its own USB supply is already up before the app
     * starts. Give the rail time to rise before anything is driven. */
    furi_delay_ms(DEAUTH_RAIL_SETTLE_MS);

#if DEAUTH_ENABLE_BUTTONS
    deauth_buttons_init(&app->buttons);
#endif

    // The expansion service may hold the UART: disable it BEFORE acquiring.
    app->expansion = furi_record_open(RECORD_EXPANSION);
    expansion_disable(app->expansion);

    app->serial = furi_hal_serial_control_acquire(DEAUTH_SERIAL_ID);
    if(app->serial) {
        furi_hal_serial_init(app->serial, deauth_baud_rates[0]);
        app->baud_switch_tick = furi_get_tick();
        furi_hal_serial_async_rx_start(app->serial, deauth_serial_rx_callback, app, true);
#if !DEAUTH_DRIVE_SERIAL_TX
        /* Hand pin 13 back as an input, so the Flipper listens but never drives
         * the module's RX. Button mirroring still works; only the UART TX stops. */
        furi_hal_gpio_init_simple(&gpio_usart_tx, GpioModeAnalog);
        FURI_LOG_I(TAG, "serial TX left high-impedance");
#endif
    } else {
        FURI_LOG_E(TAG, "serial port is busy");
        app->state = DeauthStateSerialBusy;
    }

    DeauthState state = app->state;
    with_view_model(app->view, DeauthModel * model, { model->state = state; }, false);

    FuriEventLoop* loop = view_dispatcher_get_event_loop(app->view_dispatcher);
    furi_event_loop_subscribe_stream_buffer(
        loop, app->rx_stream, FuriEventLoopEventIn, deauth_rx_stream_callback, app);
    app->poll_timer = furi_event_loop_timer_alloc(
        loop, deauth_poll_timer_callback, FuriEventLoopTimerTypePeriodic, app);
    furi_event_loop_timer_start(app->poll_timer, furi_ms_to_ticks(DEAUTH_POLL_PERIOD_MS));

    view_dispatcher_switch_to_view(app->view_dispatcher, DeauthViewMain);
    return app;
}

static void deauth_app_free(DeauthApp* app) {
    // 1. Stop the producer (the RX interrupt) before anything it touches goes away.
    if(app->serial) {
        furi_hal_serial_async_rx_stop(app->serial);
        furi_hal_serial_deinit(app->serial);
        furi_hal_serial_control_release(app->serial);
    }
    expansion_enable(app->expansion);
    furi_record_close(RECORD_EXPANSION);

    // 2. Release the module's button lines and its power.
    deauth_buttons_deinit(&app->buttons);
#if DEAUTH_ENABLE_MODULE_DETECTION
    furi_hal_gpio_init_simple(&gpio_ext_pc0, GpioModeAnalog);
#endif
    deauth_module_power(app, false);
#if DEAUTH_ENABLE_MODULE_POWER
    furi_record_close(RECORD_POWER);
#endif

    // 3. Detach from the event loop before the dispatcher that owns it is freed.
    FuriEventLoop* loop = view_dispatcher_get_event_loop(app->view_dispatcher);
    furi_event_loop_timer_free(app->poll_timer);
    furi_event_loop_unsubscribe(loop, app->rx_stream);

    // 4. Views: remove from the dispatcher, then free.
    view_dispatcher_remove_view(app->view_dispatcher, DeauthViewMain);
    view_free(app->view);
    view_dispatcher_free(app->view_dispatcher);

    furi_stream_buffer_free(app->rx_stream);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t esp8266_deauth_app(void* p) {
    UNUSED(p);

    DeauthApp* app = deauth_app_alloc();
    view_dispatcher_run(app->view_dispatcher);
    deauth_app_free(app);

    return 0;
}
