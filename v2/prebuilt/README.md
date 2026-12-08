# miniradio v2 — prebuilt images

Every file here is built from this folder's sources with ESP-IDF v5.5.2
(`idf.py build`, target `esp32s3`). Nothing else is flashed: no eFuse,
Secure Boot or Flash Encryption settings are involved.

| File | Flash offset | Size (B) | SHA-256 |
|---|---|---|---|
| `miniradio-v2-merged.bin` | `0x0` (one-click) | 1,816,512 | `4cd60fea20c788d6bfdff3514da373a81636039a1b22d2241995c6ba04505c6a` |
| `miniradio-v2.bin` | `0x10000` (app0 / ota_0) | 1,750,976 | `c8f2626be3aac7a1e2e6e21c18c3e09f0d3f31915b5389ad3064ecfe8336eee6` |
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

## UI in this build

* main screen matching the cleaner card layout: top bar, five live tiles,
  hero card with STEREO/MONO, centred frequency + unit, RDS/EiBi line,
  RSSI/SNR meters, band dial ruler and the AGC/SM/AVC/SQ/de-emphasis strip
* short press on the main screen cycles the five tiles (encoder changes the
  focused value), long press opens Settings
* 5x2 page-turned category grid; card category pages with live values,
  switches and `>` sub pages; option sheet with an accent-coloured selection
* volume and brightness share one top horizontal level pill
* 12-frame ease-out menu slide (Display > Animations switches it off)
* decoder overlay under the frequency card (CW / RTTY text, SSTV image area)
* card list Favorites / ATS list, card Splash / About pages
* the old app grid / MORE list and the old settings list are gone; every
  screen is reached from the 5x2 grid and returns to it
* 4x10 keypad with the `DEL / aA / !@# / SPC / OK` bar (v1 layout kept)

Details and screenshots: `../docs/ui.md`, `../docs/screenshots/`.
