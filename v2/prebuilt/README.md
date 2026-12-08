# miniradio v2 — prebuilt images

Every file here is built from this folder's sources with ESP-IDF v5.5.2
(`idf.py build`, target `esp32s3`). Nothing else is flashed: no eFuse,
Secure Boot or Flash Encryption settings are involved.

| File | Flash offset | Size (B) | SHA-256 |
|---|---|---|---|
| `miniradio-v2-merged.bin` | `0x0` (one-click) | 1,821,760 | `2fed188a801808dbe9b77e8a0e45478202ef053985ccbf7f84f0a3782f02aec0` |
| `miniradio-v2.bin` | `0x10000` (app0 / ota_0) | 1,756,224 | `3bef3c9d51e9b22f9a70080ddcf0963405a2cfc213bb3c59f73889848a7beedd` |
| `bootloader.bin` | `0x0` | 22,496 | `6c2a858b21dee8860d54d6a98644923c8c2540ad0ad12277d888a3bfb930a64e` |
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

## What changed from v1

The hardware layer, radio stack and every add-on feature are the v1 sources
unchanged (`components/`, board/encoder/SI4732/audio paths, Wi-Fi TX power
settings, `partitions.csv`, `sdkconfig.defaults`). Only the UI layer is new:

* card main screen (5 status tiles, hero card with STEREO/MONO, RDS/EiBi line,
  RSSI/SNR meters, AGC/SM/AVC/SQ/de-emphasis strip)
* 5x2 page-turned category grid (10 tiles per page, page dots)
* card list category pages with live values, switches and `>` sub pages
* 3x2 quick popup
* rounded level sliders for volume and brightness
* light non-blocking transitions for menus, popup and boot, switchable under
  Display > Animations
* 4x10 keypad with the `DEL / aA / !@# / SPC / OK` bar (v1 layout kept)

Details and screenshots: `../docs/ui.md`, `../docs/screenshots/`.
