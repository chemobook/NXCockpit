# swmon protocol v1

swmon is a small background program (sysmodule) on the Switch. It reads the console through Horizon OC (`hoc:clk` service) and serves the data over the local network to clients: a web page and a Cardputer ADV remote. Both use this same protocol.

Status: version 1. The Switch program is `switch/` in this repository; `switch/mock/` and `switch/host/` answer the same protocol on a computer. The values in the examples are made up.

## 1. Finding the console

| Way | Who uses it | Details |
|---|---|---|
| `http://switchmon.local:8765` | browser | swmon answers mDNS for `switchmon.local`. macOS and Windows 10+ resolve it. |
| IP typed by hand | browser, fallback | `http://192.168.x.x:8765`. The page remembers the last address in `localStorage`. |
| UDP beacon, port 8766 | Cardputer | Every 2 s swmon broadcasts `{"swmon":1,"port":8765,"name":"Switch OLED","ip":"192.168.1.50"}`. |

The page should try in this order: saved address, `switchmon.local`, then ask the user. Check with `GET /api/v1/info` and a timeout of about 2 s.

## 2. General rules

- Port **8765**, plain HTTP and WebSocket on the same port. No HTTPS (the page is opened from disk, `file://`).
- All answers are JSON, UTF-8.
- CORS: every answer has `Access-Control-Allow-Origin: *`, `Access-Control-Allow-Headers: Authorization, Content-Type`, `Access-Control-Allow-Methods: GET, POST, PUT, DELETE, OPTIONS`, `Access-Control-Allow-Private-Network: true`. `OPTIONS` returns 204.
- A request body, when there is one, is a single JSON object. Broken JSON, repeated keys or a value of the wrong type are refused with `bad_request`.
- Errors: HTTP status + `{"error":"code","msg":"text"}`. Codes: `bad_request`, `unauthorized`, `not_found`, `hoc_unavailable`, `over_limit`, `not_in_freq_list`, `busy`, `internal`.
- Units are always written in the field name: `_mhz`, `_mv`, `_c` (°C, 1 decimal), `_mw`, `_pct` (0–100, 1 decimal).
- Reading needs no token, except `/api/v1/device` (serial numbers). **Anything that changes the console needs a token** (section 4).
- A value swmon cannot read is `null`, never 0.

## 3. Reading

### GET /api/v1/info
```json
{
  "swmon": "0.2.0", "api": 1,
  "name": "Switch OLED", "model": "oled", "soc": "mariko",
  "fw": "23.5.0", "ams": "1.12.2",
  "hoc": {"running": true, "version": "2.6.1", "api": 2, "kip_loaded": true, "kip_version": 261},
  "ip": "192.168.1.50",
  "paired": false
}
```
`model`: `v1`, `v2`, `lite`, `oled`. `soc`: `erista`, `mariko`. `paired` is true when the request carried a valid token. When Horizon OC is missing, `hoc.running` is false and section 5 answers `hoc_unavailable`.

### GET /api/v1/hw
```json
{
  "speedo": {"cpu": 1600, "gpu": 1600, "soc": 1600},
  "iddq": {"cpu": 400, "gpu": 500, "soc": 300},
  "dram": {"id": 24, "gb": 4},
  "wafer": {"x": 1, "y": 1}
}
```
`dram.id` is the Switch DRAM ID; a client can turn it into a module name (24 = Samsung AA-MGCL).

### GET /api/v1/device (since 0.8.0, token required)
Serial numbers, addresses and card identity. Read when asked for, not part of `state`.
```json
{"sections":[
  {"id":"console","rows":{"serial":"XTW00000000001","serial_system":"XAW00000000000","model":"OLED, HEG-001 (Aula)","wifi_mac":"00:00:5E:00:53:01","system":"emummc"}},
  {"id":"sd","rows":{"total_b":"255000000000","free_b":"64000000000","maker":"Samsung","serial":"00000001"}},
  {"id":"pad","player":0,"type":"pro","rows":{"serial":"XCW00000000001","bt_mac":"00:00:5E:00:53:03"}}
]}
```
- Sections: `console`, `battery`, `factory` (calibration data: named fields only, never keys or certificates), `software` (hekate, emuMMC folder, programs started with the console, error reports), `sd`, `emmc`, `pad` (one per controller). All values are strings; a value the system does not give is left out.
- With `cal0blank` the system reports `XAW00000000000` (`serial_system`). `serial` is then taken from the file name of Atmosphere's copy of the calibration data in `/atmosphere/automatic_backups/` (the running console holds its own copy open; another copy counts only if its Wi-Fi address matches). `factory` is read from the calibration partition, named fields only, never written.

