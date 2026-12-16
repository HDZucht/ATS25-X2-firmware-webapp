# Changelog

Each entry says what changed and why. The full decision log (in German, with measurements) is kept in the author's project notes; the reasons that matter for anyone building on this code are repeated in the source comments (`Why:`, `Pitfall:`, `Invariant:`).

## 5.3b.8 — 2026-12-16

- **Seek shown live over USB.** During a seek the SI4735 library (`seekStationProgress`) keeps `loop()` busy, so the push from 5.3b.7 only delivered the end result. The library calls the original display callback `SeekFreq()` on every step; it now also sends `@{"khz":…,"seek":true}` (at most every 100 ms, ~30 bytes). Measured: about 5 updates per second, one per seek step. Over WLAN the web server is blocked during a seek, so the app still shows only the result there.
- **Web app in English or German.** German stays the source in the code; `Tx('German text')` looks up the English version, hint paragraphs with markup are swapped as a whole, and the firmware's German messages are translated when shown (`radioMsg`). The firmware itself is unchanged in this respect (no extra flash space, no re-flash needed for the language).

## 5.3b.7 — 2026-12-16

- **Squelch remote (`Q 0-50`).** Same variable as the radio's SQUELCH button (RSSI threshold in dBµV, checked every 150 ms by the original). Pitfall in the original: when the squelch value changes, `loop()` also writes it into the display backlight PWM; the remote path sets `previousSquelch` too and so avoids that.
- **AGC / ATT remote (`AGC AN|AUS`, `ATT n|AUS`).** Three states as in the original (`AGCgain` 1 = AGC, 0 = off/full gain, 2 = fixed step). The SI4732 is set directly, because the original `checkAGC()` does nothing when switching from ATT to "AGC off".
- **Memory bank (`ML`, `MR`, `MS`, `MN`, `MD`).** Works on the original 75-slot `MemoBank` in EEPROM, so the web app and the radio's MEMO screen show the same list. Changes are refused while MEMO is open on the radio, otherwise an edit in progress there would overwrite them. Names are ASCII only.
- **Push over USB (`PUSH AN`).** Before, the app learned about knob turns only through its once-per-second status poll. The radio now checks every 100 ms and sends a short line (~150 bytes) on change. The full status (~700 bytes) would block `loop()` for ~60 ms at 115200 baud, because `Serial.print` waits until the bytes are out.
- **WLAN polling cadence.** The ESP32 web server keeps no connection open, so WLAN cannot push. The app polls every 250 ms for 3 s after a change, otherwise every 1 s, and every 3 s in a background tab. Permanent fast polling would mean permanent radio traffic, which disturbs shortwave reception and caused the USB drops described in the README.

## 5.3b.6 — 2026-12-16

First public release: WLAN setup and on/off, transmit power (default 5 dBm, re-applied on every connect), one command set over USB and HTTP, EiBi schedule on the radio with EIBI ▼/▲ buttons, PLUGIN button and plugin scripts, clock setting, uploads over USB and WLAN, firmware update over WLAN, single-file web app.

Hans-Dieter Zucht (@HDZucht) and Argus (33feb1a0) (Claude Opus 5.5) — code suggestion with Claude Code
