# Credits and third-party parts

## Firmware lineage

| Version | Author | Source |
|---|---|---|
| up to 3.5 | Gert Baak, PE0MGB | github.com/pe0mgb/SI4735-Radio-ESP32-Touchscreen-Arduino |
| 3.2.3 | sprite buttons by Jim Yasuda | (in 5.3b) |
| 4.0 | full redesign by Bernard Binns | (in 5.3b) |
| 5.2a | full RDS services, IU4ALH Antonino | github.com/IU4ALH/IU4ALH |
| 5.3a | date and time via WLAN, Emphi Erte | github.com/IU4ALH/IU4ALH |
| 5.3b (2022-09-17) | squelch, Lyle Hancock Sr. | github.com/IU4ALH/IU4ALH (`SI4735_2.8_TFT_WIFI_V.5.3b.zip`) |
| 5.3b.1 – 5.3b.6 (2026-12) | WLAN without blocking, web app, EiBi, plugins, USB/WLAN command set | this repository |

The radio library is **PU2CLR SI4735** by Ricardo Lima Caratti (github.com/pu2clr/SI4735), installed by `tools/build.sh`, not copied here.

## Files from other authors in `firmware/ATS25_haus/`

| File | Origin | Licence / note |
|---|---|---|
| `Rotary.cpp`, `Rotary.h` | Ben Buxton, 2011 | GNU GPL v3 (stated in the file) |
| `patch_full.h`, `patch_init.h` | SSB patch for the SI4735, made available by Vadim Afonkin; distributed with the PU2CLR examples | not part of this licence; the PU2CLR author does not encourage commercial use. Non-commercial use only. |
| `DSEG7_Classic_Mini_Regular_34.h` | DSEG font by Keshikan, converted with oleddisplay.squix.ch | SIL Open Font License 1.1 |
| `Tahoma_10x12_ru.h`, `Tahoma_15x16_ru.h` | bitmap fonts generated with MikroElektronika GLCD Font Creator | as distributed with the 5.3b package |
| `Button.h`, `logo.h` | button and logo bitmaps from the 5.3b package | as distributed with the 5.3b package |
| `ATS25_haus.ino`, `key.h`, `Preset.h`, `Memory.h`, `TFT_Colors.h` | 5.3b, changed lines marked `HAUS` | GPL-3.0 as a whole (see README) |

## `firmware/tft_espi_setup/`

`Setup1_ILI9341.h` and `User_Setup_Select.h` come from TFT_eSPI 2.3.70 by Bodmer as shipped in the 5.3b package. Licence: `TFT_eSPI-license.txt` (FreeBSD and MIT parts).

## Data

The EiBi schedule (eibispace.de, Eike Bierwirth) is not included. The web app and `tools/eibi2bin.py` load the current season's CSV from the user.

## Our parts

`firmware/ATS25_haus/Haus.ino`, `webapp/ats25.html`, `tools/eibi2bin.py` and `tools/build.sh` were written in December 2026 by Hans-Dieter Zucht and Argus (Claude Opus 5.5, Anthropic) and are released under GPL-3.0 with the rest.