### GET /api/v1/state
One snapshot. The same object is pushed over WebSocket (below).
```json
{
  "t": 1734900000123,
  "mode": "handheld",
  "app": {"tid": "0100F2C0115B6000"},
  "cpu": {"mhz": 1785, "target_mhz": 1785, "override_mhz": 0, "load_pct": 57.0, "mv": 890},
  "gpu": {"mhz": 921, "target_mhz": 921, "override_mhz": 0, "load_pct": 72.0, "mv": 705},
  "ram": {"mhz": 2400, "target_mhz": 2400, "override_mhz": 0, "load_pct": 41.0,
          "used_mb": 3170, "total_mb": 3982, "vdd2_mv": 1175, "vddq_mv": 640},
  "soc_mv": 750,
  "temp": {"soc_c": 61.2, "pcb_c": 50.1, "skin_c": 41.0, "battery_c": 34.0, "cpu_c": 60.8, "gpu_c": 61.5, "dram_c": 48.0},
  "fan_pct": 51,
  "power": {"now_mw": -7200, "avg_mw": -6900, "battery_pct": 82.4, "battery_mv": 4012},
  "fps": 30,
  "hoc": {"profile": "handheld", "reboot_required": false}
}
```
- `mode`: `handheld`, `charging_usb`, `charging_official`, `docked` (Horizon OC profile names).
- `app` is `null` on the home menu. The page maps `tid` to a game name with `games.tsv` or its own catalog.
- `power.now_mw` is negative when the battery is discharging (as Horizon OC reports it). Battery draw in watts for the "8.6 W" limit = `-now_mw / 1000`. It is read from the battery fuel gauge (current into or out of the battery), so on a charger or in the dock it is the charging flow, not the consumption of the console.
- `fps` is `null` when SaltyNX is not installed.

### WebSocket /api/v1/live
`ws://switchmon.local:8765/api/v1/live?hz=1`

- After connecting, swmon sends the `state` object every 1/hz seconds. `hz` from 0.2 to 4, default 1.
- Text frames only, one JSON object per frame. The page does not need to send anything. A text frame `{"hz":2}` changes the rate.
- Up to 4 live clients at once; the 5th gets HTTP 503 `busy`.
- swmon reads Horizon OC once per tick for all clients together, so a second client adds no load on the console.
- The page should reconnect after 3 s if the socket closes.

### GET /api/v1/profiles?tid=0100F2C0115B6000
Horizon OC frequency profile for one game. `tid=global` for the global profile.
```json
{
  "tid": "0100F2C0115B6000",
  "profiles": {
    "handheld":          {"cpu_mhz": 1963, "gpu_mhz": 1152, "ram_mhz": 2400},
    "charging_usb":      {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0},
    "charging_official": {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0},
    "docked":            {"cpu_mhz": 1963, "gpu_mhz": 1152, "ram_mhz": 2400}
  }
}
```
0 means "not set, use the next profile in priority".

### GET /api/v1/cheats (since 0.2.0, no token)
Atmosphere cheats of the running game, read from dmnt:cht.
```json
{"tid":"0100F2C0115B6000","bid":"9B4E43650501A4D4","version":null,
 "cheats":[{"id":0,"name":"Master code","enabled":true,"master":true},
           {"id":1,"name":"Docked 1080p","enabled":false,"master":false}]}
```
- No game running: `{"tid":null,"cheats":[]}`.
- Game running but dmnt is not attached (no cheat file for this build id): `{"tid":"…","bid":null,"version":null,"cheats":[]}`. swmon never force-attaches dmnt.
- `master:true` (Atmosphere slot 0, `{…}` in the file) is always on and cannot be switched.
- `version` is always null for now.
- dmnt:cht missing or failing: 503 `cht_unavailable`.
- The page asks on game change, after each switch and every 10 s while open. Nothing in the WebSocket.

