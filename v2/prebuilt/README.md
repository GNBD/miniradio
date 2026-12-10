# miniradio v2 — prebuilt images

Every file here is built from this folder's sources with ESP-IDF v5.5.2
(`idf.py build`, target `esp32s3`). Nothing else is flashed: no eFuse,
Secure Boot or Flash Encryption settings are involved.

| File | Flash offset | Size (B) | SHA-256 |
|---|---|---|---|
| `miniradio-v2-merged.bin` | `0x0` (one-click) | 2,338,352 | `5cfa8bdb75bbb0da7a935064a4735001ffc95789b402a51b93314e183d5aecf5` |
| `miniradio-v2.bin` | `0x10000` (app0 / ota_0) | 2,272,816 | `db95c4dab17525d592806b605d8276f74f89dbb99af2f307e4ade0686b0f0f31` |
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
  `mr.wifi_on()` is called). The Lua heap and script buffer come from PSRAM;
  the 12 KiB task stack (10 KiB when internal RAM is tight) stays in internal
  RAM, because this build has `CONFIG_SPI_FLASH_AUTO_SUSPEND` off and a task
  whose stack lives in PSRAM panics as soon as it reads SPI flash
  (LittleFS, NVS, Wi-Fi). Entry waits 50 ms after BLE/Wi-Fi are stopped so the
  internal RAM is back before the task is created; the script is read once and
  handed to the task, which reads no flash itself. Nothing of the engine is
  resident while no add-on runs — about 350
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
* Receive profile applied per mode on power-up: FM soft-mute SNR threshold
  4→3 dB, AM/SSB soft-mute SNR threshold 8→4 dB (old → new values logged as
  `rx fm FM_SM_ATTN 0x1302 ...`, and the FM stereo/mono blend thresholds are
  logged read-only). FM soft-mute depth is no longer fixed: Audio ▸ Soft mute
  adjusts it (0–31 dB, default 16 dB, saved in NVS under `fmsm`).
* Radio ▸ De-emphasis (FM 50us / 75us) is a toggle in the radio menu; Audio ▸
  Soft mute is shared by FM and AM/SSB (AM/SSB keeps its own 0–63 dB value).
  Display ▸ Bottom bar is hidden from the menu (the main-screen signal panel
  still renders as before).
* Decoder sources and screens are kept but their menu entry is hidden
  (`[미완성]` markers in `ui/ui_shell.c`).
* Wi-Fi: five-segment mode row (`OFF AP STA SAVED SCAN`), scanned and saved
  networks in the list area, 15 s background rescan in STA, automatic connect
  to a saved SSID, and a `SAVED` list with delete. Saved networks live in NVS.
  RX buffers are back to 6 static / 16 dynamic with a 6 packet BA window and
  `TCP_OOSEQ_MAX_PBUFS=4`, so web pages keep answering in AP and STA mode.
* Weather: Open-Meteo current conditions, hourly strip, three-day page and an
  animated condition icon; last answer cached in `/flash/weather.json`. A
  failed request retries over `http://` and shows its reason on screen
  (`Wi-Fi off`, `tls/conn`, `http <code>`, `bad json`).
* Web UI: `/api/files` list/upload/download/delete, a `/files` page, and
  `/flash/web/index.html` (plus `/web/*` static files) replacing the built-in
  page when present. The server keeps an 8 KB stack and waits 10 s for recv/send.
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
* Bottom strip `SM` pill follows the mode's soft-mute value (FM uses the 0–31 dB
  FM value, AM/SSB the 0–63 dB one), and the top bar `SAVE` mark appears again
  whenever the firmware actually writes NVS.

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
