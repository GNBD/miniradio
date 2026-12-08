# miniradio for NuttX

> ATS-Mini (ESP32-S3 + SI4732) 포켓 라디오를 **Apache NuttX RTOS** 위에서 돌리는 펌웨어.
> UI는 iOS · One UI 스타일, 320×170, 엔코더 하나로만 조작한다.
> `/flash` 파일시스템 위에 **Lua 애드온**(실행형·백그라운드형)과 **파일 관리자**,
> 그리고 `Unknown sources` / `Root` 권한 토글을 얹었다.

이 디렉터리는 `GNBD/miniradio` 저장소 안의 **NuttX 포트**다. 기존 ESP-IDF 펌웨어
(`main/`, `components/`)는 건드리지 않았고, 드라이버·대역표·스텝 값만 그쪽에서
그대로 가져왔다.

![메인 화면](docs/screenshots/02-main-fm.png)

**바로 구울 수 있는 이미지**: [`prebuilt/nuttx.bin`](prebuilt/nuttx.bin) (674,632 B)

| | |
|---|---|
| ![단파 SSB](docs/screenshots/11-main-ssb.png) | ![다크](docs/screenshots/12-main-dark.png) |
| ![휠 메뉴](docs/screenshots/04-menu-radio.png) | ![값 조정](docs/screenshots/10-menu-band-adjust.png) |
| ![프리셋](docs/screenshots/09-presets.png) | ![자동 스캔](docs/screenshots/13-scan.png) |
| ![애드온 목록](docs/screenshots/15-addons.png) | ![파일 관리자](docs/screenshots/17-files.png) |
| ![Unknown sources 차단](docs/screenshots/16-addons-unknown-off.png) | ![Lua 애드온 실행](docs/screenshots/19-addon-signal.png) |

나머지 화면은 [`docs/screenshots/`](docs/screenshots) 에 있다(부팅·오디오·표시·시스템
메뉴·About·삭제 확인·Root 거부·백그라운드 서비스).

**Lua 애드온 API 전체 레퍼런스**: [`docs/lua-api.md`](docs/lua-api.md)

---

## 1. 무엇이 동작하나

| 기능 | 상태 | 비고 |
|---|---|---|
| FM / MW / LW / SW 수신 | ✅ | SI4732 FM/AM 튜닝, 9 kHz 격자 정렬 |
| SSB (LSB/USB) | ✅ | PU2CLR SSB 패치를 부팅 후 첫 SSB 진입 때 업로드 |
| 대역 14종 | ✅ | VHF·MW·LW·SW + 햄 160/80/40/30/20/17/15/12/10 m + CB |
| 스텝/대역폭/볼륨 | ✅ | FM 50·100k / AM 1·5·9·10k / SSB 10·100·1k·5k·10k |
| 프리셋 32칸 | ✅ | 저장·호출, 플래시에 유지 |
| 자동 스캔(ATS) | ✅ | 대역을 훑으며 RSSI·SNR 기준으로 프리셋에 저장 |
| Seek | ✅ | FM/AM, 밴드 경계에서 멈춤 |
| RDS | ✅ | PS(8자) + RadioText(64자) |
| S-미터 / RSSI / SNR | ✅ | dBµV·dB 막대 + 눈금 |
| AGC·ATT, AVC, 소프트뮤트, 디엠퍼시스, 모노 강제 | ✅ | 메뉴에서 조절 |
| 밝기(PWM), 다크/라이트, 24/12시간 | ✅ | |
| 설정 저장 | ✅ | 플래시 0xC00000 8 KiB, CRC 붙은 블롭 |
| `/flash` 파일시스템 | ✅ | 플래시 0x800000 1 MiB SMARTFS. 첫 부팅에 `/flash/addons` + 예제 3개 |
| Lua 5.4 애드온 | ✅ | 실행형(전체 화면) / 백그라운드형(`on_tick`, 최대 4개) |
| 파일 관리자 | ✅ | 폴더 이동, 크기 표시, `.lua` 실행, 삭제 |
| Unknown sources / Root | ✅ | 서드파티 차단·로우레벨 API 권한, 설정에 저장 |
| 시리얼 파일 전송 | ✅ | `mrput` / `mrls` / `mrdel` (115200 콘솔) |
| 배터리 전압/잔량 | ✅ | ADC1_CH3(GPIO4), 1:1 분압 |
| GPIO · I²C 확장 | ✅ | Root 권한에서만. 쓰지 않는 빈 핀만 허용 |
| Wi-Fi · BLE · 웹 UI | ❌ | 이번 범위 밖(ESP-IDF 쪽 기능) |
| 시계(RTC) | ⚠️ | NuttX 시스템 시각을 표시. 전원을 끄면 초기화된다 |

