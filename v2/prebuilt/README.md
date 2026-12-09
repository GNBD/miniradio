# miniradio v2 — prebuilt images

Every file here is built from this folder's sources with ESP-IDF v5.5.2
(`idf.py build`, target `esp32s3`). Nothing else is flashed: no eFuse,
Secure Boot or Flash Encryption settings are involved.

| File | Flash offset | Size (B) | SHA-256 |
|---|---|---|---|
| `miniradio-v2-merged.bin` | `0x0` (one-click) | 2,257,520 | `2d3e04683a3124025265d6d334c548a1af8ff98ed9c31bf04de897977d57af33` |
| `miniradio-v2.bin` | `0x10000` (app0 / ota_0) | 2,191,984 | `4a93393cf77bdeeee78a45be9d6edb1cf39ece43f4fa2ca26f4a2f3578c744e2` |
| `bootloader.bin` | `0x0` | 22,496 | `e9b7b5be5d0a4cbb05de651efb49883e29ec8420281b90e5799c98812cd1a65f` |
| `partition-table.bin` | `0x8000` | 3,072 | `b143c29658b58b6d8681876d40ee89a3914d88aacf7f263151a33c2051f7de1c` |

## Flashing

One file (bootloader + partition table + OTA data + app):

```
esptool.py --chip esp32s3 -p <port> -b 460800 write_flash 0x0 miniradio-v2-merged.bin
```

By offset (ATS-Mini boot manager keeps the app in `app0`):

```
esptool.py --chip esp32s3 -p <port> -b 460800 write_flash \
  0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 miniradio-v2.bin
```

16 MB flash, QIO, 80 MHz. Partition table (`../partitions.csv`):

```
nvs 0x9000 20K | otadata 0xE000 8K | app0 0x10000 3.5M | app1 0x390000 3.5M
ffat 0x710000 1.3M | recovery 0x860000 1.6M | littlefs 0xA00000 5.6M
rec_settings 0xF95000 32K | settings 0xF9D000 128K | coredump 0xFDF000 128K
```

## What is in this image

* `/flash` LittleFS file manager (Settings ▸ Files): folders, `..`, run `.lua`,
  open `.txt` in a paged viewer, new folder / rename with the 4x10 keypad,
  delete with a confirm sheet.
* Lua 5.4.7 add-on engine (Settings ▸ Add-ons): `-- @type app|background`,
  `@name`, `@interval`, up to four background services, `Unknown sources` +
  `Root` permissions, three built-in examples (`signal.lua`, `morse.lua`,
  `watch.lua`) and a CRC trust list in `/flash/addons/.trust`.
* `/flash` console on USB-Serial/JTAG: `mrput`, `mrls`, `mrdel`, `mrscreen`.
* Language packs in `/flash/lang` (English default, Korean when selected) with
  a 5x2 flag picker and a 16x16 Hangul bitmap font; the boot progress line
  follows the `boot.loading` key.
* Decoder: full-screen CW/RTTY text and SSTV image, a `Decode Settings` page
  (GPIO 11..14, mode, `Auto Wi-Fi Off`, auto-save) and `Save now`, which writes
  `/flash/decode/cw-*.txt`, `rtty-*.txt` or `sstv-*.png`.
* Wi-Fi: five-segment mode row (`OFF AP STA SAVED SCAN`), scanned and saved
  networks in the list area, 15 s background rescan in STA, automatic connect
  to a saved SSID, and a `SAVED` list with delete. Saved networks live in
  `/flash/wifi.txt`.
* Weather: Open-Meteo current conditions, hourly strip, three-day page and an
  animated condition icon; last answer cached in `/flash/weather.json`.
* Web UI: `/api/files` list/upload/download/delete, a `/files` page, and
  `/flash/web/index.html` (plus `/web/*` static files) replacing the built-in
  page when present.
* Settings: Back / Go to Radio on every category, round toggle switches,
  mode rows hidden when not applicable, eight themes (Light, Dark, White,
  Black, Green, Blue, Amber, Coral) and a theme step in the setup wizard.
* System ▸ About ▸ Status refreshes every second (SRAM, PSRAM, `/flash`,
  CPU, uptime, battery, Wi-Fi IP). ATS stores up to 99 stations. FM Hi-Cut
  (Off, 2/4/6/7/9/11 kHz) is in Audio.
* Main screen: symmetric Bluetooth rune in the tile and the status bar
  (red/green link state), AFC badge on the frequency card (green lock, red
  pulling, `AFC No` when the mode has no AFC), and the volume slider overlay
  opened from the VOL tile.
* Remote (BLE/web) changes no longer jump screens: values refresh in place.

## UI in this build

* main screen matching the cleaner card layout: top bar, five live tiles,
  hero card with STEREO/MONO, centred frequency + unit, RDS/EiBi line,
  RSSI/SNR meters, band dial ruler and the AGC/SM/AVC/SQ/de-emphasis strip
* short press on the main screen cycles the five tiles (encoder changes the
  focused value), long press opens Settings
* 5x2 page-turned category grid; card category pages with live values,
  switches and `>` sub pages; option sheet with an accent-coloured selection
* volume and brightness share one top horizontal level pill
* 11-frame ease-out menu slide (Display > Animations switches it off)
* decoder overlay under the frequency card (CW / RTTY text, SSTV image area)
* card list Favorites / ATS list, card Splash / About pages
* the old app grid / MORE list and the old settings list are gone; every
  screen is reached from the 5x2 grid and returns to it
* 4x10 keypad with the `DEL / aA / !@# / SPC / OK` bar (v1 layout kept)

Details and screenshots: `../docs/ui.md`, `../docs/screenshots/`.
