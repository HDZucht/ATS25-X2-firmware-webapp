---
title: ATS25-X2 firmware + web app
version: 5.3b.8
license: GPL-3.0
status: 5.3b.8 runs on the author's ATS25-X2 since 2026-12-16
---

# ATS25-X2 firmware + web app

Firmware for the **ATS25-X2** world-band receiver (ESP32-WROOM-32, SI4732, 2.8″ ILI9341 touch screen) and a **web app** that controls the radio over **USB or WLAN**. The firmware is the well-known IU4ALH **5.3b** (PE0MGB lineage) with these additions:

- **WLAN that does not block start-up.** The radio stores one network and connects in the background. If it finds no network for 20 s, it opens the setup network `ATS25-Setup` (page `192.168.4.1`). WLAN can be switched on and off, and the setting survives a restart.
- **One command set for USB and WLAN.** The same text lines work over USB (115200 baud) and over `http://ats25.local/api/cmd?c=…`.
- **EiBi schedule on the radio.** The 8,800-entry broadcast schedule from eibispace.de is stored in the radio's flash. In AM/SSB, a cyan line shows the station currently on air on the tuned frequency.
- **Two re-purposed buttons on the second screen.** LIGHT becomes **EIBI ▼** and INFO becomes **EIBI ▲**; each jumps to the next frequency with a scheduled broadcast now. RETRO becomes **PLUGIN**.
- **Plugins.** Small command macros stored on the radio (EiBi tour, sleep timer, favourites, slow band scan). The PLUGIN button starts and stops the active one.
- **Squelch, AGC and attenuator remote.** Squelch threshold (RSSI, 0–50 dBµV), AGC on/off and a fixed attenuation step (1–37, FM 1–26), the same settings as the radio's own buttons.
- **Memory bank access.** The radio's 75 memory slots (frequency, band, mode, 21-character name) can be listed, recalled, stored, renamed and deleted from the web app; they are the same slots as MEMO on the radio.
- **Live state over USB.** With `PUSH AN` the radio sends a short `@{…}` line within 100 ms whenever frequency, mode, volume, squelch, AGC/ATT or the EiBi line change, so turning the knob shows up in the app at once. During a seek the radio reports each step as well.
- **Clock without network.** The web app sets the radio clock from the browser on connect.
- **Firmware update over WLAN.** Upload a new `.bin` at `http://ats25.local/update` or from the web app.

## Firmware and web app belong together

The web app and this firmware depend on each other:

- **The web app needs this firmware.** It talks to the radio through the command set in `Haus.ino` (USB lines or `/api/cmd`). The stock IU4ALH 5.3b firmware has no such interface: it reads nothing on the serial port, and it uses WLAN only to fetch the time by NTP from a hard-coded network, without a web server. With the stock firmware the app connects to the port but gets no answer ("radio does not answer with a status").
- **The firmware's remote features need the web app** (or the documented commands in a terminal, `curl`, or your own client). On the radio itself the firmware works on its own like 5.3b, plus the EIBI ▼/▲ and PLUGIN buttons.
- **Versions:** the app works from firmware 5.3b.2 on; squelch, AGC/ATT, memory bank and live updates need 5.3b.7, the live seek 5.3b.8. Use the web app from the same tag as the firmware.
- **Without a radio** the app still works as an EiBi viewer: load the CSV, pick date and time, filter, look at the timelines. Only tuning by click needs the radio.

## Web app

