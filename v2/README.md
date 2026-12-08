# GNBD miniradio v2 — ESP-IDF

ATS-Mini (ESP32-S3 N16R8 + SI4732) 포켓 라디오의 **ESP-IDF** 펌웨어입니다.
iOS · One UI 스타일 320×170 화면, 엔코더 하나로만 조작하고,
`/flash`(littlefs) 위에 **Lua 애드온**과 **파일 관리자**, **공용 QWERTY 키보드**,
**Wi-Fi** 를 얹었습니다.

- Target: **ESP32-S3 N16R8**, 16 MB flash, 8 MB OPI PSRAM
- Framework: **ESP-IDF v5.5.2**
- Console: **USB-Serial/JTAG (USB-C) 115200**
- 저장소: `littlefs` 9.3 MB (`/flash`), 설정 `NVS` (`settings`), OTA 슬롯 2개

![메인](docs/screenshots/02-main-fm.png)

| | |
|---|---|
| ![Wi-Fi](docs/screenshots/23-wifi-list.png) | ![키보드](docs/screenshots/24-keyboard.png) |
| ![네트워크 메뉴](docs/screenshots/22-menu-network.png) | ![애드온](docs/screenshots/15-addons.png) |

나머지 화면은 [`docs/screenshots/`](docs/screenshots) 에 있습니다.

---

## 1. 기능

| 기능 | 상태 |
|---|---|
| FM / MW / LW / SW 수신, SSB(LSB/USB) | ✅ SI4732 (AN332, PU2CLR SSB 패치) |
| 대역 14종, 스텝·대역폭·볼륨·AGC·AVC·소프트뮤트 | ✅ |
| 프리셋 32칸, 자동 스캔(ATS), Seek, RDS | ✅ |
| 설정 저장 (NVS, CRC 블롭) | ✅ |
| `/flash` littlefs + 파일 관리자 + 시리얼 `mrput`/`mrls`/`mrdel` | ✅ |
| Lua 5.4.7 애드온 (실행형 / 백그라운드형) | ✅ |
| `Unknown sources` / `Root` 권한 모델 | ✅ |
| 공용 QWERTY 키보드 (Wi-Fi 비밀번호, 파일 이름, `mr.input_text`) | ✅ |
| Wi-Fi 스캔·연결·자동 재연결, IP/RSSI 표시 | ✅ |
| Lua `mr.wifi_status()`, `mr.http_get(url)` | ✅ |
| 배터리 전압/잔량, 밝기 PWM, 다크/라이트 | ✅ |
| PC 시뮬레이터 + API 자기검사 | ✅ |

**하지 않는 것**: eFuse, Secure Boot, Flash Encryption, 영구 하드웨어 변경.
이 프로젝트에는 해당 설정이 없습니다.

---

## 2. 하드웨어

| 신호 | GPIO |
|---|---|
| SI4732 LDO EN / RESET | 15 / 16 |
| NS4160 앰프 EN / 오디오 뮤트 | 10 / 3 |
| I²C SCL / SDA (0x11) | 17 / 18 |
| LCD RST/CS/DC/WR/RD | 5/6/7/8/9 |
| LCD D0–D7 | 39/40/41/42/45/46/47/48 |
| LCD 백라이트 (LEDC 20 kHz) | 38 |
| 엔코더 A/B/버튼 (PCNT 4배) | 2/1/21 |
| 배터리 ADC (ADC1_CH3, 1:1) | 4 |

패널은 170×320 ST7789를 `MADCTL = MV|MY (0xA0)`로 눕혀 320×170으로 쓰고,
`RASET`에 35 px 보정을 넣습니다. 8080 8비트 버스는 GPIO 레지스터를 직접
두드려(픽셀당 WR 상승 에지) 전송합니다.

---

## 3. 빌드

ESP-IDF v5.5.2 기준입니다.

```sh
. $IDF_PATH/export.sh
cd v2
idf.py set-target esp32s3
idf.py build
```

결과:

```
build/miniradio-v2.bin            # app0 (0x10000)에 쓰는 앱 이미지
build/miniradio-v2-merged.bin     # 0x0부터 한 번에 굽는 통합 이미지
build/bootloader/bootloader.bin
build/partition_table/partition-table.bin
```

통합 이미지를 다시 만들려면:

```sh
python -m esptool --chip esp32s3 merge_bin -o build/miniradio-v2-merged.bin \
  --flash_mode qio --flash_freq 80m --flash_size 16MB \
  0x0 build/bootloader/bootloader.bin \
  0x8000 build/partition_table/partition-table.bin \
  0xd000 build/ota_data_initial.bin \
  0x10000 build/miniradio-v2.bin
```

---

## 4. 플래싱

