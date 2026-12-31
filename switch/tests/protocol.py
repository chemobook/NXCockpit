#!/usr/bin/env python3
"""Network tests: starts swmon built for a computer and talks to it over HTTP and WebSocket.

    python3 protocol.py ../host/swmon-host      # port 8765 must be free

The host build "presses" the pairing buttons by itself 5 s after it starts watching.
Two loopback addresses (127.0.0.1 and 127.0.0.2) play two devices; this needs Linux.
"""
import base64, http.client, json, os, socket, subprocess, sys, tempfile, time

ME, STRANGER = "127.0.0.1", "127.0.0.2"


def call(method, path, body=None, token=None, source=ME, origin=None):
    c = http.client.HTTPConnection("127.0.0.1", 8765, timeout=5, source_address=(source, 0))
    headers = {}
    if token:
        headers["Authorization"] = "Bearer " + token
    if origin:
        headers["Origin"] = origin
    if isinstance(body, dict):
        body = json.dumps(body)
    c.request(method, path, body, headers)
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, json.loads(data) if data else None


def start(source=ME, **kw):
    code, r = call("POST", "/api/v1/pair/start", {"client": "test"}, source=source, **kw)
    assert code == 200 and len(r["pair_id"]) == 32, (code, r)
    return r["pair_id"]


def status(pair_id, source=ME):
    return call("GET", "/api/v1/pair/status?id=" + pair_id, source=source)


def pairing():
    # a stranger asking at the same time: nobody is approved
    mine, theirs = start(), start(STRANGER)
    for pid, src in ((mine, ME), (theirs, STRANGER)):
        code, r = status(pid, src)
        assert code == 200 and r == {"state": "expired", "reason": "conflict"}, r
    time.sleep(6)
    assert "token" not in status(theirs, STRANGER)[1]
    # a web site in my own browser is another client too
    a, b = start(), start(origin="https://example.com")
    assert status(a)[1]["state"] == "expired" and status(b)[1]["state"] == "expired"
    print("  waiting for the overlapping requests to run out")
    time.sleep(61)
    pid = start()
    assert status(pid, STRANGER)[0] == 404, "another address must not read my request"
    for _ in range(20):
        code, r = status(pid)
        if r["state"] == "approved":
            return r["token"]
        time.sleep(0.5)
    raise AssertionError("not approved: %r" % r)


def bodies(token):
    path = "/api/v1/clock/override"
    for bad in ('{"cpu_mhz":1887garbage}', '{"cpu_mhz":"1887"}', '{"cpu_mhz":1887', 'x', '[1]'):
        code, r = call("POST", path, bad, token)
        assert code == 400 and r["error"] == "bad_request", (bad, code, r)
    for url, bad in (("/api/v1/power", '{"reboot":truegarbage}'), ("/api/v1/governor", '{"cpu":true,"gpu":1}'),
                     ("/api/v1/autostart", '{"x":{"enabled":true}}'), ("/api/v1/pair/start", "{oops")):
        code, r = call("POST", url, bad, token)
        assert code == 400, (url, bad, code, r)
    # what the clients really send still works
    assert call("POST", path, {"cpu_mhz": 1887}, token) == (200, {"ok": True})
    assert call("GET", "/api/v1/state")[1]["cpu"]["override_mhz"] == 1887
    assert call("POST", path, '{"cpu_mhz":0,"gpu_mhz":0,"ram_mhz":0}', token)[0] == 200
    assert call("POST", "/api/v1/snapshot", "", token)[0] == 200
    assert call("POST", path, {"cpu_mhz": 1887})[0] == 401


def live():
    s = socket.create_connection(("127.0.0.1", 8765), timeout=5)
    key = base64.b64encode(os.urandom(16)).decode()
    s.sendall(("GET /api/v1/live?hz=4 HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % key).encode())
    got = b""
    while b'"cpu"' not in got:
        chunk = s.recv(4096)
        assert chunk, got
        got += chunk
    assert got.startswith(b"HTTP/1.1 101")
    s.close()


def main():
    host = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory() as sd:  # the host build keeps its "SD card" in ./sdroot
        p = subprocess.Popen([host], cwd=sd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(50):
                try:
                    if call("GET", "/api/v1/info")[0] == 200:
                        break
                except OSError:
                    time.sleep(0.1)
            assert p.poll() is None, "swmon-host did not start (is port 8765 free?)"
            live()
            token = pairing()
            assert call("GET", "/api/v1/info", token=token)[1]["paired"]
            bodies(token)
        finally:
            p.kill()
            p.wait()
    print("all protocol checks passed")


if __name__ == "__main__":
    main()
