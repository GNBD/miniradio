# 설계 메모 — miniradio for NuttX

## 1. 부팅 흐름

```
ESP32-S3 2차 로더(없음: NuttX 이미지가 0x0) → NuttX 커널 시작
  └ esp32s3_board_initialize()            (아무 것도 안 함)
  └ up_initialize()                       (UART0 콘솔)
  └ board_late_initialize()
      ├ ats_mini_power_pins_init()        SI4732 LDO/앰프/뮤트 low, RESET high
      ├ ats_mini_lcd_pins_init()          LCD 12핀 GPIO 출력
      ├ esp32s3_i2cbus_initialize(0)      → /dev/i2c0 (SCL17/SDA18)
      ├ board_pcnt_initialize()           → /dev/qe0 (엔코더, 4배 디코드)
      ├ board_adc_init()                  → /dev/adc0 (ADC1_CH3 = GPIO4)
      ├ esp_ledc_init(0) + pwm_register   → /dev/pwm0 (백라이트 20 kHz)
      ├ esp32s3_spiflash_alloc_mtdpart(0xC00000, 0x2000)   설정 8 KiB
      └ esp32s3_spiflash_alloc_mtdpart(0x800000, 0x100000) /flash 1 MiB
          └ smart_initialize(0, mtd)                         → /dev/smart0
  └ init 스레드: miniradio_main()
      ├ ats_lcd_init()                    ST7789 초기화 (8080 비트뱅)
      ├ mr_ui_init() + 부팅 화면
      ├ mr_store_load() / mr_settings_defaults()
      ├ mr_radio_open()                   SI4732 리셋·POWER_UP·GET_REV·튜닝
      ├ mr_fs_mount()                     /flash 마운트(필요하면 포맷) + 예제 생성
      ├ mr_addon_scan() / mr_addon_boot_services()
      ├ mr_put_start()                    시리얼 파일 수신 스레드
      └ 무한 루프(2 ms): 입력 폴링 → mr_ui_tick() → 더티 렉트 flush
```

## 2. 화면 상태 기계

```
VIEW_MAIN ──(길게)──▶ VIEW_MENU ──(행이 LIST)──▶ VIEW_LIST ──(길게)──▶ VIEW_MENU
                        │
                        ├──◀ Add-ons ──▶ VIEW_ADDONS ──(클릭)──▶ VIEW_ADDON
                        │                      └────────(길게)──▶ VIEW_MENU
                        └──◀ Files ────▶ VIEW_FILES ──(클릭: 삭제 확인)──▶ VIEW_CONFIRM
    ▲                    │  ▲                        │
    │                    │  └──(짧게: 값 조정/실행)   │
    ├──(길게, 되돌아옴)───┘                          │
    ├──◀ Scan(ATS) ── VIEW_SCAN ──(짧게/길게)────────┘
    ├──◀ About ────── VIEW_ABOUT
    └──◀ Screen off ─ VIEW_SLEEP (아무 입력이면 복귀)
```

메인 화면에서 `focus`(0=없음, 1..5 = BAND/MODE/BW/STEP/VOL)가 있으면 회전이
그 값을 바꾸고, 없으면 주파수를 바꾼다. 메뉴에서 `adjust`가 켜지면 회전이
선택된 행의 값을 바꾼다.

페이지 전환은 행 선택이 위/아래로 넘칠 때 일어나고, `slide`(±320 px)와
`slide_t`로 160 ms 슬라이드를 그린다. 슬라이드 중에는 그리기 클립을 화면
아래 영역으로 제한하고 이전/다음 페이지를 나란히 그린다.

## 3. 표시 경로

1. `mr_draw_all()`이 320×170 RGB565 프레임버퍼(`s_fb`, BSS 108 KB)에 그린다.
2. 그리기 함수가 스스로 더티 사각형을 넓힌다(`mr_gfx_dirty`).
3. `ats_lcd_flush(x, y, w, h, fb, 320)`이 창(CASET/RASET)을 잡고 그 부분만 보낸다.

8080 쓰기 한 픽셀은 다음 순서다.

```
OUT_W1TC/OUT1_W1TC ← 데이터핀 clear 마스크
OUT_W1TS/OUT1_W1TS ← 데이터핀 set 마스크
GPIO_OUT_W1TC ← WR low
GPIO_OUT_W1TS ← WR high          (이 상승 에지에서 패널이 데이터를 잡는다)
```

한 바이트 값마다 256엔트리 마스크 테이블로 뱅크0/뱅크1(GPIO32 이상)을 나눠
쓰기 때문에, 39..48번 핀이 섞여 있어도 분기 없이 처리된다.

## 4. SI4732 I²C

- `/dev/i2c0`을 열고 `ioctl(I2CIOC_TRANSFER)`로 `i2c_msg_s[]`를 넘긴다.
- 모든 명령은 **CTS 폴링 → 명령 쓰기 → CTS 폴링** 순서(AN332).
- 16비트 값은 빅엔디언.
- SSB는 `POWER_DOWN → POWER_UP(FUNC=15, ID 조회) → POWER_UP(PATCH|AM) →
  8바이트 청크 패치 → SSB_MODE/BFO` 순서로 한 번만 올린다(PU2CLR 방식).
- FM↔AM 함수 전환은 `POWER_UP(FUNC)`을 다시 보내 처리한다.

## 5. 설정 저장

```
struct { uint32_t magic("MRNX"); uint16_t version; uint16_t size;
         uint32_t crc32(cfg); mr_settings_t cfg; }
```