`webapp/ats25.html` is a single file, in **English or German** (selector top right; `#en`/`#de` in the URL; otherwise the browser language). Open it in **Chrome or Edge** by double-click (file://). Web Serial needs Chrome/Edge and a secure context, and a local file counts as one. Safari has no Web Serial.

- **Connect** over USB (choose port and baud rate) or WLAN (`ats25.local` or the IP). After a short USB drop the app reconnects by itself.
- **Control:** frequency, steps, mode, volume, **squelch**, **AGC** and **ATT** with step slider, **EiBi ▼/▲**, **Scan ▼/▲** (the radio's seek). Over USB the display follows the radio within ~100 ms (push), also during a seek (frequency shown in orange); over WLAN the app polls every 250 ms while something changes, otherwise once per second.
- **Memory:** list box of all 75 slots; recall (double-click), store the current frequency with a name (suggested from the EiBi line), rename, delete. Names are converted to ASCII (ä → ae), which the radio's font shows reliably.
- **Station list with time tool:** pick date and UTC time, filter by band, ±100 kHz or text. Each row has a 24-hour timeline; a click tunes the radio.
- **EiBi update:** load `sked-b26.csv` (or the current season) from eibispace.de. The app converts it into the radio's binary format (byte-identical to `tools/eibi2bin.py`) and uploads it over WLAN or USB (≈ 46 s over USB).
- **Plugins:** list, edit, templates, save, delete, assign to the PLUGIN button, start, stop.
- **WLAN:** scan, SSID and password, forget network, on/off, transmit power.
- **Maintenance:** firmware upload over WLAN, put the web app itself on the radio (then `http://ats25.local/app` works on a phone, WLAN only).

## Commands

USB lines at 115200 baud, or `GET /api/cmd?c=<line>`. Every answer is one line: JSON, `OK …` or `ERR …`. All other lines on USB are log output.

| Command | Meaning |
|---|---|
| `S` | status (JSON: frequency, mode, band, volume, RSSI/SNR, UTC, EiBi, WLAN, battery, uptime) |
| `F 9420` · `F 101.7` | tune (kHz, or MHz with decimal point) |
| `M AM\|LSB\|USB\|FM` · `V 0-63` · `D ±n` | mode · volume · steps |
| `N +` · `N -` | next frequency with a scheduled EiBi broadcast now (without clock: next listed frequency) |
| `SK +` · `SK -` | seek up/down, like the radio's `>> UP`/`<< DN` (not in SSB) |
| `Q 0-50` | squelch threshold in dBµV RSSI, 0 = open |
| `AGC AN\|AUS` · `ATT 1-37\|AUS` | AGC on/off (off = full gain) · fixed attenuation step (FM up to 26); `ATT AUS` returns to AGC |
| `ML` · `MR n` · `MS n [name]` · `MN n name` · `MD n` | memory bank, slots 1–75: list · recall · store current frequency · rename · delete |
| `PUSH AN\|AUS` | USB only: send `@{…}` with the short state on every change (off after restart) |
| `T <unix seconds UTC>` | set clock |
| `E <kHz> [<to kHz>]` | EiBi entries for a frequency range |
| `PL` · `PG n` · `PS n\|line;line` · `PD n` · `PA n` · `PR [n]` · `PX` | plugins: list · get · save · delete · assign to button · run · stop |
| `UP eibi\|app <bytes>` | upload over USB in 1024-byte blocks, each acknowledged with `OK <total>` |
| `WLAN <ssid>\|<password>` · `WLAN AN` · `WLAN AUS` · `WLAN VERGESSEN` · `WLAN TX <dBm>` · `WS` | WLAN: set network · on · off (persists) · forget · transmit power · scan |
| `?` | list of commands |

## Plugins

A plugin is a text file `/plug/<name>.txt` on the radio, one step per line: any command above plus `WAIT <ms>`, `LOOP`, `BEEP`, `STOP`, `# comment`. If a menu is open on the radio, the plugin waits. Example (EiBi tour):

```
# play every station on air above the current frequency for 8 s
N +
WAIT 8000
LOOP
```

## WLAN and USB on the ATS25-X2: measured

With WLAN at the ESP32 default transmit power, the radio's CH340 USB chip dropped off the USB bus about once per minute, in groups every 6 s. This happened on two Macs, with two cables and through two different hubs, while a mouse on the same hub stayed connected and the radio itself kept running. With WLAN off there were no drops. Transmit power sweep (≈ 3 min each): 19.5 dBm and 11 dBm → drops, **5 dBm and 2 dBm → none**, WLAN still connected (−63 dBm). Our reading: the ESP32's transmit current peaks pull down the supply of the CH340.

Two pitfalls in the ESP32 Arduino core 2.0.5: the transmit power is reset to maximum when the station connects, so the firmware sets it again on `STA_CONNECTED` and `GOT_IP`. And calling `WiFi.mode(WIFI_OFF)` before WLAN was ever started made a later start fail; the firmware therefore leaves WLAN untouched when it boots with WLAN off. The default transmit power is **5 dBm** (`WLAN TX` changes it; `wtxist` in the status shows the value in the radio).

## Build and flash

```bash
tools/build.sh            # installs esp32 core 2.0.5, PU2CLR SI4735 2.1.1, TFT_eSPI 2.3.70 (pinned), builds into ./build
```

- **Update from this firmware:** `curl -F update=@build/ATS25_haus.ino.bin http://ats25.local/update`, or use the web app.
- **First install from the stock firmware:** back up the whole flash first (`esptool.py -b 460800 read_flash 0 0x400000 backup.bin`). Then write the app (`esptool.py -b 460800 write_flash 0x10000 build/ATS25_haus.ino.bin`). The partition table must be the Arduino default (app0/app1 0x140000 each, spiffs 0x170000 at 0x290000); on the author's radio the stock 5.3b used exactly that. Load the EiBi list afterwards from the web app.
- **Flashing over USB after WLAN updates:** a WLAN update writes to `app1` and marks it in `otadata`. Writing `0x10000` with esptool then changes `app0`, but the radio keeps booting `app1`. Erase `otadata` after writing: `esptool.py erase_region 0xe000 0x2000` (the radio then boots `app0`).
- At 921600 baud reading the flash broke off on the author's radio, so use 460800.

The firmware changes to the original are marked `HAUS` in `ATS25_haus.ino` (20 places). Everything new is in `Haus.ino`. Source comments and the firmware's own messages are in German; the web app translates the known messages.

## Files

| Path | Content |
|---|---|
| `firmware/ATS25_haus/` | sketch: original 5.3b + `Haus.ino` |
| `firmware/tft_espi_setup/` | the TFT_eSPI 2.3.70 setup for the ILI9341 (copied into the library by `build.sh`) |
| `webapp/ats25.html` | web app |
| `tools/eibi2bin.py` | EiBi CSV → `eibi.bin`, optional upload over WLAN |
| `tools/build.sh` | build with pinned versions |
| `CHANGELOG.md` | versions with the reasons behind each change |

## Licence and credits

GPL-3.0 (see `LICENSE`), because the firmware contains GPL-3 code (Ben Buxton's rotary encoder handler), which makes the combined work GPL-3 when distributed. The upstream packages state no licence of their own; ka9cql publishes his fork of the same lineage under GPL-3.0 as well. Lineage and third-party parts: see `CREDITS.md`. The SSB patch (`patch_full.h`, `patch_init.h`) is not covered by this licence; see the note in `CREDITS.md`.

No warranty. Flashing can make a radio unusable until it is restored from the backup.

---
Hans-Dieter Zucht (@HDZucht) and Argus (33feb1a0) (Claude Opus 5.5) — code suggestion with Claude Code
