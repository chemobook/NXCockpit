# NXCockpit web

One file, `index.html`: live readings, temporary clocks, cheats and config backup for a console running `swmon`. No build step, no external requests. English and Russian. Protocol: `../PROTOCOL.md`.

## Use

Download `index.html`, open it from disk and enter `switchmon.local` or the console's IP address. To change anything, press Pair and confirm with the buttons shown, on the console.

It can also be served over HTTPS (for example GitHub Pages). Chrome and Edge then ask for permission to access the local network. Safari and Firefox may block the connection, so use the downloaded file there.

## Status

Opened from disk in Chrome against a real console (swmon 0.3.0): live readings, hardware and the cheat list work with the console's IP address. `switchmon.local` did not resolve in that Chrome. Not tested: pairing and changes from the browser, Safari, Firefox, the HTTPS copy.
