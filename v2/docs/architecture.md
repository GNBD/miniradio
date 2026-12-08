# 설계 메모 — miniradio v2 (ESP-IDF)

## 1. 부팅 흐름

```
ESP-IDF 2차 부트로더 (0x0)
  └ app_main()                              (main/main.c)
      ├ console_setup()                     USB-Serial/JTAG VFS, 115200
      ├ nvs_flash_init()                    기본 NVS
      ├ board_init()                        전원 GPIO, 엔코더 입력, LEDC 백라이트, ADC
      ├ ats_lcd_init()                      ST7789 8080 GPIO 직접 구동
      ├ mr_ui_init() + 부팅 화면
      ├ mr_store_load() / mr_settings_defaults()    settings NVS 블롭
      ├ mr_radio_open()                     SI4732 LDO → RESET → POWER_UP → GET_REV
      ├ mr_fs_mount()                       littlefs "littlefs" → /flash (자동 포맷)
      ├ mr_addon_scan() / mr_addon_boot_services()
      ├ mr_put_start()                      시리얼 파일 수신 스레드
      ├ mr_wifi_init()                      저장된 AP 자동 연결
      ├ ats_input_init()                    PCNT 4배 디코드
      └ 무한 루프(2 ms): 입력 → mr_ui_tick() → 더티 렉트 flush
```

각 단계마다 USB 콘솔에 `boot: ...` 로그를 남긴다. 화면이 안 나올 때
어디까지 갔는지 바로 알 수 있다.

## 2. 화면 상태 기계

`mr_view_t`:

```
MAIN ─ long ─ MENU ─┬ LIST (band/preset)
                    ├ ADDONS ─ ADDON(실행형이 화면 점유)
                    ├ FILES ─ CONFIRM
                    ├ WIFI ─ KEYBOARD(비밀번호)
                    ├ SCAN / ABOUT / SLEEP
                    └ KEYBOARD(New folder / 이름 변경 / Lua input_text)
```

- 렌더링은 30 fps 상한. `s_need_draw`가 켜졌을 때만 `mr_draw_all()`.
- 108 KB RGB565 프레임버퍼는 PSRAM에 잡는다(내부 RAM은 Wi-Fi/Lua용으로 남긴다).
- `mr_gfx`는 더티 사각형을 스스로 넓히고, `ats_lcd_flush()`가 그 부분만 보낸다.
- 주파수 숫자만 바뀌면 수 KB만 전송한다.
- 애드온 스레드와 UI 스레드는 `mr_disp_lock()`으로 프레임버퍼를 공유한다.

## 3. 8080 병렬 LCD

ESP-IDF의 `esp_lcd` i80을 쓰지 않고 GPIO OUT 레지스터를 직접 쓴다.

- 데이터 8핀은 GPIO 0–31 뱅크와 32–53 뱅크에 나뉘어 있어, 값 0–255마다
  set/clear 마스크 4개를 미리 만들어 둔다.
- 픽셀당 `clear → set → WR low → 2 nop → WR high`.
- 8080은 WR 상승 에지에서 데이터를 잡으므로 도중에 선점되어도 화면이 깨지지 않는다.
- 전체 화면(320×170)도 수십 ms.

## 4. SI4732

- I2C0 (SCL 17 / SDA 18, 100 kHz, 주소 0x11), `i2c_bus.c`가 버스를 공유한다.
- AN332 명령/응답. 모든 16비트 값은 빅엔디언.
- SSB는 PU2CLR 패치를 첫 SSB 진입 때 업로드.
- 엔코더를 빠르게 돌려도 I2C가 밀리지 않게, 주파수 변경은 모델에 즉시 반영하고
  실제 전송은 `mr_radio_service()`가 한다.

## 5. 저장

| 대상 | 방식 |
|---|---|
| `/flash` | `littlefs` 파티션 0x610000 (9088 KB), `format_if_mount_failed = true` |
| 설정·프리셋 | `settings` NVS 파티션의 `{magic, version, size, crc, mr_settings_t}` 블롭 |
| Wi-Fi 자격증명 | 기본 NVS의 `wifi` 네임스페이스 (`ssid`, `pass`, `en`) |

설정이 깨졌거나 범위를 벗어나면 기본값으로 되돌린다.

## 6. Lua 애드온

- Lua 5.4.7, 애드온 하나 = pthread 하나 (스택 24 KiB, 메모리 상한 512 KiB).
- `mr.*` 바인딩은 라디오·화면·입력·파일·네트워크(일반)와
  Root일 때만 SI4732 프로퍼티·GPIO·I²C.
- 실행형은 `main()`, 백그라운드형은 `on_tick()`을 주기 호출(최대 4개).
- `mr.input_text()`는 UI 스레드에 키보드 요청을 걸고 조건변수로 기다린다.
  UI는 계속 돌고, 120초 뒤 취소된다.

## 7. Wi-Fi

- `esp_wifi` STA + `esp_netif`, 저장된 AP는 부팅 시 자동 연결.
- 스캔은 별도 태스크(`esp_wifi_scan_start(NULL, true)`)에서 돌아 UI를 막지 않는다.
- RSSI는 2초마다 갱신하고 상태가 바뀔 때만 다시 그린다.
- `mr.http_get()`은 `esp_http_client` + 인증서 번들, 본문 32 KiB 상한,
  기본 타임아웃 8초.

## 8. 안전 경계

- eFuse, Secure Boot, Flash Encryption 설정 없음.
- GPIO/I²C Root API는 보드가 쓰는 핀(0–21, 26–48)을 거부한다.
- 파일 경로는 `/flash` 밖으로 나갈 수 없고, `..`를 거부한다.
- `.trust`에 없는 서드파티 애드온은 `Unknown sources`가 꺼져 있으면 실행하지 않는다.
