/* Host stubs: just enough of the firmware API for the frame parser in
 * esp8266_deauth.c to be compiled and exercised on a PC. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#define UNUSED(x) (void)(x)
#define FURI_LOG_I(tag, ...) (void)0
#define FURI_LOG_D(tag, ...) (void)0
#define FURI_LOG_W(tag, ...) (void)0
#define FURI_LOG_E(tag, ...) (void)0

typedef struct Gui Gui;
typedef struct Expansion Expansion;
typedef struct ViewDispatcher ViewDispatcher;
typedef struct View View;
typedef struct Power Power;
typedef struct Canvas Canvas;
typedef struct FuriEventLoop FuriEventLoop;
typedef struct FuriEventLoopTimer FuriEventLoopTimer;
typedef struct FuriHalSerialHandle FuriHalSerialHandle;
typedef struct FuriStreamBuffer FuriStreamBuffer;
typedef void FuriEventLoopObject;
typedef struct { int pin; } GpioPin;

typedef enum { FuriHalSerialRxEventData = 1 } FuriHalSerialRxEvent;
typedef enum { FuriHalSerialIdUsart } FuriHalSerialId;
typedef enum { GpioModeOutputPushPull, GpioModeAnalog, GpioModeInput } GpioMode;
typedef enum { GpioPullUp } GpioPull;
typedef enum { GpioSpeedLow } GpioSpeed;
typedef enum { FuriEventLoopEventIn } FuriEventLoopEvent;
typedef enum { FuriEventLoopTimerTypePeriodic } FuriEventLoopTimerType;
typedef enum { ViewDispatcherTypeFullscreen } ViewDispatcherType;
typedef enum { ViewModelTypeLocking } ViewModelType;
typedef enum { InputKeyUp, InputKeyDown, InputKeyLeft, InputKeyRight, InputKeyOk, InputKeyBack } InputKey;
typedef enum { InputTypePress, InputTypeRelease, InputTypeLong, InputTypeShort } InputType;
typedef struct { InputKey key; InputType type; } InputEvent;
typedef enum { FontPrimary, FontSecondary } Font;
typedef enum { AlignCenter, AlignLeft, AlignRight, AlignTop, AlignBottom } Align;

#define VIEW_NONE 0xFFFFFFFF
#define RECORD_GUI "gui"
#define RECORD_POWER "power"
#define RECORD_EXPANSION "expansion"

static GpioPin gpio_ext_pc3, gpio_ext_pb2, gpio_ext_pb3, gpio_ext_pa4, gpio_ext_pc0;

/* The one piece of real state the test needs: the view model. */
void* g_model;
#define with_view_model(view, decl, body, redraw) \
    do {                                         \
        decl = g_model;                          \
        body;                                    \
        (void)(redraw);                          \
    } while(0)

