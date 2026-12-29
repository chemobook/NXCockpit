#!/usr/bin/env python3
"""swmon mock: answers like the Switch program, so the web page can be tested
without the console. Python 3.8+, standard library only.

    python3 swmon_mock.py            # http://127.0.0.1:8765
    python3 swmon_mock.py --lan      # listen on all interfaces + UDP beacon on 8766

Pairing: the button press on the Switch is simulated 5 seconds after /pair/start.
Protocol: ../../PROTOCOL.md
"""
import asyncio, base64, hashlib, json, math, os, random, secrets, socket, struct, sys, time
from urllib.parse import urlsplit, parse_qs

PORT = 8765
BEACON_PORT = 8766
LAN = "--lan" in sys.argv
HOST = "0.0.0.0" if LAN else "127.0.0.1"

FREQS = {
    "cpu_mhz": [612, 714, 816, 918, 1020, 1122, 1224, 1326, 1428, 1581, 1683, 1785, 1887, 1963, 2091, 2193, 2295, 2397, 2499, 2601],
    "gpu_mhz": [76, 153, 230, 307, 384, 460, 537, 614, 691, 768, 844, 921, 998, 1075, 1152, 1228, 1267],
    "ram_mhz": [1331, 1600, 1866, 2133, 2400, 2666, 2933, 3200],
}
LIMITS = {"battery": {"cpu_mhz": 2091, "gpu_mhz": 1075}, "dock": {"cpu_mhz": 2499, "gpu_mhz": 1267}}
MODES = ["handheld", "charging_usb", "charging_official", "docked"]

S = {
    "mode": "handheld",
    "app": "0100F2C0115B6000",
    "override": {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0},
    "profiles": {
        "global": {m: {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0} for m in MODES},
        "0100F2C0115B6000": {m: {"cpu_mhz": 1963 if m in ("handheld", "docked") else 0,
                                 "gpu_mhz": 1152 if m in ("handheld", "docked") else 0,
                                 "ram_mhz": 2400 if m in ("handheld", "docked") else 0} for m in MODES},
    },
    "tokens": {},      # token -> client name
    "pairs": {},       # pair_id -> {client, t, token}
    "live": set(),
    "snapshots": [],
}
T0 = time.time()


def wave(base, amp, period, phase=0.0, noise=0.0):
    t = time.time() - T0
    return base + amp * math.sin(2 * math.pi * t / period + phase) + random.uniform(-noise, noise)


def active_profile():
    p = S["profiles"].get(S["app"] or "", {}).get(S["mode"], {})
    g = S["profiles"]["global"][S["mode"]]
    out = {}
    for k, stock in (("cpu_mhz", 1020), ("gpu_mhz", 460 if S["mode"] != "docked" else 768), ("ram_mhz", 1600)):
        out[k] = S["override"][k] or p.get(k) or g.get(k) or stock
    return out


