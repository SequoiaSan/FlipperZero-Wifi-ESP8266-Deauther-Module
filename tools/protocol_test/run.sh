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

# Every file under test is used as it is shipped; only the includes are redirected.
cp "$app/FlipperZeroWiFiDeauthModuleDefines.h" "$work/defines.h"

sed -e 's@#include <furi.h>@#include "furi_stubs.h"@' \
    -e '/#include <furi_hal.h>/d' \
    -e '/#include <gui\//d' \
    -e '/#include <expansion\//d' \
    -e '/#include <power\//d' \
    -e 's@#include "FlipperZeroWiFiDeauthModuleDefines.h"@#include "defines.h"@' \
    "$app/esp8266_deauth.c" > "$work/app_host.c"
cat "$here/test_hooks.c" >> "$work/app_host.c"

cp "$here/esp_side.h" "$here/furi_stubs.h" "$here/protocol_test.cpp" "$work/"
cp "$here/arduino_stubs.h" "$here/wire_test.cpp" "$work/"
cp "$root/libraries/FlipperScreenLink/src/FlipperScreenLink.h" \
   "$root/libraries/FlipperScreenLink/src/FlipperMirrorWire.h" \
   "$root/libraries/FlipperScreenLink/src/FlipperMirrorDisplay.h" "$work/"
# The library owns the protocol; both copies on the link must match it.
for copy in "$app/FlipperZeroWiFiDeauthModuleDefines.h"; do
    diff <(grep -v "^ \*\|^/\*\|^#ifndef FLIPPER\|^#define FLIPPER_SCREEN_PROTOCOL_H\|^#define FLIPPERZERO_WIFI\|^#endif" \
               "$root/libraries/FlipperScreenLink/src/FlipperScreenProtocol.h") \
         <(grep -v "^ \*\|^/\*\|^#ifndef FLIPPER\|^#define FLIPPER_SCREEN_PROTOCOL_H\|^#define FLIPPERZERO_WIFI\|^#endif" \
               "$copy") > /dev/null ||
        { echo "$copy has drifted from libraries/FlipperScreenLink/src/FlipperScreenProtocol.h" >&2; exit 1; }
done
sed -e 's@#include "FlipperScreenProtocol.h"@#include "defines.h"@' \
    -i "$work/FlipperScreenLink.h"

# Arduino.h and Stream.h come from the stubs, not from a core.
printf '#pragma once\n#include "arduino_stubs.h"\n' > "$work/Arduino.h"
cp "$work/Arduino.h" "$work/Stream.h"

cd "$work"
# -Wno-format: uint32_t is 'unsigned long' on the Flipper and 'unsigned int' here.
gcc -std=gnu11 -O1 -Wall -Wextra -Wno-format -Wno-unused-function -Wno-unused-variable -c app_host.c -o app_host.o
g++ -std=c++17 -O1 -Wall -Wextra -I. -c protocol_test.cpp -o protocol_test.o
g++ -o protocol_test protocol_test.o app_host.o
./protocol_test

g++ -std=c++17 -O1 -Wall -Wextra -I. -c wire_test.cpp -o wire_test.o
g++ -o wire_test wire_test.o app_host.o
./wire_test