### GET /api/v1/freqs
Frequencies Horizon OC accepts on this console: `{"cpu_mhz":[...], "gpu_mhz":[...], "ram_mhz":[...]}`. The page should offer only these values.

`governor` (swmon 0.3.0+) is `{"cpu":true,"gpu":true}`: whether the Horizon OC governor is on right now, or `null` if unknown. While it is on, a CPU/GPU clock from a profile or an override is only the ceiling; the governor picks the real clock from the load.

Since 0.4.0 `state` also has:
- `pads`: `[{"player":1,"type":"pro","conn":"bluetooth","battery":3,"charging":false}]`. `player` 0 is the console's own handheld controls. `type`: `pro`, `handheld`, `joycons`, `joy_left`, `joy_right`, `other`. `conn`: `bluetooth`, `usb`, `rail`, `unknown`. `battery` is 0-4 or null and only approximate on third-party pads.
- `charger`: `none`, `enough`, `low`, `unsupported` or null: what the power supply can deliver. The console does not measure watts or dock temperature.
- `net`: `{"type":"wifi","wifi_bars":2}` or `{"type":"ethernet"}`; bars 0-3.
- `display`: `{"render_height":720,"refresh_hz":60}`, each may be null (render height needs SaltyNX).
- `usb30`: `{"running":false,"saved":false}`: forced USB 3.0 now and as written in `system_settings.ini`.

- `uv_trial` (since 0.6.0): `"armed"` (written, waiting for a restart), `"running"` (trial voltages in use, not kept yet) or null.
- `autostart`: whether swmon starts with the console (its own `flags/boot2.flag`), or null.

## 4. Pairing

The page can only read until it is paired. Pairing is confirmed **with buttons on the Switch itself**, so a stranger on the same Wi-Fi cannot change the overclock.

1. `POST /api/v1/pair/start` with `{"client":"Web page · Chrome · laptop"}`
   → `{"pair_id":"a1b2c3d4e5f60718293a4b5c6d7e8f90","combo":"ZL+ZR+Minus","expires_s":60}`
2. The page shows: "Hold ZL + ZR on the Switch and press −".
3. The page polls `GET /api/v1/pair/status?id=<pair_id>` once a second
   → `{"state":"pending"}` … `{"state":"approved","token":"<32 hex>"}`, or `"expired"`.
4. The page stores the token in `localStorage` and sends it in every changing request: `Authorization: Bearer <token>`. For WebSocket a token is not needed.
5. `GET /api/v1/pair/clients` (token) lists paired clients; `DELETE /api/v1/pair` (token) forgets the calling client.

Tokens are stored on the SD card in `/config/swmon/clients.tsv`, at most 8. A new pairing over the limit removes the oldest.

The buttons cannot say which request they confirm, so (since 0.8.3):

- only the address that sent `pair/start` can read its status and token; others get 404;
- asking again from the same address and web origin replaces that client's waiting request;
- if requests from different clients wait at the same time, none of them can be approved: their status answers `{"state":"expired","reason":"conflict"}`. Wait a minute and pair again. Another device on the network can therefore stop a pairing, but cannot get the token that was meant for you.

Traffic is plain HTTP: somebody able to intercept the local network can still read a token. Pair and use NXCockpit on a network you trust.

The Cardputer can show a 4-digit code instead of a button combo later; the protocol leaves room for `"method":"code"` in the `pair/start` answer.

## 5. Changing (token required)

### POST /api/v1/clock/override
Temporary frequency, applies at once, gone after reboot or `0`.
```json
{"cpu_mhz": 1887, "gpu_mhz": 0, "ram_mhz": 0}
```
Only the fields given are changed. `0` removes the override. Answer: `{"ok":true}` + the new `state` 1 s later over WebSocket.

