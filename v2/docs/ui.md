# miniradio v2 — UI

320x170 panel, encoder + one push button. Short press cycles the top tiles on
the main screen (then goes back to tuning); long press opens Settings.
Everything on screen is a live value from the radio/board state; there are no
placeholder badges or decorative labels.

Screenshots: [`screenshots/`](screenshots/).

## Main screen

| Area | Content |
|---|---|
| top bar | clock, seek/error message, sleep timer, battery, Wi-Fi, BLE state |
| tile row | `BAND`, `MODE`, `BW`, `STEP`, `VOL` — five live tiles |
| hero card | `STEREO`/`MONO` badge (FM), preset number, mode pill, large centred frequency with its unit, and a 16 px RDS text line (FM) or EiBi station line (AM/SSB/SW) |
| meters | RSSI (dBuV) and SNR (dB) bars |
| dial ruler | band min/max labels, ticks and a needle at the current frequency |
| strip | `AGC`, `SM`, `AVC`, `SQ`, de-emphasis |

Turning the encoder tunes. A short press focuses the tiles in turn
(`BAND` → `MODE` → `BW` → `STEP` → `VOL` → tuning): the focused tile gets the
accent outline and the encoder then changes that value. A long press opens the
5x2 Settings grid.

The unit (`MHz`/`kHz`) sits at the frequency baseline and the RDS/EiBi line is
one full line below it, so the two never collide in any band or mode.

## Settings (5x2 grid)

Twelve categories, ten per page, page dots at the bottom and `page/total` at
the top right:

| Page | Tiles |
|---|---|
| 1 | Radio, Tune, Audio, Display, Network, BT, Presets, Tools, System, Clock |
| 2 | Weather, Files, Add-ons |

Short press opens a category (ease-out slide), long press returns to the radio
screen.

## Category pages

One card row per setting: icon, label, one-line subtitle, and on the right the
live value, a switch, or `>`. Four rows per page, page dots at the bottom. Every category starts with a
`Back` row and ends with `Go to Radio` (the Wi-Fi screen has no such rows).
Mode-specific rows disappear when they would be dead controls (BFO only in
SSB, AVC/SM/line filter only in AM, ATS/RDS only in FM).

| Category | Rows |
|---|---|
| Radio | Band, Mode, Step, Bandwidth, BFO (SSB), RDS (FM), AGC |
| Tune | Seek, Scan, ATS (FM), ATS list > |
| Audio | Volume (slider), AGC, AVC (AM), Soft mute (AM), Line filter (AM), Hi-Cut (FM), Squelch |
| Display | Brightness (slider), Auto brightness, Theme, Animations, Screen off, Bottom bar, Signal rate |
| Network | Wi-Fi > |
| Bluetooth | Bluetooth switch, Paired reset > |
| Presets | Store station, Favorites >, ATS list > |
| Tools | EiBi >, Splash >, About > |
| System | Battery, CPU, Time >, UTC offset, Unit, Language >, Power save |
| Clock / Weather | launch the app |

`>` rows open the matching screen (Wi-Fi access point list, time set,
favorites, EiBi, splash, about, decoder, clock, weather). Their long press
returns to the category.

Every row carries its own option id (`RM_*` for radio settings, `ST_*` for
system settings, `PG_*` for sub screens), so the label, the live value and the
screen it opens always belong to the same id.

Value rows open the option sheet for that setting; the slider rows open the
level pill.

## Option sheet

A rounded sheet over the category: 16 px title, page counter, and one card row
per option. The selected row is drawn in the accent colour with white text;
the applied value keeps a small dot. Slider options (BFO, squelch, sleep,
screen-off, brightness level) show a track with min/max labels instead.

## Sliders

Volume and brightness share one top horizontal pill that sits on the tile row
(the header and the frequency card stay visible): icon, label, track, knob and
the live value. Both change live while turning and close on press (or after
the idle timeout).

## Favorites / ATS list

Full-screen card lists: name, frequency/band/mode line, four cards per page,
the current row outlined in the accent colour. Short press tunes, long press
stores/deletes on Favorites, long press deletes on the ATS list, and the
`BACK` row returns to the radio.

## Decoder screen (menu entry hidden)

The decoder screens are built but their menu entry is commented out
(`[미완성]` in `main/ui/ui_shell.c`). What follows describes the screens as they
are in the sources.

A decoder takes the whole screen: one header line keeps the frequency with
the mode and GPIO, and everything below it is the decoder.

* `CW` / `RTTY`: signal bar and six lines of decoded text.
* `SSTV`: the received envelope drawn as a large image (`WAIT` until samples
  arrive).

Turning changes the GPIO, a short press cycles the mode, a long press exits.
Leaving returns straight to the 5x2 Settings grid. `Decode Settings` sets the
input GPIO (11..14), the mode, `Auto Wi-Fi Off` and auto-save. `Save now`
writes the current result to `/flash/decode/`: text as `.txt`, SSTV as `.png`
(built in the PSRAM buffer with a small PNG encoder). `Files` lists the folder
and opens `.txt` files in a paged viewer.