def state():
    f = active_profile()
    cpu_load = max(0, min(100, wave(55, 15, 23, noise=6)))
    gpu_load = max(0, min(100, wave(70, 12, 31, 1, noise=5)))
    soc = wave(58, 4, 90, noise=0.4) + (f["gpu_mhz"] - 900) / 120
    draw = 3.0 + f["cpu_mhz"] / 1000 * 1.2 + f["gpu_mhz"] / 1000 * 2.6 + random.uniform(-0.2, 0.2)
    charging = S["mode"] != "handheld"
    return {
        "t": int(time.time() * 1000),
        "mode": S["mode"],
        "app": {"tid": S["app"]} if S["app"] else None,
        "cpu": {"mhz": f["cpu_mhz"], "target_mhz": f["cpu_mhz"], "override_mhz": S["override"]["cpu_mhz"],
                "load_pct": round(cpu_load, 1), "mv": 620 + int((f["cpu_mhz"] - 612) * 0.24)},
        "gpu": {"mhz": f["gpu_mhz"], "target_mhz": f["gpu_mhz"], "override_mhz": S["override"]["gpu_mhz"],
                "load_pct": round(gpu_load, 1), "mv": 590 + int(f["gpu_mhz"] * 0.12)},
        "ram": {"mhz": f["ram_mhz"], "target_mhz": f["ram_mhz"], "override_mhz": S["override"]["ram_mhz"],
                "load_pct": round(max(0, wave(40, 10, 17, noise=4)), 1),
                "used_mb": int(wave(3170, 60, 60)), "total_mb": 3982, "vdd2_mv": 1175, "vddq_mv": 640},
        "soc_mv": 750,
        "temp": {"soc_c": round(soc, 1), "pcb_c": round(soc - 10, 1), "skin_c": round(soc - 20, 1),
                 "battery_c": 34.0, "cpu_c": round(soc - 0.4, 1), "gpu_c": round(soc + 0.3, 1), "dram_c": 48.0},
        "fan_pct": int(max(0, min(100, (soc - 40) * 2.2))),
        "power": {"now_mw": int(draw * 1000) * (1 if charging else -1),
                  "avg_mw": int((draw - 0.2) * 1000) * (1 if charging else -1),
                  "battery_pct": 82.4, "battery_mv": 4012},
        "fps": 30 if S["app"] else None,
        "hoc": {"profile": S["mode"], "reboot_required": False},
    }


INFO = {"swmon": "0.1.0-mock", "api": 1, "name": "Switch OLED (mock)", "model": "oled", "soc": "mariko",
        "fw": "23.5.0", "ams": "1.12.2",
        "hoc": {"running": True, "version": "2.6.1", "api": 2, "kip_loaded": True, "kip_version": 261}}
HW = {"speedo": {"cpu": 1600, "gpu": 1600, "soc": 1600}, "iddq": {"cpu": 400, "gpu": 500, "soc": 300},
      "dram": {"id": 24, "gb": 4}, "wafer": {"x": None, "y": None}}

CORS = ("Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Headers: Authorization, Content-Type\r\n"
        "Access-Control-Allow-Methods: GET, POST, PUT, DELETE, OPTIONS\r\n"
        "Access-Control-Allow-Private-Network: true\r\n")
REASON = {200: "OK", 204: "No Content", 400: "Bad Request", 401: "Unauthorized", 404: "Not Found",
          409: "Conflict", 503: "Service Unavailable"}


def resp(code, obj=None):
    body = b"" if obj is None else json.dumps(obj, ensure_ascii=False).encode()
    head = (f"HTTP/1.1 {code} {REASON.get(code, 'OK')}\r\n{CORS}"
            f"Content-Type: application/json; charset=utf-8\r\nContent-Length: {len(body)}\r\n"
            "Cache-Control: no-store\r\nConnection: close\r\n\r\n")
    return head.encode() + body


def err(code, e, msg):
    return resp(code, {"error": e, "msg": msg})


def check_freqs(body, mode):
    lim = LIMITS["dock" if mode == "docked" else "battery"]
    for k in ("cpu_mhz", "gpu_mhz", "ram_mhz"):
        v = body.get(k)
        if v is None or v == 0:
            continue
        if not isinstance(v, int) or v not in FREQS[k]:
            return err(409, "not_in_freq_list", f"{k}={v} is not in /api/v1/freqs")
        if k in lim and v > lim[k]:
            return err(409, "over_limit", f"{k}={v} is above {lim[k]} for {mode}")
    return None