조작은 **EC11 엔코더 하나**로 한다.

- **돌리기** — 주파수 이동(칩에 포커스가 있으면 그 값 조절)
- **짧게** — 빠른 설정 칩 포커스 이동 / 메뉴에서 값 조정 시작·확정·실행
- **길게** — 휠 메뉴 열기 / 뒤로

메뉴는 5페이지(`Radio · Tune · Audio · Display · System`)를 좌우 슬라이드로 넘긴다.
페이지 끝에서 한 칸 더 돌리면 다음 페이지로 넘어가고, `1 / 5` 표시와 하단 점이
위치를 알려 준다. **System** 페이지 아래쪽에 `Add-ons` · `Files` ·
`Unknown sources` · `Root` 가 있다.

### 애드온 한눈에

```
System ▸ Add-ons     /flash/addons/*.lua 목록. 실행형은 클릭하면 전체 화면,
                     백그라운드형은 클릭으로 켜고 끈다(BG ON / BG OFF)
System ▸ Files       폴더 이동, 크기 표시, .lua 실행, 삭제(확인 시트)
System ▸ Unknown sources   새로 넣은 애드온 실행 허용 (예제는 항상 실행)
System ▸ Root        SI4732 로우레벨·GPIO·I²C·밝기·전원 등 쓰기 허용
```

파일 넣기·권한 규칙·전체 API는 [`docs/lua-api.md`](docs/lua-api.md).

---

## 2. 하드웨어 매핑 (miniradio `main/board.h` 그대로)

| 신호 | GPIO | 비고 |
|---|---|---|
| SI4732 LDO EN | 15 | 1 = 인가 |
| NS4160 앰프 EN | 10 | 1 = 인가 |
| 오디오 뮤트 | 3 | 1 = 음소거 |
| 배터리 ADC | 4 | ADC1_CH3, 1:1 분압 |
| I²C SCL / SDA | 17 / 18 | 100 kHz, 주소 0x11 |
| SI4732 RESET | 16 | active low |
| LCD RST/CS/DC/WR/RD | 5/6/7/8/9 | 8080 병렬 |
| LCD D0–D7 | 39/40/41/42/45/46/47/48 | 8비트 데이터 |
| LCD 백라이트 | 38 | LEDC PWM 20 kHz |
| 엔코더 A/B/버튼 | 2/1/21 | PCNT 4배 디코드, 버튼 internal pull-up |

패널은 170×320 ST7789를 `MADCTL = MV|MY (0xA0)`로 눕혀 320×170으로 쓰고,
`RASET`에 35 px 보정을 넣는다(`ATS_LCD_GAP_Y`). 초기화 시퀀스는 miniradio의
LovyanGFX 패널 시퀀스(INIT_SEQUENCE_3 + 감마 테이블)를 그대로 옮겼다.

---

## 3. 구조