### POST /api/v1/governor (since 0.3.0)
`{"cpu":false}`, `{"gpu":true}` or `{"reset":true}`. A temporary switch like a clock override: the profiles are not written and a reboot drops it. `reset` returns both to what the profiles say. Answer `{"ok":true}`.

### POST /api/v1/usb30 (since 0.4.0)
`{"enabled":false}`. Writes `usb30_force_enabled` to `/atmosphere/config/system_settings.ini`, keeping a copy of the old file in `/config/swmon/backup/`. Takes effect after a reboot.

### POST /api/v1/power (since 0.5.0)
`{"reboot":true}` restarts the console, `{"reboot":false}` turns it off, the same orderly way as the power menu. The answer is sent first; the shutdown starts about a second later. Unsaved game progress is lost, so clients ask before sending it. Older swmon answers 404.

### POST /api/v1/unlock (since 0.6.3, token)

`{"enabled": true}`: after every start of the console swmon presses HOME (a virtual controller) until the
lock screen is gone; stops if a game is running, and (since 0.8.4) as soon as a person uses a button, a stick or the touch screen. Off by default; `GET /api/v1/state` reports it as `unlock`.
Whatever the switch says, the same happens once after `POST /api/v1/power {"reboot": true}` and while an
undervolt trial is under way.

### POST /api/v1/autostart (since 0.4.0)
`{"enabled":true}`. Creates or removes `/atmosphere/contents/0100000000005357/flags/boot2.flag`, nothing else. Takes effect at the next boot. If the console does not boot, hold Volume+ and Volume− while Atmosphère starts (maintenance mode: no autostart) or remove that folder from the card.

### PUT /api/v1/profiles?tid=0100F2C0115B6000
Change one mode of a game profile. Written by Horizon OC itself, so its own config file stays consistent.
```json
{"mode": "handheld", "cpu_mhz": 1963, "gpu_mhz": 1075, "ram_mhz": 2400}
```
Answer: `{"ok":true,"backup":"/config/swmon/backup/profile-0100F2C0115B6000-20261222-213000.json"}`.

### Safety checks (both commands)
swmon refuses with HTTP 409:
- `not_in_freq_list`, if the value is not in `/api/v1/freqs`;
- `over_limit`, if it is above the built-in safety limit for this mode. Mariko: battery CPU 2091, GPU 1075; dock CPU 2499, GPU 1267. Erista: battery CPU 1785, GPU 614; dock CPU 2091, GPU 998. Lite on battery: CPU 1963, GPU 998.

Before every profile change swmon saves the old profile to `/config/swmon/backup/`.

### PUT /api/v1/cheats/<id> (since 0.2.0)
Body `{"enabled":true|false}` → 200 `{"ok":true,"id":1,"enabled":true}`. If the cheat is already in that state nothing is done (dmnt only flips). Unknown id or no game → 404 `not_found`; master cheat → 409 `master_cheat`; dmnt failing → 503 `cht_unavailable`; bad body → 400. The change lasts until the game closes; Atmosphere then saves it to `toggles.txt` if cheat saving is on.
`POST /api/v1/cheats/reload` is not implemented (404): reloading needs a force close of the cheat process.

### POST /api/v1/snapshot
Copies `/config/horizon-oc/config.ini`, `/atmosphere/kips/hoc.kip` and `/bootloader/hekate_ipl.ini` into `/config/swmon/golden/<date-time>/`. Answer: `{"ok":true,"path":"/config/swmon/golden/20261222-213000"}`. `GET /api/v1/snapshot` lists saved snapshots.

## 6. Undervolt (since 0.6.0)

Voltages live in Horizon OC's `hoc.kip` and apply at the next boot. A bad value can stop the console from starting, so a change is always a **one-boot trial**:

1. `try` writes the new values and records the old ones. Nothing changes until the console is restarted.
2. At that boot the new values are loaded, and swmon **puts the old values back on the card as soon as it starts**.
3. The new values run until the next restart. `keep` writes them for good. A hang, a crash, a held power button or a plain restart brings the old values back with no action.

