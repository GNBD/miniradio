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
| 1 | Radio, Tune, Audio, Display, Network, BT, Presets, Tools, System, Decode |
| 2 | Clock, Weather |

Short press opens a category (ease-out slide), long press returns to the radio
screen.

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
| Network | Wi-Fi > |
| Bluetooth | Bluetooth switch, Paired reset > |
| Presets | Store station, Favorites >, ATS list > |
| Tools | EiBi >, Splash >, About > |
| System | Battery, CPU, Time >, UTC offset, Unit, Power save |
| Decode | Decoder > |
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

## Decoder overlay

While a decoder is running, the area below the frequency card (meters and
ruler) becomes the decoder overlay; the frequency stays visible above it.

* `CW` / `RTTY`: mode, link state and GPIO, signal bar and the decoded text.
* `SSTV`: mode, state and a slow-scan image area filled from the received
  ADC envelope (`WAIT` until samples arrive).

Turning changes the GPIO, a short press cycles the mode, a long press exits.
Leaving returns straight to the 5x2 Settings grid.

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
| Files (tile) | `/flash` manager: list folders/files, `..`, run a `.lua`, new folder and rename through the 4x10 keypad, delete with a confirm sheet |
| Add-ons (tile) | Lua add-on list (`APP` / `ON-OFF` for background services) plus the `Unknown sources` and `Root` toggles |
| System ▸ Language | 5x2 flag picker: built-in English/Korean and any `/flash/lang/*.lua` pack |

Theme list is now `Light`, `Dark`, `White`, `Black`, `Green` only (stored values
1..5 keep their old meaning; anything else falls back to Light).

Menu icons are drawn with 3 overlaid passes (2 px strokes) and a per-category
accent colour, labels use the primary text colour.

Remote control (BLE / web) no longer switches screens: the current screen stays
and the main screen's status bar, five top chips and bottom strip refresh in
place.