```
nuttx/
├── apps/miniradio/                 # NuttX 애플리케이션 (펌웨어 본체)
│   ├── miniradio_main.c            #   부팅 순서, 입력 폴링 루프
│   ├── Kconfig / Make.defs / Makefile
│   ├── include/ats_mini_board.h    #   보드가 앱에 주는 서비스
│   └── src/
│       ├── ui/                     #   그래픽 엔진 + 화면
│       │   ├── mr_gfx.c            #     RGB565 프레임버퍼, 둥근 사각형 AA, 글자, 아이콘
│       │   ├── mr_fonts.c          #     미리 구운 4bpp 글리프 (mkfont.py 생성)
│       │   ├── mr_theme.c          #     iOS/One UI 팔레트 (라이트/다크)
│       │   ├── mr_ui.c             #     화면 상태 기계, 입력, 애니메이션
│       │   └── mr_draw.c           #     화면별 그리기
│       ├── radio/
│       │   ├── mr_radio.c          #     대역·스텝·프리셋·설정, 칩 제어 호출
│       │   ├── mr_control.c        #     값 지정형 설정(Lua set_* 의 구현)
│       │   └── mr_store.c          #     설정 저장(CRC 블롭)
│       ├── fs/
│       │   ├── mr_fs.c             #     /flash(SMARTFS) 마운트·예제 생성·파일 연산
│       │   └── mr_put.c            #     시리얼 파일 전송(mrput/mrls/mrdel)
│       ├── addon/
│       │   ├── mr_lua.c            #     Lua 5.4 엔진, mr.* 바인딩, 권한
│       │   └── mr_addon.c          #     헤더 해석, 실행/서비스 관리
│       ├── lua/                    #     Lua 5.4.7 소스(MIT, 수정 없음)
│       └── drv/
│           ├── ats_si4732.c        #     SI4732 AN332 명령 (NuttX /dev/i2c0)
│           ├── ats_ssb_patch.c     #     SSB 패치 데이터 (PU2CLR, MIT)
│           ├── ats_lcd.c           #     ST7789 8080 비트뱅 (GPIO 레지스터 직접)
│           └── ats_input.c         #     EC11: /dev/qe0 우선, 없으면 소프트 쿼드러처
├── boards/xtensa/esp32s3/ats-mini/ # NuttX 보드 포트
│   ├── include/board.h
│   ├── include/ats_mini_pins.h     #   핀 맵 단일 출처
│   ├── scripts/Make.defs
│   ├── src/esp32s3_boot.c          #   board_late_initialize
│   ├── src/esp32s3_bringup.c       #   핀·I²C·PCNT·ADC·PWM·MTD 초기화
│   ├── src/ats_mini_board.c        #   전원/백라이트/배터리/엔코더/저장 서비스
│   ├── Kconfig
│   └── configs/radio/defconfig     #   보드 기본 설정
├── tools/
│   ├── build.sh                    # NuttX 받아서 끼워 넣고 빌드
│   ├── patch_nuttx.py              # boards/Kconfig 패치(멱등)
│   ├── check-target.sh             # 전체 소스 크로스 컴파일 검사
│   ├── flash.sh                    # esptool 플래싱(백업 경고 포함)
│   ├── mkfont.py                   # TTF → 4bpp 글리프
│   └── sim/                        # PC 시뮬레이터 + 스크린샷 생성
└── docs/
    ├── architecture.md             # 설계 메모
    ├── lua-api.md                  # 애드온 API 레퍼런스
    └── screenshots/                # 320×170 화면 21장
```

NuttX 본체와 `nuttx-apps`는 저장소에 넣지 않는다. `tools/build.sh`가 작업
디렉터리에 받아서 위 두 디렉터리를 복사해 넣고 `boards/Kconfig`를 패치한다.

---

## 4. 빌드

준비물(WSL2/Ubuntu):

```bash
sudo apt install build-essential git python3 python3-pip kconfig-frontends
# xtensa 툴체인 (ESP-IDF를 쓰신다면 이미 있습니다)
export PATH=$HOME/esp/xtensa-esp32s3-elf/bin:$PATH
```

빌드:

```bash
cd nuttx
./tools/build.sh                 # ~/miniradio-nuttx 에 NuttX를 받아 빌드
# 결과: ~/miniradio-nuttx/nuttx/nuttx.bin
```

- `WORK=/다른/경로 ./tools/build.sh` 로 작업 위치를 바꿀 수 있다.
- `NUTTX_REF=nuttx-12.9.0 APPS_REF=...` 처럼 버전을 고정하면 재현이 쉽다
  (이 포트는 2026-12-08 master 기준으로 검사했다).
- `esp-hal-3rdparty`(Espressif HAL)는 NuttX가 처음 빌드할 때 자동으로 받는다.
- 보드를 추가하는 부분은 `tools/patch_nuttx.py`가 담당하며, 이미 패치돼
  있으면 아무 것도 하지 않는다.

NuttX 전체 빌드 없이 소스만 검사하려면:

```bash
./tools/check-target.sh          # 결과 예시는 아래 6절
```

---

## 5. 플래싱 — **먼저 백업**

> ⚠️ NuttX는 ESP-IDF 부트로더 없이 `nuttx.bin`을 플래시 **0x0**에 직접 굽는다.
> 그러면 지금의 ESP-IDF 파티션과 듀얼부트(DBFM)가 사라진다.
> 되돌릴 수 있게 **16 MB 전체를 먼저 읽어 두세요.**