def handle(method, path, q, headers, body):
    token = headers.get("authorization", "")[7:] if headers.get("authorization", "").startswith("Bearer ") else ""
    authed = token in S["tokens"]
    if method == "OPTIONS":
        return resp(204)
    if path == "/api/v1/info" and method == "GET":
        ip = socket.gethostbyname(socket.gethostname()) if LAN else "127.0.0.1"
        return resp(200, dict(INFO, ip=ip, paired=authed))
    if path == "/api/v1/hw":
        return resp(200, HW)
    if path == "/api/v1/state":
        return resp(200, state())
    if path == "/api/v1/freqs":
        return resp(200, FREQS)
    if path == "/api/v1/profiles" and method == "GET":
        tid = q.get("tid", ["global"])[0]
        return resp(200, {"tid": tid, "profiles": S["profiles"].get(tid, {m: {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0} for m in MODES})})
    if path == "/api/v1/pair/start" and method == "POST":
        pid = secrets.token_hex(3)
        S["pairs"][pid] = {"client": str(body.get("client", "unknown"))[:64], "t": time.time(), "token": None}
        print(f"[pair] {pid} from '{S['pairs'][pid]['client']}': simulating ZL+ZR+Minus in 5 s")
        return resp(200, {"pair_id": pid, "method": "buttons", "combo": "ZL+ZR+Minus", "expires_s": 60})
    if path == "/api/v1/pair/status":
        p = S["pairs"].get(q.get("id", [""])[0])
        if not p:
            return err(404, "not_found", "unknown pair_id")
        age = time.time() - p["t"]
        if age > 60:
            return resp(200, {"state": "expired"})
        if age < 5:
            return resp(200, {"state": "pending"})
        if not p["token"]:
            p["token"] = secrets.token_hex(16)
            S["tokens"][p["token"]] = p["client"]
        return resp(200, {"state": "approved", "token": p["token"]})
    # everything below changes the console
    if path in ("/api/v1/clock/override", "/api/v1/profiles", "/api/v1/snapshot", "/api/v1/pair/clients", "/api/v1/pair") \
            and method in ("POST", "PUT", "DELETE") or path == "/api/v1/pair/clients":
        if not authed:
            return err(401, "unauthorized", "pair first: POST /api/v1/pair/start")
    if path == "/api/v1/pair/clients":
        return resp(200, {"clients": [{"name": n, "self": t == token} for t, n in S["tokens"].items()]})
    if path == "/api/v1/pair" and method == "DELETE":
        S["tokens"].pop(token, None)
        return resp(200, {"ok": True})
    if path == "/api/v1/clock/override" and method == "POST":
        e = check_freqs(body, S["mode"])
        if e:
            return e
        for k in ("cpu_mhz", "gpu_mhz", "ram_mhz"):
            if k in body:
                S["override"][k] = int(body[k])
        return resp(200, {"ok": True})
    if path == "/api/v1/profiles" and method == "PUT":
        tid = q.get("tid", [""])[0]
        mode = body.get("mode")
        if mode not in MODES or not tid:
            return err(400, "bad_request", "need ?tid= and mode")
        e = check_freqs(body, mode)
        if e:
            return e
        prof = S["profiles"].setdefault(tid, {m: {"cpu_mhz": 0, "gpu_mhz": 0, "ram_mhz": 0} for m in MODES})
        for k in ("cpu_mhz", "gpu_mhz", "ram_mhz"):
            if k in body:
                prof[mode][k] = int(body[k])
        return resp(200, {"ok": True, "backup": f"/config/swmon/backup/profile-{tid}-{time.strftime('%Y%m%d-%H%M%S')}.json"})
    if path == "/api/v1/snapshot":
        if method == "POST":
            p = "/config/swmon/golden/" + time.strftime("%Y%m%d-%H%M%S")
            S["snapshots"].append(p)
            return resp(200, {"ok": True, "path": p})
        return resp(200, {"snapshots": S["snapshots"]})
    return err(404, "not_found", path)


# ---- WebSocket (RFC 6455, server side, text frames only)
def ws_frame(text):
    data = text.encode()
    n = len(data)
    if n < 126:
        hdr = struct.pack("!BB", 0x81, n)
    elif n < 65536:
        hdr = struct.pack("!BBH", 0x81, 126, n)
    else:
        hdr = struct.pack("!BBQ", 0x81, 127, n)
    return hdr + data