## Animations

`Display > Animations` (stored in NVS, default on) switches the transitions:
menu slide (11 frames, 14 ms per frame, ease-out) and the boot transition from
the splash to the main screen. Frames are drawn with a clip region, so encoder
input is never held back and any button/encoder event cancels the transition
on the next tick; with the switch off every screen is drawn in one pass.

## Boot

Wordmark fades in over three frames, then the progress line follows the real
boot stages (`STORAGE`, `BATTERY`, `RADIO`, `NETWORK`, `UI`), and the main
screen slides in. Holding the button during the splash still opens the
recovery menu.

## Keypad

Unchanged from v1: 4x10 rounded keys plus the `DEL / aA / !@# / SPC / OK` bar,
used for Wi-Fi passwords, splash text and the weather place.

## Off-screen work

`ui_shell.c` implements the grid, category pages, the option sheet, the
sliders and the animation engine on top of the v1 drawing helpers (`ui_core`,
`ui_list`, `ui_dx`). Radio, storage, Wi-Fi, BLE, RDS, EiBi, decode, splash and
the web UI are the v1 modules unchanged. The old app grid / MORE list and the
old settings list have been removed; every screen is reached from the 5x2
grid and every return path goes back into it.

## Step 3 additions

| Tile / row | What it does |
|---|---|
| Files (tile) | `/flash` manager: list folders/files, `..`, new folder and rename through the 4x10 keypad, delete with a confirm sheet. Tapping a `.lua` opens a three-way sheet — `Run` / `Language pack` / `Back` |
| Add-ons (tile) | Add-on Settings only: `Unknown sources` and `Root`. Add-ons are started from Files (§ `.lua` sheet) |
| System ▸ Language | 5x2 flag picker: built-in English/Korean and any `/flash/lang/*.lua` pack; picking one applies it, returns to the menu and shows the language name in a toast |

Theme list is `Light`, `Dark`, `White`, `Black`, `Green`, `Blue`, `Amber`,
`Coral` (stored values 1..5 keep their old meaning, the colour themes use
7..9; anything else falls back to Light). The first-boot setup wizard runs
seven steps (1/7 welcome, 2/7 language flag grid, 3/7 time zone, 4/7 Wi-Fi,
5/7 frequency unit, 6/7 theme, 7/7 battery display) and the settings grid has
two tile pages, the second one Weather, Files and Add-ons.

AFC state sits in the bottom-right corner of the frequency card: green dot
when the chip reports AFC locked, red while AFC is still pulling, and a small
`AFC No` badge for modes without AFC (AM/SSB). It reads the same
`rsq.afc_rail` value as the bottom status strip.

The status bar shows the same small symmetric Bluetooth rune as the menu tile
(red = not linked, green = linked) and uses the v1 clock size. `Wi-Fi` shows
five segments (`OFF AP STA SAVED SCAN`); in STA the scanned networks (plus
saved ones not in range) fill the list below, rescanning every 15 s while the
screen is open, and a saved SSID is connected automatically. `SAVED` lists the
networks in `/flash/wifi.txt` for connect/delete.

`Weather` uses Open-Meteo (no key): current temperature, feels-like, humidity
and wind, an animated condition icon (sun, cloud, rain, snow, thunder; static
when Animations is off), an hourly strip and a three-day page. The last good
answer is cached in `/flash/weather.json` and shown with a `CACHED` tag when
offline. The default place is Pohang (36.0704, 129.3348); press opens the
location keypad.

`System ▸ About ▸ Status` refreshes every second with SRAM, PSRAM, `/flash`,
CPU MHz, uptime, battery and the Wi-Fi IP. ATS keeps up to 99 stations.

Menu icons are drawn with 3 overlaid passes (2 px strokes) and a per-category
accent colour, labels use the primary text colour.

Remote control (BLE / web) no longer switches screens: the current screen stays
and the main screen's status bar, five top chips and bottom strip refresh in
place.

## Language flags, Decode tiles, hold ring

* Language screen flags are 24x16 pixel-art bitmaps: one character per pixel,
  mapped to an RGB565 colour and plotted 1:1 with no scaling or smoothing.
  `tools/gen-flags.py` regenerates `main/ui/ui_flags.h`.
* The decoder tile page (same 5x2 tile grid as the main menu, `CW`, `RTTY`,
  `FT4`, `FT8`, `SSTV`, `Decode Settings`) is not reachable from the menu; its
  sources and 24x24 dot-art icons (`tools/gen-dx-icons.py`,
  `main/ui/ui_dx_icons.h`) stay in the tree.
* Holding the encoder button shows the Back ring: a filled circle, a gold
  progress arc, a `<` chevron and a `BACK` label, drawn pixel by pixel with
  whole-number coordinates. The covered 52x52 area is saved before drawing and
  restored when the press ends short of a hold, so a click leaves the screen
  untouched. The hold fires at 450 ms.
* The Bluetooth rune (menu tile and status bar) is rasterised from one polygon
  by `tools/gen-bt-icon.py`.
