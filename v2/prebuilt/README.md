# miniradio v2 — prebuilt images

Every file here is built from this folder's sources with ESP-IDF v5.5.2
(`idf.py build`, target `esp32s3`). Nothing else is flashed: no eFuse,
Secure Boot or Flash Encryption settings are involved.

| File | Flash offset | Size (B) | SHA-256 |
|---|---|---|---|
| `miniradio-v2-merged.bin` | `0x0` (one-click) | 2,337,552 | `8135792551e03a15334a449655fa9999d24f159300fae5b44bfab68ca9288ca4` |
| `miniradio-v2.bin` | `0x10000` (app0 / ota_0) | 2,272,016 | `6694fa4c31e6b522055ac541d236e29cf2cf949b36ef84edac19d89ac059b85d` |
| `bootloader.bin` | `0x0` | 22,496 | `aded8edccb3bfc6b0657c0033e6562af16df40f37c22ada5138ee20b319ba555` |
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

* `/flash` LittleFS file manager (Settings ▸ Files): folders, `..`, `.txt` in a
  paged viewer, new folder / rename with the 4x10 keypad, delete with a confirm
  sheet, and `.lua` in a three-way sheet — **Run / Language pack / Back**
  (no install step).
* Lua 5.4.7 add-on engine: execution-only apps (`-- @name`, optional `-- @wifi`),
  started straight from Files, running in an exclusive mode (decoder, BLE,
  Wi-Fi and stream audio stopped; Wi-Fi only when `-- @wifi` is declared or
  `mr.wifi_on()` is called). The Lua heap, script buffer and the 24 KiB task
  stack all come from PSRAM, so entry never competes with Wi-Fi for internal
  RAM; nothing of the engine is resident while no add-on runs — about 350
  bytes of plain
  flags/queues in total. `Unknown sources` + `Root` live under
  Settings ▸ Add-ons ▸ Add-on Settings; three built-in examples
  (`signal.lua`, `morse.lua`, `waterfall.lua`) and a CRC trust list in
  `/flash/addons/.trust`. `mr.input_text()` opens the firmware's own 4x10
  QWERTY keypad (lower/upper, symbols, DEL, SPC, OK, hold = cancel).
* `/flash` console on USB-Serial/JTAG: `mrput`, `mrls`, `mrdel`, `mrscreen`.
* Language packs in `/flash/lang` (English default, Korean when selected) with
  a 5x2 flag picker and a 16x16 Hangul bitmap font; the boot progress line
  follows the `boot.loading` key. A `.lua` picked in Files can be installed as
  a pack (`Language pack`).
* Receive profile applied per mode on power-up: FM soft-mute attenuation
  16→12 dB, FM soft-mute SNR threshold 4→3 dB, AM/SSB soft-mute SNR threshold
  8→4 dB (old → new values logged as `rx fm FM_SM_ATTN 0x1302 ...`, and the
  FM stereo/mono blend thresholds are logged read-only).
* Decoder sources and screens are kept but their menu entry is hidden
  (`[미완성]` markers in `ui/ui_shell.c`).
* Wi-Fi: five-segment mode row (`OFF AP STA SAVED SCAN`), scanned and saved
  networks in the list area, 15 s background rescan in STA, automatic connect
  to a saved SSID, and a `SAVED` list with delete. Saved networks live in NVS.
* Weather: Open-Meteo current conditions, hourly strip, three-day page and an
  animated condition icon; last answer cached in `/flash/weather.json`. A
  failed request retries over `http://` and shows its reason on screen
  (`Wi-Fi off`, `tls/conn`, `http <code>`, `bad json`).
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
  (red/green link state), Wi-Fi signal bars in battery green (`UI_OK`), AFC
  badge on the frequency card (green lock, red pulling, `AFC No` when the mode
  has no AFC), and the volume slider overlay opened from the VOL tile.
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
  — kept in the sources, menu entry commented out
* card list Favorites / ATS list, card Splash / About pages
* the old app grid / MORE list and the old settings list are gone; every
  screen is reached from the 5x2 grid and returns to it
* 4x10 keypad with the `DEL / aA / !@# / SPC / OK` bar (v1 layout kept)

Details and screenshots: `../docs/ui.md`, `../docs/screenshots/`.
