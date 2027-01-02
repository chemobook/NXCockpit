# NXCockpit

Monitoring and overclock control for a modded Nintendo Switch from another device on the same Wi-Fi.

**Website, downloads and guide: https://chemobook.github.io/NXCockpit/** (English, Русский, Español, Deutsch, Français, 中文)

**On the Switch: [download the ZIP](https://chemobook.github.io/NXCockpit/download/nxcockpit-switch.zip) and follow [these four steps](#install-on-the-switch).**

## Parts

NXCockpit is a program on the console plus clients that talk to it over a small [protocol](PROTOCOL.md).

| Part | What it is | State |
|---|---|---|
| [`switch/`](switch/) | **swmon**, a background program (sysmodule) on the Switch | version 0.8.4 |
| [`cardputer/`](cardputer/) | pocket remote on Cardputer ADV | version 0.6.1 |
| [`web/`](web/) | the same in a browser (English and Russian) | reading tested on a console (file from disk, Chrome); changes not tested |

## What the sysmodule does

- CPU, GPU and RAM clocks, load, voltages, temperatures, fan, battery, FPS (with SaltyNX installed) and the running game.
- Hardware details: speedo, iddq, memory type.
- Reads and writes Horizon OC game profiles, and sets temporary clocks that last until a restart.
- Saves a snapshot of working settings (`config.ini`, `hoc.kip`, `hekate_ipl.ini`) to the SD card.
- Since 0.4.4: controllers (player number, Bluetooth or USB, charge), power supply, network, render height and screen refresh rate, switches for forced USB 3.0 and autostart.
- Since 0.5.0: restarts or turns off the console from the remote.
- Since 0.6.0: [undervolt with safe rollback](#undervolt).

Cheat files for the running game are read by Atmosphère from `/atmosphere/contents/<Title ID>/cheats/<Build ID>.txt`.

### Past the lock screen

After a cold start the Switch waits on its lock screen even with Screen Lock off, and a docked console that gets no press sleeps and leaves the network. Since 0.6.3 swmon can press HOME for you (never A, which could start a game), through a virtual controller that exists only for those seconds. Since 0.8.4 it stops at once when you press a button, move a stick or touch the screen. It always does so after a restart asked over Wi-Fi and while an undervolt trial is under way. For every other start, turn on “Skip lock screen” in the Cardputer settings (`POST /api/v1/unlock {"enabled": true}`). Needs swmon autostart.

### Undervolt

The same clock at a lower voltage means less heat and power draw. You can set CPU UV levels, CPU and GPU minimum voltages, the GPU UV table and the GPU voltage offset, with sliders on the Cardputer (expert mode, key `U`) or on the Undervolt tab of the local page, which also explains them and how to check stability.

Horizon OC keeps these values in `hoc.kip`, so they apply after a restart. A change is therefore a one-boot trial:

1. **Try:** swmon writes the new values and remembers the old ones. One trial can only take a small step towards less voltage.
2. The console restarts and runs on the new values. As soon as swmon starts, it puts the old values back on the card.
3. If all is well, press **Keep**. After a freeze, crash or restart, turn the console on again: the old values are already in place.

If the console does not get as far as starting swmon, boot it from a hekate entry without `kip1` (Safe Mode in UltraNX) and swmon restores the values. As a last resort, copy the `atmosphere` and `config` folders from `/config/swmon/uv/restore/` to the root of the SD card on a computer. Needs swmon autostart.

Two buttons only move the sliders: to Horizon OC's own values, or to what the console had before NXCockpit. With an unknown Horizon OC version the program changes nothing.

### Memory

Since 0.7.0 (Mariko only): RAM clock ceiling, timings t1–t8, VDD2 and VDDQ, DVB, SoC maximum and HP mode, with the same one-boot trial (Cardputer key `M`, expert mode; Memory tab in the browser). Wrong memory settings can damage files, so have a backup. On a console only a trial of one memory voltage and its cancel were checked; clock and timing changes were not.

**Console details (swmon 0.8.2).** In the browser, **Details** in the top card shows serial numbers, addresses, factory and software data, memory card, built-in storage and controllers to a paired page only. The browser page speaks English, Russian, Spanish, German, French and Chinese.

## Requirements

- A Switch with Atmosphère and [Horizon OC](https://github.com/Horizon-OC/Horizon-OC). Writing profiles works only with Horizon OC API version 2; with any other version the program only reads.
- Tested on one console and one Cardputer ADV only: Switch OLED, firmware 23.5.0, Atmosphère 1.12.2, Horizon OC 2.6.1 (swmon 0.5.0, Cardputer firmware 0.3.3). Other models and versions were not tested. Sleep in the middle of a game and the Cardputer's own network were not tested separately.

> **Warning.** Overclocking can cause crashes, overheating and data loss. Use it at your own risk and back up your SD card and NAND.

## Install on the Switch

**[⬇ Download for Switch (ZIP)](https://chemobook.github.io/NXCockpit/download/nxcockpit-switch.zip)**

1. Download the ZIP on a computer and open it.
2. Insert the console's SD card into the computer (no card reader: in hekate open **Tools › USB Tools › SD Card**).
3. From the ZIP, copy the folder `0100000000005357` into `atmosphere/contents` on the card. Copy only this folder, do not replace the whole `atmosphere` folder.
4. Put the card back and turn the console on. swmon starts by itself.

Then flash the Cardputer, from [M5Burner](https://burner.m5stack.com/YVB6TG) (share code `YVB6TG`) or the [website](https://chemobook.github.io/NXCockpit/#cardputer), and connect it.

To remove it, delete `/atmosphere/contents/0100000000005357/` and, if you like, `/config/swmon/`. The log is `/config/swmon/log.txt`.

## Security

- Anyone on your network can read. Every change requires pairing, confirmed on the console itself (hold ZL+ZR and press −).
- The connection is plain HTTP without encryption. Do not use it on shared or unfamiliar networks.
- The button press on the console approves the **latest** pairing request, so pair only on a trusted network.
- Clocks are accepted only from the Horizon OC list (and the standard clock steps for profiles), with CPU and GPU no higher than the built-in limits. RAM has no separate limit.
- A copy is saved to `/config/swmon/backup/` before a profile is changed. Voltages are changed only through a trial (see above).

## Build

```sh
cd switch
docker run --rm -v "$PWD":/src -w /src devkitpro/devkita64 make   # -> swmon.nsp, install as exefs.nsp
```

Without a console:

```sh
make -C switch/host && (cd switch/host && ./swmon-host)   # the real network code with fake data
python3 switch/mock/swmon_mock.py                          # Python mock, no build
```

## Website

`docs/` is served by GitHub Pages and built from `site/` with `python3 site/build.py`. `site/screens/render.py` redraws the Cardputer screens with the firmware's own drawing code and real readings. [ESP Web Tools](https://github.com/esphome/esp-web-tools) 10.5.2 (Apache-2.0) is bundled in `docs/vendor/`.

## License

[GPL-2.0](LICENSE). `switch/third_party/hocclk/` is the service client from [Horizon-OC](https://github.com/Horizon-OC/Horizon-OC) (GPL-2.0, based on sys-clk), unmodified.

Not affiliated with or endorsed by Nintendo.