```bash
# 1) 백업 (한 번만)
python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 read_flash 0 0x1000000 backup-16mb.bin

# 2) 플래싱
./tools/flash.sh /dev/ttyUSB0

# 3) 되돌리기 — 백업을 그대로 다시 쓴다
python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 write_flash 0 backup-16mb.bin
```

- 이미지 헤더와 `tools/flash.sh` 는 **dio / 40 MHz** 로 맞춰 두었다
  (플래시 칩이 80 MHz QIO 를 못 받아도 부팅되게). `defconfig` 의
  `CONFIG_ESP32S3_FLASH_MODE_DIO` · `CONFIG_ESP32S3_FLASH_FREQ_40M` 과 같다.
- 시리얼 로그: 115200 baud (`python3 -m serial.tools.miniterm /dev/ttyUSB0 115200`).
  부팅 단계마다 `boot: ...` 줄이 찍히므로 화면이 안 나올 때 어디까지 갔는지 바로 보인다.
- 같은 포트에서 `mrput addons/x.lua ... mrend` 로 애드온을 넣을 수 있다.
- **시큐어 부트, 플래시 암호화, eFuse 영구 기록은 쓰지 않는다.** `defconfig`에도
  해당 항목이 없고, 부트로더를 새로 굽지 않는다.
- 설정 저장 영역은 `0xC00000`(8 KiB)이다. 앱 이미지가 그 아래에 들어가므로
  이미지가 12 MB를 넘으면 `CONFIG_ATS_MINI_CFG_OFFSET`을 옮겨야 한다.

---

## 6. 검증한 것

**0) 실제 링크까지 완료 — `prebuilt/nuttx.bin`**

이 저장소의 코드로 NuttX 커널을 **실제로 빌드·링크**해 ESP32-S3 이미지를
만들었다. 674,632 바이트, SHA-256 `b54bcbb…f4b8`(전체 값은
[`prebuilt/README.md`](prebuilt/README.md)).
`miniradio_main`·`mr_lua_app_start`·`mr_addon_launch`·`lua_newstate`·
`smart_initialize`·`setjmp`/`longjmp`·`ats_lcd_flush`·`esp_qeinitialize`·
`esp_adc_initialize`·`esp_ledc_init` 등이 모두 이미지에 들어 있음을
`nm`으로 확인했다. 자세한 메모리 맵과 재현 방법은
[`prebuilt/README.md`](prebuilt/README.md).

이 환경에는 호스트 C 컴파일러와 GNU make가 없어서, GNU make를 부트스트랩
(`build.sh` + zig cc)하고 kconfiglib로 `.config`를 만들어 빌드했다.
정식 경로는 `tools/build.sh`(kconfig-conf + 일반 make)이며 결과는 같다.

**1) 크로스 컴파일 검사** — `xtensa-esp32s3-elf-gcc 16.2.0` + 진짜 NuttX 헤더
(`nuttx/include`, `arch/xtensa/include`, esp-hal-3rdparty)로 펌웨어 소스 20개를
컴파일. **20/20 통과, 경고 0건**(-Wall -Wextra 기준).

```
  mr_lua 43240 B     mr_ui 30920 B     mr_draw 24492 B    mr_radio 21660 B
  mr_gfx 16732 B     mr_fs 13044 B     ats_si4732 10108 B ats_ssb_patch 9820 B
  mr_addon 9064 B    mr_control 6112 B ats_lcd 5076 B     ats_mini_board 5344 B
  miniradio_main 4564 B  esp32s3_bringup 4092 B  ats_input 3400 B  mr_store 2944 B
  mr_theme 1572 B    esp32s3_boot 1216 B
```

이 검사에서 실제 NuttX API와 어긋난 부분을 잡아 고쳤다(예: 최신 NuttX의
`struct pwm_info_s`가 채널 배열로 바뀐 것, `MTD_BYTE_WRITE`, `ANIOC_TRIGGER`
헤더, 보드 API 헤더의 `<arch/board/...>` 경로).

전체 빌드 메모리 사용:

