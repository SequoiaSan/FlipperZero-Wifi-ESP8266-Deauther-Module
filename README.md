# (WIP)

# FlipperZero WiFi ESP8266 Deauther
 WiFi Deauther Module for FlipperZero based on ESP8266
 
 This module is full analog of DSTIKE Deauther
 See this video below to get an idea how it's working.
 
 [DSTIKE Deauther](https://www.youtube.com/watch?v=9zA6AB7qYe8)


 FlipperZero Module link below
 
 [Work demonstration](https://www.youtube.com/watch?v=tNLe_rR0gPQ)
 
 [![IMAGE ALT TEXT HERE](https://img.youtube.com/vi/tNLe_rR0gPQ/0.jpg)](https://www.youtube.com/watch?v=tNLe_rR0gPQ)
 
 # Controls
  * UP - move list up by one
  * UP (hold) - continuously move list up by one
  * DOWN - move list down by one
  * DOWN (hold) - continuously move list down by one
  * OK - select
  * BACK - one menu back
  * BACK (long press) - exit app

 
 # Help project
 Feel free to contact me with your proposals and improvements to this projects.
 
 Fork and improve!
 
 Donate if you want to support author ![ua](https://icons.iconarchive.com/icons/wikipedia/flags/16/UA-Ukraine-Flag-icon.png)
 
 **[SUPPORT](https://github.com/SequoiaSan/SequoiaSan/blob/main/README.md)**
 
 # What do you need

 1. Wemos D1 Mini (or Mini Pro) or analog
 2. FlipperZero

# How to

Precompiled .bin for ESP and firmware for FlipperZero can be found in [latest release](https://github.com/SequoiaSan/FlipperZero-Wifi-ESP8266-Deauther-Module/releases)

### [Flash ESP8266 in you web browser](https://sequoiasan.github.io/FlipperZero-Wifi-ESP8266-Deauther-Module/)

or

[How To Flash .bin to ESP](https://github.com/SequoiaSan/Guide-How-To-Upload-bin-to-ESP8266-ESP32)


[How To Update FlipperZero firmware](https://www.youtube.com/watch?v=PUn7XJrslQ4) (choose **Install from file**)


### Or compile the firmwares yourself

**Flipper Zero app (.fap)**

The app is a regular external application, so it is built with
[ufbt](https://pypi.org/project/ufbt/) and copied to the SD card - the Flipper firmware itself
does not have to be rebuilt:

```bash
python3 -m pip install --upgrade ufbt
ufbt update                       # SDK for the latest official release
cd FlipperZeroModule/FlipperZero-ESP8266-Deauth-App
ufbt                              # -> dist/esp8266_deauth.fap
ufbt launch                       # upload over USB and start it (close qFlipper first)
```

Copy `dist/esp8266_deauth.fap` to `/ext/apps/GPIO/` on the SD card if you would rather install it
by hand. It appears under **Apps -> GPIO -> DSTIKE Deauther**.

A `.fap` has to match the API major version of the firmware it runs on. For a custom firmware
(Unleashed, Momentum, RogueMaster) build with that firmware's own SDK, for example
`ufbt update --index-url=https://up.unleashedflip.com/directory.json`, or use its build system.

**ESP8266 module firmware**

The sketch needs the deauther ESP8266 core (a patched core; the stock
`esp8266:esp8266` one cannot send the frames this firmware relies on):

```bash
arduino-cli core update-index \
  --additional-urls https://raw.githubusercontent.com/SpacehuhnTech/arduino/main/package_spacehuhn_index.json
arduino-cli core install deauther:esp8266@2.7.5 \
  --additional-urls https://raw.githubusercontent.com/SpacehuhnTech/arduino/main/package_spacehuhn_index.json
arduino-cli compile --fqbn deauther:esp8266:generic:eesz=4M1M \
  --build-property "build.extra_flags=-DESP8266 -DFLIPPERZERO_MODULE_SEQUOIA" \
  --library libraries/FlipperScreenLink \
  --output-dir dist esp8266_deauther
```

**Set `eesz` to the flash size your module actually has.** Left off, the core builds for a 1 MB
part and points the SDK at `0xFC000` for the radio calibration data. On a 4 MB module that data
lives at `0x3FC000`, so the SDK reads an erased sector instead and the firmware dies inside
`phy_init` with `Exception (28)` in `tx_pwr_backoff`, about two seconds after boot - every time the
access point comes up. The symptom is a module that announces itself, sends a few good frames and
then reboots in a loop, which the app reports as "Module crashed". `esptool flash-id` tells you the
size; use `eesz=4M1M` for a 4 MB part, or `4M` if you want no filesystem.

Flash with an erase first, so the chip regenerates its calibration rather than reusing whatever the
previous firmware left behind:

```bash
python -m esptool --port COM6 erase-flash
python -m esptool --port COM6 write-flash 0x0 dist/esp8266_deauther.ino.bin
```

Both builds also run in CI on every push (`.github/workflows/build.yml`), and the `.fap` and `.bin`
are attached to the run as artifacts.

Use next schematics to solder the WiFi Scanner board for FlipperZero

![image](https://github.com/SequoiaSan/FlipperZero-Wifi-ESP8266-Deauther-Module/blob/FlipperZero-Module-v2/FlipperZeroModule/rep_images/Schematics_1.jpg?raw=true)

# The link between the two

The module mirrors its 128x64 OLED framebuffer to the Flipper over UART at 230400 baud, and the
Flipper drives four of the module's button inputs with GPIO lines.

* On boot the module sends `WFDM_0.2\n`. The app only starts drawing once it has seen that line,
  and reports "Old module firmware" if the module still answers `WFDM_0.1`, so reflash both sides
  together.
* Screen updates are framed: `A5 5A | type | length (16 bit LE) | payload | xor`. Only the 8-pixel
  rows that changed are sent, with a full frame at least every 2 s, so a dropped byte costs one
  frame instead of shifting the picture for good.
* UP/DOWN/OK idle high and are pulled low while pressed. BACK sits on the ESP's GPIO15, which must
  be low while the ESP boots, so that line idles low and is driven high while pressed.
* The protocol is defined once, in `libraries/FlipperScreenLink/src/FlipperScreenProtocol.h`. The
  Flipper app keeps a copy under its own folder because a `.fap` cannot include from outside it;
  `tools/protocol_test/run.sh` fails if the two drift apart.

# Wiring the module needs

UART, 5 V and ground are all the app needs to show the module's screen. The rest is optional and
has to be soldered for the matching feature to work:

| Flipper pin | ESP8266 | Needed for |
| --- | --- | --- |
| 13 (TX) / 14 (RX) | RX / TX | the screen - required |
| 1 (5V), 8/11/18 (GND) | VIN, GND | power - required |
| 16 (PC0) | GND | the "Attach the module" screen. Set `DEAUTH_ENABLE_MODULE_DETECTION` to 1 in `esp8266_deauth.c` only if this pin really is tied to ground; left floating, the reading is a coin flip |
| PC3 / PB2 / PB3 / PA4 | GPIO14 / 12 / 13 / 15 | UP / DOWN / OK / BACK. Without them the Flipper mirrors the screen but cannot drive the menu |

With detection off the module is powered as soon as the app starts, and the app shows
"Module went quiet" if no frame arrives for 5 s.

## Powering the module

**Do not use the module while the Flipper is plugged into a computer.** Pin 1 is tied to the
Flipper's 5 V net, which a USB cable ties to the host's supply, and the module's regulator cannot
start against it: the ESP8266 runs its bootloader, prints its boot banner and then never reaches
`setup()` - no handshake, no frames, and no crash to explain it. The app shows "Initializing..."
for ever. Unplug the Flipper from the computer and the same module, on the same header, starts and
streams normally. This was measured with the Flipper powered, switched off, and merely charging:
only the cable matters, and it is the only line bridged between the two boards. It is not a
start-up problem either: plugging the cable in while the module was mirroring stopped it mid-stream,
and the app moved from the module's picture to "Module went quiet".

That makes the module's screen impossible to debug over the Flipper's CLI, because reading the log
needs the cable that breaks the module. Read the module's own serial instead.

**On the bench the module would not start from the Flipper's 5 V pin.** With no cable of its own,
the module blinks once and never gets past its bootloader, whether the Flipper runs on its battery
or on a charger, and the app sits on "Initializing..." for ever. With its own USB supply, on the
same header, with the Flipper on battery, it starts and the mirroring works. Forcing 5 V on from
the Flipper's own GPIO settings, rather than letting the app enable it, does not help, and neither
does pressing the module's reset button afterwards: the LED flashes, so the board is powered, and
the ESP still never runs.

It is not the rail running out of current, which is what that looks like at first. The Flipper's
5 V pin is the charger's VBUS node, driven by the BQ25896's boost converter when there is no cable,
and the firmware configures that boost at `BOOSTV` 5.062 V with `BOOST_LIM` 1.4 A
(`lib/drivers/bq25896.c`, `bq25896_init`). Flipper's own documentation rates both pin 1 and pin 9 at
1.2 A. An ESP8266 peaks at a few hundred milliamps, so the rail is not short of headroom, and the
"400 mA / USB direct" and "500 mA" figures printed on the diagrams above are old community numbers
rather than the current ratings.

What the app did get wrong is the order. It drove the four button pins, and the UART TX, before it
switched the module's rail on. Those are 3.3 V push-pull outputs, and until the rail is up the
ESP8266 has 0 V on VDD, so each driven pin sits above the chip's absolute maximum of VDD + 0.3 V and
feeds the die through its clamp diode. The board half-wakes on that leakage - enough for the LED -
and the power-on reset never sees a clean rise, so the chip never runs. It is also the only
difference between the two configurations on the bench: a module with its own USB supply is already
up before the app starts, so the same code is harmless there. The app now enables the rail first,
waits `DEAUTH_RAIL_SETTLE_MS`, and only then drives anything.

If a module still will not start from pin 1, the app puts the rail's own reading on the screen -
"5V pin: 5012 mV", and "boost FAULT" if the converter shut itself down - because reading the
Flipper's log needs the USB cable that stops the module, so the screen is the only instrument left.
About 5.0 V with no fault means the rail is fine and the problem is on the module's side of the
header, usually a 5 V or ground contact that is good enough to light the LED and not good enough to
run a radio. A reading well under 5 V, or a fault, means the rail itself.

The combination that is known to work, and the one the mirroring was first demonstrated in, is:
module on the header, its own USB cable supplying it - a phone charger or a power bank will do -
and the Flipper on its battery.

If the module has its own supply, set `DEAUTH_ENABLE_MODULE_POWER` to 0 in `esp8266_deauth.c`. The
app then never energises the rail and leaves pin 1 floating, which is the combination the mirroring
was first demonstrated in. Left at 1 the app powers the module from the Flipper, which is what a
module with no other supply needs.

Two more switches exist for the same kind of question. `DEAUTH_ENABLE_BUTTONS` 0 leaves the four
button pins high-impedance, and `DEAUTH_DRIVE_SERIAL_TX` 0 hands pin 13 back as an input after the
port is open, so the Flipper listens without driving the module's RX. Both default to 1; they are
there to take a line out of the picture without lifting it.

While nothing has parsed, the app cycles through three baud rates every 5 s: the protocol's 230400,
115200 (where a crashed ESP8266 prints its postmortem, whatever the sketch set) and 74880 (where the
boot ROM prints its reset banner, because it runs from the 26 MHz crystal before the sketch retunes
the clock). A module that reaches none of them is not running at all.

**Flashing the module while it sits on the Flipper does not work.** The Flipper's UART TX holds the
module's RX line, so the ESP's bootloader never hears esptool even though it is in download mode.
Take the module off the header, or power the Flipper down, before reflashing it.

# Issues

If you have issues with unintended app restart then try to add an AMS1117 voltage regulator on 5V to drop it to 3V3 and feed the module.
*I would recomend do that*

**The diagram below wires that regulator to the wrong pin.** Its 3.3 V output goes to the module's
`5V` pad, which is the input of the module's own regulator. That regulator needs its input above its
output by its dropout voltage, so feeding it 3.3 V leaves about 3.0-3.2 V on the ESP's rail at rest
and less than that during a transmit burst, which is below the ESP8266's 3.0 V minimum: it produces
the resets it is meant to prevent. The output belongs on the `3V3` pad instead, bypassing the
module's regulator. Do not feed both pads, and do not leave the module's USB cable plugged in while
the `3V3` pad is driven, or two regulators end up fighting over the same rail.

A simpler version of the same idea needs no extra board: the Flipper's pin 9 is 3.3 V, rated 1.2 A,
and is on before the app starts, so it can feed the module's `3V3` pad directly. That also leaves
the 5 V boost out of the picture entirely. The one caveat is that pin 9 also powers the microSD
card, and the firmware drops it briefly when mounting the card or updating itself, which will reset
the module.

![image](https://github.com/SequoiaSan/FlipperZero-Wifi-ESP8266-Deauther-Module/blob/FlipperZero-Module-v2/FlipperZeroModule/rep_images/Schematics_2.jpg?raw=true)




# ESP8266 Deauther Version 2

<p align="center">
  <img alt="PICTURE logo" src="https://raw.githubusercontent.com/wiki/spacehuhn/esp8266_deauther/img/deauther_logo.png" width="200">
  <br>
  <b>Scan for WiFi devices, block selected connections, create dozens of networks and confuse WiFi scanners!</b>
  <br>
  <br>
</p>

## Difference to Version 3

[Version 3](https://github.com/SpacehuhnTech/esp8266_deauther/tree/v3) is in development. It is stable to use, but it is very different.  
It is command line based, which allows it to offer not just more features, but make them more customizable.  

| Feature | Version 2 | Version 3 |
| ------- | --------- | --------- |
| Web Interface | ✅ | |
| Display support | ✅ | |
| Serial Command Line | ✅ | ✅ |
| Scanner | ✅ | ✅ |
| Deauth attack | ✅ | ✅ |
| Beacon attack | ✅ | ✅ |
| Probe attack | ✅ | ✅ |
| [Huhnitor](https://github.com/spacehuhntech/huhnitor) support | | ✅ |
| Signal strength scanner | | ✅ |
| Authentication scanner | | ✅ |
| Rogue AP | | ✅ |

## Installation

Please refer to the [installation guide in our wiki](https://github.com/spacehuhntech/esp8266_deauther/wiki/Installation).  
If you're just looking for the .bin files, go to [releases](https://github.com/spacehuhn/esp8266_deauther/releases).  

## About this project
This software allows you to easily perform a variety of actions to test 802.11 wireless networks by using an inexpensive ESP8266 WiFi SoC (System On A Chip).  

The main feature, the deauthentication attack, is used to disconnect devices from their WiFi network.  
No one seems to care about this huge vulnerability in the official 802.11 WiFi standard, so I took action and enabled everyone who has less than 10 USD to spare to recreate this project.  
I hope it raises more attention on the issue. In 2009 the WiFi Alliance actually fixed the problem (see [802.11w](https://en.wikipedia.org/wiki/IEEE_802.11w-2009)), but only a few companies implemented it into their devices and software.  
To effectively prevent a deauthentication attack, both client and access point must support the 802.11w standard with protected management frames (PMF).  
While most client devices seem to support it when the access point forces it, basically no WiFi access point has it enabled.  

Feel free to test your hardware out, annoy these companies with the problem, share this project and push for a fix!
This project is also a great way to learn more about WiFi, micro controllers, Arduino, hacking and electronics/programming in general.  
**But please use this tool responsibly and do not use it against others without their permission!**

## WiFi Jammer

Many refer to this project as a WiFi jammer. This is problematic, because this firmware is **not** turning your ESP8266 into a radio or frequency jammer. But this is how most people imagine it without further explaination.  

So if you like to learn more about the difference, we made a whole video about it:  
[![Deauther or Jammer: What's the difference?](https://img.youtube.com/vi/gOyfD44A7rE/0.jpg)](https://www.youtube.com/watch?v=gOyfD44A7rE)

## Supported Development Boards

This firmware can run on any **ESP8266**, not however on the ESP32!  
The most popular development boards, the `NodeMCU` and `Wemos d1 mini`, work great for this project.  

If you like to support our work, you can buy get a boards made with this project in mind.  
They come preflashed with the firmware, so you can start right away.  
You can chose between:

**[Spacehuhn Store](https://spacehuhn.store)**:  
Our very own store where all revenue goes directly to us and towards the development of new and exciting projects :)  
We manufacture and ship from Germany.  

**[Maltronics](https://maltronics.com/)**:  
We partnered with Maltronics to bring you high quality hacking gadgets.  
They are based in the UK.  

**[DSTIKE](https://dstike.com/)**:  
DSTIKE was our first partner. They manufactured the first official deauther boards.  
They offer a wide range of deauthers in a variety of form factors, including a smart watch.  
They are based in China, but their products are available through a variety of stores:  
- [Tindie](https://tindie.com/stores/lspoplove)  
- [AliExpress](https://dstike.aliexpress.com/store/2996024)  
- [Taobao](https://shop135375846.taobao.com)  

## Disclaimer

This project is a proof of concept for testing and educational purposes.  
Neither the ESP8266, nor its SDK was meant or built for such purposes. Bugs can occur!  

Use it only against your own networks and devices!  
Please check the legal regulations in your country before using it.  
We don't take any responsibility for what you do with this program.  

## Acknowledgements

A huge thanks to:  

- [@deantonious](http://github.com/deantonious)
- [@jLynx](https://github.com/jLynx)
- [@lspoplove](https://github.com/lspoplove)
- [@schinfo](https://github.com/schinfo)
- [@tobozo](https://github.com/tobozo)
- [@xdavidhu](https://github.com/xdavidhu)
- [@PwnKitteh](https://github.com/PwnKitteh)

for helping out with various things regarding this project and keeping it alive!  
Also thanks to everyone working on the libraries used for this project:  

- [esp8266-oled-ssd1306](https://github.com/ThingPulse/esp8266-oled-ssd1306)
- [ArduinoJson](https://github.com/bblanchon/ArduinoJson)
- [Adafruit_DotStar](https://github.com/adafruit/Adafruit_DotStar)
- [Adafruit_NeoPixel](https://github.com/adafruit/Adafruit_NeoPixel)
- [DS3231](https://github.com/NorthernWidget/DS3231)
- [my92xx](https://github.com/xoseperez/my92xx)

We also thank Espressif and their community for this awesome chip and all the software and hardware projects around it and the countless tutorials you can find online!  

## License 

This software is licensed under the MIT License. See the [license file](LICENSE) for details.  
