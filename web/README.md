# NXCockpit web

One file, `index.html`: live readings, temporary clocks, cheats and config backup for a console running `swmon`. No build step, no external requests. English and Russian. Protocol: `../PROTOCOL.md`.

## Use

Download `index.html`, open it from disk and enter `switchmon.local` or the console's IP address. To change anything, press Pair and confirm with the buttons shown, on the console.

It can also be served over HTTPS (for example GitHub Pages). Chrome and Edge then ask for permission to access the local network. Safari and Firefox may block the connection, so use the downloaded file there.

## Status

Tested only against the `swmon` simulator on a computer, served from `localhost`. Not tested on a real console, from an HTTPS host or from disk.
