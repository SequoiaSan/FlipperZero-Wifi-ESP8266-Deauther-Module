/* Shared definitions for the Flipper Zero <-> ESP8266 deauther module link.
 *
 * This file exists twice, once per side of the link:
 *   FlipperZeroModule/FlipperZero-ESP8266-Deauth-App/FlipperZeroWiFiDeauthModuleDefines.h
 *   esp8266_deauther/FlipperZeroWiFiDeauthModuleDefines.h
 * The two copies must stay byte-identical - change them together.
 */

#ifndef FLIPPERZERO_WIFI_DEAUTH_MODULE_DEFINES_H
#define FLIPPERZERO_WIFI_DEAUTH_MODULE_DEFINES_H

/* ===== Handshake ===== *
 * The module sends this string, terminated by '\n', once after boot. The app
 * only starts interpreting frames after it has seen it, so a module running
 * older firmware (which sent "WFDM_0.1" without a terminator and then a raw,
 * unframed byte stream) is detected and reported instead of drawing garbage.
 */
#define WIFI_MODULE_INIT_VERSION      "WFDM_0.2"
#define MODULE_CONTEXT_INITIALIZATION WIFI_MODULE_INIT_VERSION
#define WIFI_MODULE_INIT_LEGACY       "WFDM_0.1"

#define FLIPPERZERO_SERIAL_BAUD 230400

/* ===== Screen ===== *
 * Both the ESP's OLED library and the Flipper's canvas use the same memory
 * layout: 8 pages of 128 bytes, one byte = 8 vertically stacked pixels, LSB on
 * top. A page payload can therefore be copied straight into the canvas buffer.
 */
#define FZ_SCREEN_WIDTH  128
#define FZ_SCREEN_PAGES  8
#define FZ_SCREEN_HEIGHT (FZ_SCREEN_PAGES * 8)
#define FZ_SCREEN_BYTES  (FZ_SCREEN_WIDTH * FZ_SCREEN_PAGES)

/* ===== Frame protocol ===== *
 * Every screen update is framed, so that a dropped or corrupted byte costs one
 * frame instead of shifting the picture for good:
 *
 *   0xA5 0x5A  type  len_lo len_hi  payload[len]  xor
 *
 * len is little endian and counts payload bytes only. xor is the exclusive or
 * of type, len_lo, len_hi and every payload byte. A frame with an unknown type,
 * an oversized length or a bad checksum is dropped and the parser resynchronises
 * on the next magic sequence.
 *
 *   FZ_FRAME_TYPE_FULL: payload is FZ_SCREEN_BYTES bytes, pages 0..7.
 *   FZ_FRAME_TYPE_PAGES: payload is page_first, page_last, then
 *                        (page_last - page_first + 1) * FZ_SCREEN_WIDTH bytes.
 *                        Used to send only the pages that changed.
 */
#define FZ_FRAME_MAGIC_0 0xA5
#define FZ_FRAME_MAGIC_1 0x5A

#define FZ_FRAME_TYPE_FULL  0x01
#define FZ_FRAME_TYPE_PAGES 0x02

#define FZ_FRAME_HEADER_SIZE 5
#define FZ_FRAME_MAX_PAYLOAD (2 + FZ_SCREEN_BYTES)

#endif /* FLIPPERZERO_WIFI_DEAUTH_MODULE_DEFINES_H */
