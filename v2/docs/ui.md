# miniradio v2 — UI

320x170 panel, encoder + one push button. Short press = enter, long press =
back. Everything on screen is a live value from the radio/board state; there
are no placeholder badges or decorative labels.

Screenshots: [`screenshots/`](screenshots/).

## Main screen

| Area | Content |
|---|---|
| top bar | clock, seek/error message, sleep timer, battery, Wi-Fi, BLE state |
| tile row | `BAND`, `MODE`, `BW`, `STEP`, `VOL` |
| hero card | `STEREO`/`MONO` badge (FM), preset number, mode pill, large frequency, RDS text (FM) or EiBi station name (AM/SSB/SW) |
| meters | RSSI (dBuV) and SNR (dB) bars, `Bottom bar` setting switches to the band map |
| strip | `AGC`, `SM`, `AVC`, `SQ`, de-emphasis |

Turning the encoder tunes; pressing it opens Settings; holding it opens the
quick popup.

## Settings (5x2 grid)

Twelve categories, ten per page, page dots at the bottom and `page/total` at
the top right:

| Page | Tiles |
|---|---|
| 1 | Radio, Tune, Audio, Display, Network, BT, Presets, Tools, System, Decode |
| 2 | Clock, Weather |

Short press opens a category (slide-in transition), long press returns to the
radio screen.

## Category pages

One card row per setting: icon, label, one-line subtitle, and on the right the
live value, a switch, or `>`. Four rows per page, page dots at the bottom.
Mode-specific rows disappear when they would be dead controls (BFO only in
SSB, AVC/SM/line filter only in AM, ATS/RDS only in FM).

| Category | Rows |
|---|---|
| Radio | Band, Mode, Step, Bandwidth, BFO (SSB), AGC |
| Tune | Seek, Scan, ATS (FM), ATS list > |
| Audio | Volume (slider), AGC, AVC (AM), Soft mute (AM), Line filter (AM), Squelch |
| Display | Brightness (slider), Auto brightness, Theme, Animations, Screen off, Bottom bar, Signal rate |
| Network | Wi-Fi >, Scan > |
| Bluetooth | Bluetooth switch, Paired reset > |
| Presets | Store station, Favorites >, ATS list > |
| Tools | EiBi >, Splash >, Quick menu >, About > |
| System | Battery, CPU, Time >, UTC offset, Unit, Power save |
| Decode | Decoder > |
| Clock / Weather | launch the app |

`>` rows open the matching screen (Wi-Fi access point list, time set,
favorites, EiBi, splash, quick menu, about, decoder, clock, weather). Their
long press returns one step, to the category.

Value rows open the option sheet for that setting; the slider rows open the
level overlay.

## Quick popup (3x2)

Six tiles from the quick action set (Volume, ATS list, Favorites, Screen off,
Seek, Scan, ATS run, RDS, Stereo, Band, Step, BW, Settings). Encoder moves,
short press runs, long press closes. The set itself is edited under
Tools > Quick menu.

## Sliders

Volume: rounded vertical bar on the right with speaker icon and value.
Brightness: rounded horizontal bar over the card area with sun icon and value.
Both change live while turning and close on press (or after the idle timeout).

## Animations

`Display > Animations` (stored in NVS, default on) switches the light
transitions: menu slide (3 frames), popup rise (3 frames) and the boot
transition from the splash to the main screen. Frames are drawn one per main
loop tick with a clip region, so encoder input is never held back; with the
switch off every screen is drawn in one pass.

## Boot

Wordmark fades in over three frames, then the progress line follows the real
boot stages (`STORAGE`, `BATTERY`, `RADIO`, `NETWORK`, `UI`), and the main
screen slides in. Holding the button during the splash still opens the
recovery menu.

## Keypad

Unchanged from v1: 4x10 rounded keys plus the `DEL / aA / !@# / SPC / OK` bar,
used for Wi-Fi passwords, splash text and the weather place.

## Off-screen work

`ui_shell.c` implements the grid, category pages, popup, sliders and the
animation engine on top of the v1 drawing helpers (`ui_core`, `ui_list`,
`ui_dx`). Radio, storage, Wi-Fi, BLE, RDS, EiBi, decode, splash and the web UI
are the v1 modules unchanged.