static inline void* furi_record_open(const char* n) { (void)n; return NULL; }
static inline void furi_record_close(const char* n) { (void)n; }
static inline FuriStreamBuffer* furi_stream_buffer_alloc(size_t a, size_t b) { (void)a; (void)b; return NULL; }
static inline void furi_stream_buffer_free(FuriStreamBuffer* s) { (void)s; }
static inline size_t furi_stream_buffer_send(FuriStreamBuffer* s, const void* d, size_t n, uint32_t t) { (void)s; (void)d; (void)t; return n; }
static inline size_t furi_stream_buffer_receive(FuriStreamBuffer* s, void* d, size_t n, uint32_t t) { (void)s; (void)d; (void)n; (void)t; return 0; }
static inline uint32_t furi_ms_to_ticks(uint32_t ms) { return ms; }
static inline uint32_t furi_get_tick(void) { return 0; }
static inline void furi_delay_ms(uint32_t ms) { (void)ms; }
typedef struct { int unused; } FuriHalI2cBusHandle;
static const FuriHalI2cBusHandle furi_hal_i2c_handle_power;
static inline void furi_hal_i2c_acquire(const FuriHalI2cBusHandle* h) { (void)h; }
static inline void furi_hal_i2c_release(const FuriHalI2cBusHandle* h) { (void)h; }
static inline bool furi_hal_i2c_read_reg_8(
    const FuriHalI2cBusHandle* h, uint8_t addr, uint8_t reg, uint8_t* out, uint32_t t) {
    (void)h; (void)addr; (void)reg; (void)t;
    *out = 0;
    return true;
}
static inline bool furi_hal_power_is_otg_enabled(void) { return true; }
static inline float furi_hal_power_get_usb_voltage(void) { return 5.0f; }
static inline bool furi_hal_power_check_otg_fault(void) { return false; }
static inline void furi_hal_gpio_init_simple(const GpioPin* p, GpioMode m) { (void)p; (void)m; }
static inline void furi_hal_gpio_init(const GpioPin* p, GpioMode m, GpioPull u, GpioSpeed s) { (void)p; (void)m; (void)u; (void)s; }
static inline void furi_hal_gpio_write(const GpioPin* p, bool v) { (void)p; (void)v; }
static inline bool furi_hal_gpio_read(const GpioPin* p) { (void)p; return true; }
static inline FuriHalSerialHandle* furi_hal_serial_control_acquire(FuriHalSerialId i) { (void)i; return NULL; }
static inline void furi_hal_serial_control_release(FuriHalSerialHandle* h) { (void)h; }
static inline void furi_hal_serial_init(FuriHalSerialHandle* h, uint32_t b) { (void)h; (void)b; }
static inline void furi_hal_serial_deinit(FuriHalSerialHandle* h) { (void)h; }
static inline void furi_hal_serial_async_rx_start(FuriHalSerialHandle* h, void* cb, void* ctx, bool r) { (void)h; (void)cb; (void)ctx; (void)r; }
static inline void furi_hal_serial_async_rx_stop(FuriHalSerialHandle* h) { (void)h; }
static inline bool furi_hal_serial_async_rx_available(FuriHalSerialHandle* h) { (void)h; return false; }
static inline uint8_t furi_hal_serial_async_rx(FuriHalSerialHandle* h) { (void)h; return 0; }
static inline Power* power_record(void) { return NULL; }
static inline bool power_is_otg_enabled(Power* p) { (void)p; return false; }
static inline void power_enable_otg(Power* p, bool e) { (void)p; (void)e; }
static inline void expansion_disable(Expansion* e) { (void)e; }
static inline void expansion_enable(Expansion* e) { (void)e; }
static inline ViewDispatcher* view_dispatcher_alloc(void) { return NULL; }
static inline void view_dispatcher_free(ViewDispatcher* v) { (void)v; }
static inline void view_dispatcher_attach_to_gui(ViewDispatcher* v, Gui* g, ViewDispatcherType t) { (void)v; (void)g; (void)t; }
static inline void view_dispatcher_add_view(ViewDispatcher* v, uint32_t i, View* w) { (void)v; (void)i; (void)w; }
static inline void view_dispatcher_remove_view(ViewDispatcher* v, uint32_t i) { (void)v; (void)i; }
static inline void view_dispatcher_switch_to_view(ViewDispatcher* v, uint32_t i) { (void)v; (void)i; }
static inline void view_dispatcher_run(ViewDispatcher* v) { (void)v; }
static inline void view_dispatcher_stop(ViewDispatcher* v) { (void)v; }
static inline FuriEventLoop* view_dispatcher_get_event_loop(ViewDispatcher* v) { (void)v; return NULL; }
static inline View* view_alloc(void) { return NULL; }
static inline void view_free(View* v) { (void)v; }
static inline void view_set_context(View* v, void* c) { (void)v; (void)c; }
static inline void view_allocate_model(View* v, ViewModelType t, size_t s) { (void)v; (void)t; (void)s; }
static inline void view_set_draw_callback(View* v, void* c) { (void)v; (void)c; }
static inline void view_set_input_callback(View* v, void* c) { (void)v; (void)c; }
static inline void view_set_previous_callback(View* v, void* c) { (void)v; (void)c; }
static inline void furi_event_loop_subscribe_stream_buffer(FuriEventLoop* l, FuriStreamBuffer* s, FuriEventLoopEvent e, void* cb, void* ctx) { (void)l; (void)s; (void)e; (void)cb; (void)ctx; }
static inline void furi_event_loop_unsubscribe(FuriEventLoop* l, void* o) { (void)l; (void)o; }
static inline FuriEventLoopTimer* furi_event_loop_timer_alloc(FuriEventLoop* l, void* cb, FuriEventLoopTimerType t, void* ctx) { (void)l; (void)cb; (void)t; (void)ctx; return NULL; }
static inline void furi_event_loop_timer_start(FuriEventLoopTimer* t, uint32_t p) { (void)t; (void)p; }
static inline void furi_event_loop_timer_free(FuriEventLoopTimer* t) { (void)t; }
static inline uint8_t* canvas_get_buffer(Canvas* c) { (void)c; return NULL; }
static inline size_t canvas_get_buffer_size(const Canvas* c) { (void)c; return 1024; }
static inline void canvas_clear(Canvas* c) { (void)c; }
static inline void canvas_set_font(Canvas* c, Font f) { (void)c; (void)f; }
static inline void canvas_draw_str_aligned(Canvas* c, int x, int y, Align h, Align v, const char* s) { (void)c; (void)x; (void)y; (void)h; (void)v; (void)s; }
