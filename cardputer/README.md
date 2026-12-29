# NXCockpit for Cardputer ADV

Pocket remote for [swmon](../switch/): live clocks, load, temperatures, fan and power, manual clocks,
Horizon OC game profiles and Atmosphère cheats. English and Russian. Version 0.1.1.

## Install

Write `release/nxcockpit-cardputer-adv-0.1.1.bin` at address **0x0** (chip ESP32-S3):

    esptool --chip esp32s3 write-flash 0x0 nxcockpit-cardputer-adv-0.1.1.bin

Download mode: power switch OFF, hold **G0**, plug in the USB cable, release G0. After writing, switch the power on again.

## First start

1. Choose the language (`1` English, `2` Русский).
2. `1` home Wi-Fi (2.4 GHz): pick the network and type the password. `2` Cardputer network: join the Switch to the shown network (not tested on a console yet).
3. Start swmon on the Switch (ovlSysmodules). The Cardputer finds it by itself.
4. To change anything, pair once: Settings (`S`) › Pairing, then on the Switch hold **ZL+ZR** and press **−**.

## Keys

| Key | Action |
|---|---|
| `,` `/` | previous / next page |
| `;` `.` | up / down (graphs on data pages) |
| `1`–`9` | jump to a page |
| `-` `=` then `Enter` | choose and apply a temporary clock (CPU, GPU, RAM pages) |
| `W` / `X` | save the clock to the game profile / remove manual clocks |
| `[` `]` `P` | graph time span / pause |
| `S`, `` ` `` | settings, back |
| `H` | help |
| G0 button | brightness |

Manual clocks are removed automatically at 80 °C while the Cardputer is connected and paired.

## Build

    pio run        # PlatformIO; the image is .pio/build/cardputer-adv/firmware.factory.bin

`host/` runs the same screens and network code on a computer against `switch/host/swmon-host` and saves screenshots.
The USB serial port (115200) accepts `state`, `shot`, `key …`, `type …` for automated tests.

GPL-2.0. Fonts are generated from DejaVu Sans; libraries: M5Cardputer, M5Unified, M5GFX, ArduinoJson (MIT).
