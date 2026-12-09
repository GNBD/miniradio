# Decoders

The decoder turns audio from the receive GPIO into text, images and message
lists. Everything runs on the radio itself: the sampling task owns the ADC, a
second task runs the DSP, and the UI only copies a snapshot of the result.

## Modes

| Tile | Mode | What it receives |
|---|---|---|
| CW | Morse | 5–35 wpm, adaptive keying threshold, 500–900 Hz |
| RTTY | Baudot | 45.45 baud, 170 Hz shift, letters/figures |
| PSK31 | BPSK31 | 31.25 baud, differential BPSK, Varicode |
| SSTV | image | 160 × 120 live envelope image |
| FT8 | 8-FSK | 15 s slots, Costas sync, LDPC(174,91), 77-bit messages |
| FT4 | 4-FSK | 7.5 s slots, same code and message set |
| WSPR | 4-FSK | 110.6 s window, K=32 rate 1/2, callsign/grid/dBm |
| JS8 | 8-FSK | 15 s slots, LDPC(174,87), heartbeat / directed / text frames |
| Olivia | MFSK | 8/250 and 16/500, Walsh-Hadamard block code |
| Settings | — | input GPIO, mode, Auto Wi-Fi Off, auto-save, save now |

`/flash/decode/` keeps what you save: `<mode>-<stamp>.txt` for text and
message lists, `sstv-<stamp>.png` for pictures. The Files app opens both.

## Controls

* Text modes (CW, RTTY, PSK31, Olivia) — turn tunes the radio, click cycles the
  mode, hold leaves.
* SSTV — same as text modes; the picture fills the card.
* FT8, FT4, WSPR, JS8 — turn selects a decoded message, click opens it, hold
  leaves. In the detail screen turn moves between Save, Delete and Back.
* The list keeps the newest 100 messages, newest first.

## Memory

Working memory is taken from PSRAM once per window geometry and kept:

| Buffer | Size | When |
|---|---|---|
| 15 s slot pair (FT8/FT4/JS8) | 2 × 120,000 samples | first entry to one of those modes |
| 111 s window (WSPR) | 888,000 samples | first entry to WSPR |
| Olivia scratch | 5 s | decoder start |
| SSTV image | 19,200 B | decoder start |
| FT8/FT4/JS8 waterfall | 80–190 KB | first entry to that mode |
| Result ring | 100 × 96 B | static |

No allocation happens per block or per slot, so entering and leaving the
decoder does not fragment the heap.

## Threads

* `decode_adc` reads the ADC at 8 kHz in 20 ms blocks and either feeds a text
  decoder or fills the current window.
* `decode_dsp` runs the windowed decoders (FT8/FT4/JS8/WSPR). It never touches
  the display; results go into the ring, the text page and the logo/SSTV
  buffer, and the UI redraws at 12 fps when the main loop asks.

## Host tests

The DSP is portable C and is tested on a PC with synthetic audio:

```
test/host/build.sh          # builds with cc (or zig cc)
test/host/run               # writes out/*.wav and decodes them back
```

Each mode's reference modulator writes a real 16-bit WAV, the file is read
back, and the decoded text is compared with what was sent. CW, RTTY, PSK31,
FT8, FT4, WSPR, JS8 and Olivia 8/250 + 16/500 are all exercised this way.
