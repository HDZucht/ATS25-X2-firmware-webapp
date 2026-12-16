# CLAUDE.md — ATS25-X2 firmware + web app

What this is: firmware for the ATS25-X2 receiver (IU4ALH 5.3b + additions in `firmware/ATS25_haus/Haus.ino`) and a single-file web app (`webapp/ats25.html`) that talks to it over Web Serial or HTTP with one command set.

Rules for changes:
- Changes to the original sketch stay minimal and are marked `HAUS`; new code goes into `Haus.ino`.
- `ATS25_haus.ino` and `key.h` have CRLF line endings; edit them byte-exact.
- Arduino generates no prototypes for `Haus.ino` (raw strings, lambdas): forward-declare in the main sketch or at the top of `Haus.ino`. No struct parameters in `Haus.ino` functions.
- Remote commands act only when no menu is open on the radio (`hausMenuOpen()`), and tune through the original memory-recall path.
- A WLAN command must not cut the HTTP answer: network changes run 0.6 s later (`hausWifiPend`).
- Transmit power is set again on every connect (core 2.0.5 resets it); default 5 dBm keeps the CH340 on the bus.
- Version counts in the last digit (`HAUS_VERSION` in `ATS25_haus.ino`), also shown on the boot screen.
- Build only with `tools/build.sh` (pinned: esp32 core 2.0.5, SI4735 2.1.1, TFT_eSPI 2.3.70).
- The web app's EiBi converter must stay byte-identical to `tools/eibi2bin.py` (half kHz round to even).