If the console hangs before swmon starts: boot without the kip (a hekate entry with no `kip1=` line, for example "Safe Mode"), and swmon puts the old values back. Or copy the `atmosphere` and `config` folders from `/config/swmon/uv/restore/` to the root of the SD card on a computer.

`try` needs swmon autostart (it is what restores), a `hoc.kip` of layout 7 or 8 whose crc32 matches Horizon OC's ini, and the kip in use. swmon changes only the undervolt words of the kip and the same keys of the ini.

### GET /api/v1/uv (no token)
```json
{"supported":true,"reason":null,"soc":"mariko","ram_max_mhz":2500,
 "params":[{"key":"cpu_uv_low","value":0,"min":0,"max":8,"step":1,"max_step":1,"risk":1,"def":0,"orig":0}],
 "trial":{"state":"running","changes":[{"key":"cpu_uv_low","from":0,"to":1}]},
 "last":null}
```
- `value` is what the card has now: during a running trial that is the old value, and the trial value is in `changes`.
- `risk`: 1 if a bigger number means less voltage, -1 if a smaller one does. `max_step`: how far one trial may go toward less voltage; going back toward more voltage is not limited.
- `def` (since 0.6.1): the value Horizon OC ships with. `orig`: the value the card had before swmon first offered to change it, kept in `/config/swmon/uv/original.ini`. `try` accepts both in one go, however far they are.
- Mariko keys: `cpu_uv_low`, `cpu_uv_high` (levels), `cpu_vmin_low`, `cpu_vmin_high` (mV), `gpu_table` (0 none, 1 SLT, 2 HiOPT, 3 HiOPT -15 mV, 4 High UV), `gpu_offset` (mV, signed: negative lowers), `gpu_vmin` (mV). Erista: `cpu_uv`, `cpu_vmin`, `gpu_table` (0-2), `gpu_offset`, `gpu_vmin`.
- `reason` when `supported` is false: `no_kip`, `unknown_version` (kip older than 260 or newer than 300), `kip_mismatch`, `need_autostart`, `kip_not_loaded`, `unknown_soc`.
- `last`: how the previous trial ended (`kept`, `reverted`, `cancelled`, `not_loaded`, `failed`) with its changes, or null.

### POST /api/v1/uv/try, /keep, /cancel (token)
- `try` takes the keys to change, for example `{"cpu_uv_low":1,"gpu_offset":0}` → `{"ok":true,"reboot_required":true}`. Restart with `POST /api/v1/power`. Errors (409): `over_limit`, `step_too_big`, `trial_running`, or one of the reasons above.
- `keep`: only while `running`; writes the trial values for good.
- `cancel`: drops the trial. While `running` the card already has the old values; restart to stop using the trial ones.

### Memory (since 0.7.0, Mariko only)
The same trial for the RAM settings: `GET /api/v1/uv` also returns `ram`, a list like `params`, and `try` takes its keys. One trial at a time, voltages or memory: a mix of both, or a try while the other kind waits for a restart, gives `one_at_a_time`.
- Keys: `ram_mhz` (ceiling in kHz), `t1`..`t8` (timing steps, 0 = stock, bigger = tighter), `vdd2`, `vddq` (µV), `dvb`, `soc_vmax` (mV, 0 = auto), `ram_hp` (0/1).
- `values`: when present, the only values allowed. `rec`: the usual timings of this memory chip. `def`, `orig` and `rec` are accepted in one go.
- `risk` 0: `max_step` applies in both directions.
- Wrong memory settings can damage files on the SD card or the console; the trial restores the settings, not the files.

## 7. Reserved for later versions
- `/api/v1/game/values`, `/api/v1/game/cheats`: game screens (hearts, rupees) through `dmnt:cht`.
- `/api/v1/saves`: save backup.

## 8. Load on the console
One `hoc:clk` call and one memory query per tick (1 per second by default), one buffer of ~1 KB per client. When nobody is connected, swmon reads nothing and only answers mDNS and sends the beacon.