```
ROM            674,636 B / 16 MB   (4.0%)
irom0          512,892 B / 16 MB   (3.1%)
dram0          198,008 B / 288 KB  (67.1%)
drom0          674,600 B / 16 MB   (4.0%)
```

**2) UI 렌더링 검증** — 같은 소스를 PC에서 돌려 320×170 화면 21장을 뽑았다
(`tools/sim`). 글자 잘림·겹침·행 넘침을 이 과정에서 고쳤다(메뉴 10줄 페이지
스크롤, Tune 페이지 값 밀림, 상태바 배터리 겹침, 파일 경로 겹침 등). 새 화면은
애드온 목록·파일 관리자·삭제 확인 시트·Root 거부·백그라운드 서비스다.

시뮬레이터는 실제 Lua 엔진으로 `signal.lua` 를 실행해 그 화면(19번)을 찍는다.
`flash/` 디렉터리에 진짜 `/flash` 를 흉내 내므로 애드온을 고쳐 가며 바로 볼 수 있다.
같은 실행의 끝에서 `mr.*` API 자기 검사 13항목(주파수·대역·볼륨·프리셋 저장/호출·
배터리·파일 쓰기/읽기/삭제·Root 거부·GPIO/I²C 가드)을 돌려 결과를 출력한다.

```
selftest: 27245.880 PASS freq>0; PASS band(1); PASS set_freq; PASS vol;
          PASS preset; PASS recall; PASS batt; PASS fs_write; PASS fs_read;
          PASS fs_remove; PASS root deny; PASS gpio guard; PASS i2c guard
```

**3) radio-os 웹 에뮬레이터** — 저장소의 에뮬레이터에 `prebuilt/nuttx.bin`을
직접 넣어 봤다. 이미지 파싱(3개 세그먼트, 엔트리 0x403a0010)과 세그먼트
적재까지는 되지만, 1,078명령 만에 `illegal instruction`으로 멈춘다. 그
에뮬레이터는 ESP-IDF 펌웨어 기준으로 캐시/MMU/PSRAM 초기화를 모델링하고
있어서 NuttX의 부팅 경로(자체 캐시·MMU 셋업)와 맞지 않는다. 에뮬레이터는
건드리지 않았다. 실기 확인이 필요하다.

**아직 실기에서 확인하지 않은 것**: 패널 INVON 극성, 백라이트 PWM 주파수
체감, 배터리 분압 계수, 엔코더 방향. 화면 색이 반전돼 보이면
`apps/miniradio/src/drv/ats_lcd.c`의 `lcd_cmd(0x21)` 한 줄을 지우면 되고,
엔코더가 반대로 돌면 `ats_input.c`의 `detent` 부호를 뒤집으면 된다.

---

## 7. 설계 메모

자세한 내용은 [`docs/architecture.md`](docs/architecture.md).

- **표시**: 108 KB 프레임버퍼에 다 그리고, 바뀐 사각형만 패널로 보낸다(더티 렉트).
  주파수 숫자만 바뀌면 수 KB만 전송한다.
- **8080 버스**: NuttX에는 esp32s3용 i80 LCD 드라이버가 없어 GPIO 레지스터를
  직접 두드린다. 픽셀당 쓰기 6회(데이터 2 + WR 2 + 래치)로 전체 화면도 수십 ms.
  8080은 WR 상승 에지에서 데이터를 잡으므로 도중에 선점돼도 화면이 깨지지 않는다.
- **튜닝 합치기**: 엔코더를 빠르게 돌려도 I²C가 밀리지 않게, 주파수 변경은
  표시에 즉시 반영하고 실제 전송은 서비스 루프에서 한다.
- **저장**: `{magic, version, size, crc, mr_settings_t}` 한 덩어리. 깨지면 기본값.
- **폰트**: 폰트 래스터라이저 없이 8/10/12/15/30 px 4bpp 마스크를 플래시에 넣는다
  (약 36 KB). 서체는 Liberation Sans(OFL).

---

## 8. 라이선스

- 이 포트와 새로 쓴 코드: **MIT** (저장소 루트 라이선스와 같다)
- SSB 패치 데이터: PU2CLR SI4735 라이브러리(MIT)에서 온 Silicon Labs AN332 패치
- 글리프: Liberation Sans, **SIL Open Font License 1.1** (비트맵 임베드)
- NuttX: Apache-2.0 (별도 클론, 저장소에 포함하지 않음)
