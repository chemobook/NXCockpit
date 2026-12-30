# NXCockpit for Cardputer ADV

Pocket remote for [swmon](../switch/): live clocks, load, temperatures, fan and power, manual clocks,
Horizon OC game profiles and Atmosphère cheats. English and Russian. Version 0.6.1.

## Simple and expert mode

`V` (or Settings › Mode) switches between them; the choice is remembered. A new install starts in simple mode.

- **Simple**: bars running from green to red. Overview: CPU, graphics and memory load in percent with the CPU and GPU temperature, chip temperature, fan. CPU, GPU and RAM pages: load, voltage with a green line at about the factory voltage (Mariko; the name turns red above 1120 mV CPU / 825 mV GPU) (RAM: how much is in use instead), a bottom strip with the governor and the clock that `-` `+` change, speed (where the clock stands between the lowest and highest allowed here; above the factory clock of this mode it reads "Overclock +56%", and a manual clock is named in amber) and heat. Sensors: temperatures as bars, the highest CPU and GPU ones below.
- **Expert**: clocks in MHz, voltages, targets; the overview cards carry the CPU and GPU temperature; Sensors shows now and maximum.

In both modes `↓` on the CPU, GPU and RAM pages opens the clock graph (dashed line = target), then load and temperature. `R` on those pages and on Sensors starts the maximum again.

## Memory page

Expert mode, key `M` (swmon 0.7.0, Mariko). The RAM clock ceiling, timings t1–t8 and voltages; keys and the safe trial are the same as on the undervolt page.

## Undervolt page

Expert mode, key `U` (swmon 0.6.0). Sliders for CPU UV levels, CPU and GPU minimum voltages, the GPU table and offset. `;` `.` choose, `-` `+` change, `Enter` tries (asks first, then offers to restart the console), `X` puts the sliders back. The two rows under the sliders load Horizon OC's own values or the ones the console had before. A trial lasts one boot: after checking, open the page again and press `K` to keep it; a restart or freeze returns the old values. See the [main README](../README.md#undervolt).

## Gamepads and System pages

Need swmon 0.4.0; restart and power off need 0.5.0. Gamepads: player number, Bluetooth or USB, battery in steps of 25% (approximate, especially on third-party pads) and charging. System: first FPS, the game's render height (needs SaltyNX) and screen rate; below them USB 2.0 / 3.0, restart and turn off the console (both ask first); below that whether swmon starts together with the console, the charger and the network. The console cannot measure watts, dock temperature or gamepad signal.

Cheats show the running game's name above its list (from a built-in list of title ids, `tools/mknames.py`; an unknown game shows its id). Temperature and power share the Sensors page. The top bar shows the Cardputer battery on the left (averaged, steps of 5; a bolt only while it is plugged into a computer, the board cannot see a wall charger) and the console battery on the right.

## Install

The easiest way is M5Burner: open [NXCockpit on M5Burner](https://burner.m5stack.com/YVB6TG) (share code `YVB6TG`). Or flash by hand:

Write `release/nxcockpit-cardputer-adv-0.6.1.bin` at address **0x0** (chip ESP32-S3):

    esptool --chip esp32s3 write-flash 0x0 nxcockpit-cardputer-adv-0.6.1.bin

The full image resets the settings and the pairing. To keep them when updating, write only the part from offset 0x10000 of the image at address 0x10000.

Download mode: power switch OFF, hold **G0**, plug in the USB cable, release G0. After writing, switch the power on again.

## First start

1. Choose the language (`1` English, `2` Русский).
2. `1` home Wi-Fi (2.4 GHz): pick the network and type the password. `2` Cardputer network: join the Switch to the shown network (not tested on a console yet).
3. Start swmon on the Switch (ovlSysmodules). The Cardputer looks for its beacon, then asks for `switchmon.local`, then checks port 8765 across the local network (up to half a minute). You can also type the address: Settings › Switch address.
4. To change anything, pair once: Settings (`S`) › Pairing, then on the Switch hold **ZL+ZR** and press **−** (DualSense through Mission Control: L2+R2 and Create). Until then the Cardputer only shows data.

## Keys

| Key | Action |
|---|---|
| `,` `/` | previous / next page |
| `;` `.` | up / down (graphs on data pages) |
| `1`–`9`, `0` | jump to a page: overview, CPU, GPU, RAM, system, sensors, profile, cheats, gamepads, settings |
| `;` `.` then `Enter` | System page: choose and press a button (USB mode, restart, turn off, start with the Switch) |
| `-` `+` then `Enter` | choose and apply a temporary clock (CPU, GPU, RAM pages) |
| `W` / `X` | save the clock to the game profile / remove manual clocks |
| `G` | Horizon OC governor on/off until reboot (CPU, GPU pages; swmon 0.3.0) |
| `V` | simple / expert mode |
| `U` | undervolt (expert mode) |
| `M` | memory (expert mode) |
| `R` | reset the highest temperatures (sensors, CPU, GPU, RAM pages) |
| `[` `]` `P` | graph time span / pause |
| `S`, `` ` `` | settings, back |
| `H` | help |
| G0 button | brightness |

The console has no sensor for its total consumption: the power figure is what flows into or out of the battery, so it equals the console draw only in handheld mode without a charger.

While the Horizon OC governor is on, a CPU or GPU clock is only its ceiling; press `G` to switch the governor off until reboot.

Manual clocks are removed automatically when the SoC reaches 80 °C while the Cardputer is connected and paired; a red notice says so. The CPU, GPU and RAM pages show the temperature next to the clock (the CPU and GPU sensors normally read some degrees above the SoC one); it turns amber, then red, as it rises. On the overview a manual clock is marked in amber.

## Build

    pio run        # PlatformIO; the image is .pio/build/cardputer-adv/firmware.factory.bin

`host/` runs the same screens and network code on a computer against `switch/host/swmon-host` and saves screenshots.
The USB serial port (115200) accepts `state`, `shot`, `key …`, `type …` for automated tests.

GPL-2.0. Fonts are generated from DejaVu Sans; libraries: M5Cardputer, M5Unified, M5GFX, ArduinoJson (MIT).
