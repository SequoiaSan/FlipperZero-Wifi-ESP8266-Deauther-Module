#!/usr/bin/env bash
# Host-side round-trip test of the Flipper <-> module screen protocol.
#
# It compiles the real encoder (esp8266_deauther/src/flipperzero/FlipperZeroSerial.h)
# and the real parser (the app's esp8266_deauth.c) for the PC, against small stubs
# for Arduino and for the firmware API, and checks that what the module sends is
# what the app draws - including dirty-page updates, a corrupted byte and noise.
#
# Usage: tools/protocol_test/run.sh
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
app="$root/FlipperZeroModule/FlipperZero-ESP8266-Deauth-App"
esp="$root/esp8266_deauther"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

# Both sides are used as they are shipped; only the includes are redirected.
cp "$app/FlipperZeroWiFiDeauthModuleDefines.h" "$work/defines.h"
cmp -s "$app/FlipperZeroWiFiDeauthModuleDefines.h" \
       "$esp/FlipperZeroWiFiDeauthModuleDefines.h" ||
    { echo "the two copies of FlipperZeroWiFiDeauthModuleDefines.h differ" >&2; exit 1; }

sed -e 's#include "../esp8266-oled-ssd1306-4.1.0/OLEDDisplay.h"#include "esp_side.h"#' \
    -e 's#include "../../FlipperZeroWiFiDeauthModuleDefines.h"#include "defines.h"#' \
    "$esp/src/flipperzero/FlipperZeroSerial.h" > "$work/FlipperZeroSerial_host.h"

sed -e 's@#include <furi.h>@#include "furi_stubs.h"@' \
    -e '/#include <furi_hal.h>/d' \
    -e '/#include <gui\//d' \
    -e '/#include <expansion\//d' \
    -e '/#include <power\//d' \
    -e 's@#include "FlipperZeroWiFiDeauthModuleDefines.h"@#include "defines.h"@' \
    "$app/esp8266_deauth.c" > "$work/app_host.c"
cat "$here/test_hooks.c" >> "$work/app_host.c"

cp "$here/esp_side.h" "$here/furi_stubs.h" "$here/protocol_test.cpp" "$work/"

cd "$work"
# -Wno-format: uint32_t is 'unsigned long' on the Flipper and 'unsigned int' here.
gcc -std=gnu11 -O1 -Wall -Wextra -Wno-format -Wno-unused-function -Wno-unused-variable -c app_host.c -o app_host.o
g++ -std=c++17 -O1 -Wall -Wextra -c protocol_test.cpp -o protocol_test.o
g++ -o protocol_test protocol_test.o app_host.o
./protocol_test