**통합 이미지(가장 간단, 0x0):**

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash 0x0 v2/prebuilt/miniradio-v2-merged.bin
```

**앱만 갱신(0x10000):**

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash 0x10000 v2/prebuilt/miniradio-v2.bin
```

부트로더/파티션까지 따로 쓸 때는 `v2/prebuilt/README.md` 의 주소를 따릅니다.

- 콘솔은 USB-C의 **USB-Serial/JTAG** 입니다(115200). `idf.py monitor` 또는
  `python -m serial.tools.miniterm /dev/ttyACM0 115200`.
- 같은 포트에서 `mrput addons/x.lua ... mrend`, `mrls`, `mrdel addons/x.lua`.
- 첫 부팅 때 `littlefs` 파티션이 자동 포맷됩니다(`format_if_mount_failed = true`).

---

## 5. 구조

```
v2/
├── CMakeLists.txt / sdkconfig.defaults / partitions.csv
├── main/
│   ├── main.c                 부팅 순서 (LCD → 설정 → SI4732 → /flash → Wi-Fi → 입력)
│   ├── board.c/.h             GPIO·LEDC·ADC·NVS, 보드 서비스
│   ├── i2c_bus.c/.h           I2C0 공유 버스
│   ├── ui/
│   │   ├── mr_gfx.c           RGB565 프레임버퍼, 더티 렉트, AA 도형
│   │   ├── mr_fonts.c         미리 구운 4bpp 글리프
│   │   ├── mr_theme.c         iOS/One UI 팔레트
│   │   ├── mr_ui.c            화면 상태 기계·입력
│   │   ├── mr_draw.c          화면별 그리기
│   │   └── mr_keyboard.c      공용 QWERTY 키보드 + Lua 프롬프트
│   ├── radio/                 대역·스텝·프리셋·설정·저장
│   ├── fs/                    /flash(littlefs) + mrput
│   ├── addon/                 Lua 엔진·애드온 관리
│   ├── drv/                   SI4732(I2C), ST7789(8080), EC11(PCNT)
│   └── net/                   Wi-Fi station + esp_http_client
├── components/lua/            Lua 5.4.7 (MIT, 수정 없음)
├── tools/sim/                 PC 시뮬레이터 + 스크린샷 + API 자기검사
├── docs/                      Lua API, 아키텍처, 스크린샷
└── prebuilt/                  미리 빌드한 .bin + 플래싱 주소
```

---

## 6. 화면과 조작

- **돌리기** — 주파수 이동 / 메뉴 선택 / 값 조절
- **짧게** — 포커스 이동 / 선택·확정
- **길게** — 휠 메뉴 / 뒤로

메뉴는 6페이지입니다: `Radio · Tune · Audio · Display · System · Network`.

```
System ▸ Add-ons / Files / Unknown sources / Root / About / New folder
Network ▸ Wi-Fi / Networks / IP / Signal / Forget
```

- **Files**: 클릭으로 폴더 이동·`.lua` 실행·삭제 확인, **길게 누르면 이름 변경**.
- **Networks**: 주변 AP 목록. 열린 AP는 바로 연결, 암호가 있으면 키보드로 입력.
- **키보드**: 돌리기=이동, 짧게=입력, 길게=지우기. `Shift`/`123` 레이어,
  `space`·`.`·`OK`·`X`.

---

## 7. 시뮬레이터와 검사

호스트에서 같은 UI·Lua·파일 코드를 돌려 320×170 화면 25장을 뽑고,
`mr.*` API 자기검사를 실행합니다.

```sh
./tools/sim/build.sh
```

- 결과: `docs/screenshots/*.png`, `tools/sim/flash/`(가짜 `/flash`)
- 자기검사 16항목: 주파수·대역·볼륨·프리셋·배터리·파일 쓰기/읽기/삭제·
  Root 거부·GPIO/I²C 가드·`wifi_status`·`http_get`·`input_text`(실제 키보드 입력)

---

## 8. 파티션 (16 MB)

| 이름 | 타입 | 주소 | 크기 |
|---|---|---|---|
| nvs | data/nvs | 0x9000 | 16 KB |
| otadata | data/ota | 0xD000 | 8 KB |
| app0 | app/ota_0 | 0x10000 | 3 MB |
| app1 | app/ota_1 | 0x310000 | 3 MB |
| littlefs | data/littlefs | 0x610000 | 9088 KB |
| settings | data/nvs | 0xEF0000 | 64 KB |
| coredump | data/coredump | 0xF00000 | 128 KB |

---

## 9. 라이선스

- 이 프로젝트 코드: **MIT** (저장소 루트와 같음)
- Lua 5.4.7: MIT
- littlefs / esp_littlefs: MIT
- SSB 패치: PU2CLR SI4735 (MIT) — Silicon Labs AN332
- 글리프: Liberation Sans, SIL OFL 1.1
- ESP-IDF: Apache-2.0