`0xC00000`의 8 KiB MTD 파티션에 쓴다. 저장은 2초 디바운스 후 한 번,
쓰기 전에 블록 하나(4 KiB)를 지운다. CRC나 매직이 틀리면 무시하고 기본값으로
부팅한다(설정이 깨져도 라디오는 켜진다).

## 6. /flash (SMARTFS)

```
플래시 0x800000 ── 1 MiB ── SMARTFS (/flash)   ← 0xC00000 설정 8 KiB와 겹치지 않음
  /flash/addons/            애드온 (.lua), .trust, .enabled, *.log
```

- 보드 bringup: `esp32s3_spiflash_alloc_mtdpart(0x800000, 0x100000)` →
  `smart_initialize(0, mtd, NULL)` → `/dev/smart0`.
- 앱: `mount("/dev/smart0", "/flash", "smartfs", 0, NULL)`. 아직 포맷 전이면
  `BIOC_LLFORMAT` → `BIOC_GETFORMAT` → 루트 섹터 할당 → 섹터 타입 기록 순서로
  한 번 포맷하고 다시 붙인다(`apps/fsutils/mksmartfs` 와 같은 순서를 앱 안에 둠).
- 첫 부팅에 `/flash/addons` 를 만들고 `signal.lua`·`morse.lua`·`watch.lua` 를
  심은 뒤, 그 내용 CRC 를 `.trust` 에 적는다. 이후 파일이 바뀌면 CRC 가 달라져
  서드파티로 취급된다.
- 마운트가 실패해도 라디오는 그대로 동작한다(애드온·파일 관리자만 꺼짐).

## 7. Lua 애드온 엔진

```
UI 스레드 (prio 100)                     애드온 스레드 (prio 120, 스택 24 KiB)
  mr_ui_tick ── 프레임버퍼(뮤텍스) ──┐   lua_State (할당 상한 512 KiB)
  mr_ui_render                       │     mr.* 바인딩 → mr_cfg / mr_gfx / mr_fs
  mr_addon_tick ── 완료 스레드 정리  └──   mr.poll_input ← 링 버퍼(뮤텍스)
```

- 애드온 파일은 `mr_fs_read()` 로 32 KiB 까지 읽어 `luaL_loadbuffer()` 로 올린다
  (stdio 경유 없음).
- 열어 주는 라이브러리는 `_G`·`table`·`string`·`math`·`utf8`·`coroutine` 뿐이다.
  `io`·`os`·`package` 는 열지 않는다(파일은 `mr.fs_*` 로만, 권한 검사를 거친다).
- 실행형: 본문 실행 → 전역 `main` 이 있으면 한 번 더 호출.
  백그라운드형: 본문 실행 → `on_tick()` 반복(기본 250 ms, 최대 4개).
- 길게 누르기는 언제나 `stop` 플래그를 세우고, 스크립트가 `mr.sleep`/`poll_input`
  또는 10만 명령마다 부르는 훅에서 `__exit` 로 빠져나온다.
- 애드온이 화면을 점유하는 동안 UI 는 `mr_draw_all()` 을 하지 않고, 토스트만
  `mr_ui_flush_rect()` 로 덧그린다.
- 오류는 첫 줄을 토스트로, 전체 메시지를 시리얼 `lua[이름]: ...` 로 남긴다.

## 8. 권한

| 설정 | 효과 |
|---|---|
| `Unknown sources` OFF | `.trust` CRC와 다른 파일(서드파티) 실행·서비스 차단 |
| `Root` OFF | `si_set_prop`, `gpio_*`, `i2c_*`, `save_settings`, `set_brightness`, `power_off`, `/flash/addons` 밖 쓰기 금지 — 호출 시 `Root required` 토스트 + `nil, "root required: <api>"` |
| `Root` ON | 위 로우레벨 쓰기 허용. eFuse·시큐어 부트·플래시 암호화는 API 자체가 없음 |

GPIO 가드는 보드가 이미 쓰는 핀(엔코더·LCD·SI4732·USB·SPI 플래시·PSRAM·스트래핑)을
막고, 남는 11~14·22~25 만 허용한다. I²C 는 SI4732(0x11) 를 막는다.

## 9. 폰트

`tools/mkfont.py`가 Liberation Sans에서 8/10/12/15/30 px를 구워
`apps/miniradio/src/ui/mr_fonts.c`를 만든다. 형식은 글리프당
`{오프셋, 폭, 높이, 베어링x, 베어링y, 진행폭}` + 4bpp 알파(한 바이트에 2픽셀).
ASCII 95자 + `° µ × … → ← ▶ ◀ ▲ ▼ ✓ ♪ —` 13자를 담는다.

폰트를 바꾸려면:

```bash
python3 tools/mkfont.py
```

## 10. 실기에서 손볼 만한 지점

| 증상 | 손볼 곳 |
|---|---|
| 색이 반전돼 보임 | `ats_lcd.c`의 `lcd_cmd(0x21)`(INVON) 제거 |
| 화면이 좌우/상하 뒤집힘 | `lcd_cmd(0x36)` 값(0xA0) 회전 테이블 |
| 위/아래 35 px 밀림 | `ats_mini_pins.h`의 `ATS_LCD_GAP_Y` |
| 엔코더 방향 반대 | `ats_input.c` `detent` 부호 |
| 배터리 전압 오차 | `mr_cfg.batt_cal` 또는 `ats_mini_board.c`의 분압 계수 |
| 백라이트가 안 켜짐 | `CONFIG_ESP32S3_LEDC_CHANNEL0_PIN=38` 확인 |