async def ws_read(reader):
    b1, b2 = await reader.readexactly(2)
    op, masked, n = b1 & 0x0F, b2 & 0x80, b2 & 0x7F
    if n == 126:
        n = struct.unpack("!H", await reader.readexactly(2))[0]
    elif n == 127:
        n = struct.unpack("!Q", await reader.readexactly(8))[0]
    mask = await reader.readexactly(4) if masked else b"\0\0\0\0"
    data = bytes(c ^ mask[i % 4] for i, c in enumerate(await reader.readexactly(n)))
    return op, data


async def ws_session(reader, writer, q):
    hz = min(4.0, max(0.2, float(q.get("hz", ["1"])[0])))
    S["live"].add(writer)
    print(f"[live] client connected, {len(S['live'])} total, {hz} Hz")

    async def rx():
        nonlocal hz
        while True:
            op, data = await ws_read(reader)
            if op == 0x8:
                return
            if op == 0x9:
                writer.write(struct.pack("!BB", 0x8A, len(data)) + data)
            if op == 0x1:
                try:
                    hz = min(4.0, max(0.2, float(json.loads(data).get("hz", hz))))
                except Exception:
                    pass

    rt = asyncio.ensure_future(rx())
    try:
        while not rt.done():
            writer.write(ws_frame(json.dumps(state(), ensure_ascii=False)))
            await writer.drain()
            await asyncio.sleep(1 / hz)
    except (ConnectionError, asyncio.IncompleteReadError):
        pass
    finally:
        rt.cancel()
        S["live"].discard(writer)
        print(f"[live] client left, {len(S['live'])} total")


async def client(reader, writer):
    try:
        head = await asyncio.wait_for(reader.readuntil(b"\r\n\r\n"), 10)
        lines = head.decode("latin-1").split("\r\n")
        method, target, _ = lines[0].split(" ", 2)
        headers = {}
        for l in lines[1:]:
            if ":" in l:
                k, v = l.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        u = urlsplit(target)
        q = parse_qs(u.query)
        if u.path == "/api/v1/live" and headers.get("upgrade", "").lower() == "websocket":
            if len(S["live"]) >= 4:
                writer.write(err(503, "busy", "4 live clients already"))
                return
            key = headers.get("sec-websocket-key", "")
            acc = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
            writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          f"Sec-WebSocket-Accept: {acc}\r\n\r\n").encode())
            await ws_session(reader, writer, q)
            return
        n = int(headers.get("content-length", "0") or 0)
        raw = await reader.readexactly(n) if n else b""
        try:
            body = json.loads(raw) if raw else {}
            if not isinstance(body, dict):
                raise ValueError
        except ValueError:
            writer.write(err(400, "bad_request", "body must be a JSON object"))
            return
        out = handle(method, u.path, q, headers, body)
        print(f"{method} {target} -> {out.split(b' ', 2)[1].decode()}")
        writer.write(out)
    except (asyncio.TimeoutError, asyncio.IncompleteReadError, ConnectionError, ValueError):
        pass
    finally:
        try:
            await writer.drain()
            writer.close()
        except Exception:
            pass


async def beacon():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    msg = json.dumps({"swmon": 1, "port": PORT, "name": INFO["name"]}).encode()
    while True:
        try:
            s.sendto(msg, ("255.255.255.255", BEACON_PORT))
        except OSError:
            pass
        await asyncio.sleep(2)


async def main():
    srv = await asyncio.start_server(client, HOST, PORT)
    print(f"swmon mock on http://{'<this computer IP>' if LAN else '127.0.0.1'}:{PORT}  (Ctrl+C to stop)")
    print("try: curl http://127.0.0.1:8765/api/v1/state")
    if LAN:
        asyncio.ensure_future(beacon())
    async with srv:
        await srv.serve_forever()


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except KeyboardInterrupt:
        pass
