# miniradio v2

ATS-Mini (ESP32-S3 N16R8 + SI4732) firmware: the working v1 radio stack with a
new card based UI.

* Sources: v1 `main/` and `components/` are the base, unchanged — AM/FM/LW/SW,
  SSB/BFO, RDS, EiBi, decode, BLE (NUS), Wi-Fi + web UI, weather, splash, quick
  config, battery, audio, LittleFS/Lua runtime.
* Ported decoder cores: ft8_lib (MIT) for FT8/FT4 and its LDPC(174,91) code,
  JS8 LDPC(174,87) tables, see `licenses/`.
* `/flash` file manager, Lua 5.4.7 execution-only add-ons started from Files
  (no install step, exclusive mode, nothing resident while idle), language packs
  + Hangul bitmap font, USB-Serial/JTAG `mrput` console (`docs/lua-api.md`).
* Decoders (`docs/decode.md`): CW, RTTY, PSK31 and Olivia text pages, SSTV
  image, and FT8 / FT4 / WSPR / JS8 message lists with a detail screen
  (grid, distance and bearing, save/delete) writing `.txt` / `.png` results to
  `/flash/decode/`. Sampling and DSP run in their own tasks with PSRAM fixed
  allocation. The menu entry is commented out (`[미완성]` markers in
  `main/ui/ui_shell.c`); the sources and screens stay in the tree.
* Wi-Fi screen with scanned/saved networks, 15 s background rescan, saved-SSID
  auto connect and a `SAVED` list; Open-Meteo weather app (current, hourly,
  three-day, animated icon, offline cache); web `/api/files` upload/download/
  delete and `/flash/web/index.html` override.
* Settings: Back / Go to Radio on every category, two pages of tiles (the
  second page holds Clock, Weather, Files and Add-ons), round toggle switches,
  mode-specific rows hidden, eight themes, live About status page, ATS up to
  99 stations, FM Hi-Cut.
* First-boot wizard: welcome, language (5x2 flag grid), time zone, Wi-Fi,
  frequency unit, theme, battery display (1/7 … 7/7). Picking a flag applies
  the language at once and moves on; the Language screen in Settings applies
  and returns to the menu with a short toast.
* Main screen: symmetric Bluetooth rune in the tile and status bar, Wi-Fi bars
  in battery green, AFC badge (green/red/`AFC No`) on the frequency card,
  volume slider overlay from the VOL tile.
* UI layer: card main screen, 5x2 category grid, card list category pages with
  sub pages, 3x2 quick popup, rounded level sliders, light non-blocking
  transitions (`Display > Animations`), v1 4x10 keypad.
* Hardware, radio and wireless settings are identical to v1 (SI4732 over I2C0,
  ST7789 8-bit 8080, EC11 on PCNT, battery ADC, Wi-Fi TX power table).

## Decoder tests

`v2/test/host` builds the same DSP sources for a PC and checks every mode with
synthetic WAV files created by the reference modulators:

```
test/host/build.sh && test/host/run
```

## Build

```
. /workspace/tools/idf-env.sh          # ESP-IDF v5.5.2, target esp32s3
# 빌드 번호(app_build_no)를 새로 찍는다: esp_app_desc 는 증분 빌드에서 캐시된다.
rm -f build/esp-idf/esp_app_format/CMakeFiles/__idf_esp_app_format.dir/esp_app_desc.c.obj
IDF_SKIP_CHECK_SUBMODULES=1 idf.py build
IDF_SKIP_CHECK_SUBMODULES=1 idf.py merge-bin
```

Output images are copied to `prebuilt/` (see its README for offsets, sizes and
SHA-256); `merge-bin` writes `build/merged-binary.bin`, which becomes
`prebuilt/miniradio-v2-merged.bin`.

## Layout

```
v2/
  CMakeLists.txt  sdkconfig.defaults  partitions.csv
  main/            v1 firmware sources + ui/ui_shell.c (new UI shell)
  components/      v1 drivers (si4732, display, encoder, audio, band, battery,
                   rds, storage, lua, lovyan_gfx) + display/fonts/kr16.bin
                   (16x16 Hangul bitmap font, NanumGothic OFL)
  docs/            ui.md, screenshots/
  prebuilt/        flashable images
```

## UI

See [docs/ui.md](docs/ui.md). Screenshots in [docs/screenshots](docs/screenshots)
are captures of the firmware's own LovyanGFX output, not mock-ups.

## Notes

* No eFuse, Secure Boot or Flash Encryption options are used.
* `sdkconfig.defaults` adds the BLE (NimBLE) block so a clean checkout builds
  the v1 BLE feature without a local `sdkconfig`.
