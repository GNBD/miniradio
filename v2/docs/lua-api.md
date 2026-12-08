# Lua 애드온 API — `mr` 모듈

miniradio v2 (ESP-IDF) 는 `/flash` (littlefs) 의 `addons/*.lua` 를 읽어
**Lua 5.4.7** 로 실행한다.
애드온은 `mr` 테이블 하나로 라디오·화면·입력·파일을 다루고, `Root` 를 켜면
SI4732 로우레벨·GPIO·I²C 까지 만질 수 있다.

- 화면: 320×170 RGB565, 좌표는 픽셀, 색은 `mr.COLOR_*` 또는 `mr.rgb(r,g,b)`
- 애드온 하나 = 스레드 하나. UI(엔코더·라디오 서비스)는 계속 돈다.
- 애드온별 메모리 상한 512 KiB, 스크립트 파일 상한 32 KiB.

---

## 1. 애드온 파일

```lua
-- @type app
-- @name Signal meter

function main()
  ...
end
```

파일 맨 위 주석에서 다음을 읽는다.

| 헤더 | 뜻 |
|---|---|
| `-- @type app` | **실행형**. Add-ons/파일 관리자에서 고르면 전체 화면으로 실행 |
| `-- @type background` (별칭 `service`) | **백그라운드형**. 켜 두면 `on_tick()` 이 주기적으로 실행 |
| `-- @name 이름` | 목록에 보일 이름 (없으면 파일 이름) |
| `-- @interval 500` | 백그라운드 `on_tick()` 주기(ms). 기본 250, 50~60000 |

- `@type` 이 없어도 `on_tick` 이라는 이름이 파일에 있으면 백그라운드형으로 본다.
- `@type` 이 없고 `on_tick` 도 없으면 실행형.
- 실행형은 파일 본문을 먼저 실행하고, 전역 `main` 이 함수면 이어서 한 번 부른다.
  (본문에서 `main()` 을 직접 부르지 말 것.)
- 백그라운드형은 본문에서 함수를 정의한 뒤 `on_tick()` 만 반복 호출된다.

### 넣는 법

1. **USB 시리얼 콘솔(115200)** — USB-C를 꽂고 터미널에서 아래처럼 보낸다.
   콘솔은 USB-Serial/JTAG라서 별도 UART 어댑터가 필요 없다.

   ```
   mrput addons/hello.lua
   -- @type app
   -- @name Hello
   function main()
     mr.clear(mr.COLOR_BG)
     mr.text(20, 60, "hello", mr.COLOR_TEXT, 15)
     mr.flush()
     mr.sleep(2000)
   end
   mrend
   ```

   - `mrls` : `/flash/addons` 목록
   - `mrdel addons/hello.lua` : 삭제
   - 경로는 `/flash` 밖으로 나갈 수 없다.

2. **파일 관리자** (System ▸ Files): 폴더 이동, `.lua` 실행, 삭제.
3. **다른 애드온**: `mr.fs_write("addons/new.lua", src)` 로 만들 수 있다.
4. 첫 부팅 때 `signal.lua`, `morse.lua`, `watch.lua` 세 개가 자동으로 만들어진다.
5. 파일 관리자에서 길게 누르면 **이름 변경**, System ▸ New folder 로 폴더를 만든다.

---

## 2. 권한 — `Unknown sources` 와 `Root`

두 토글은 **System ▸ Unknown sources / Root** 에 있고 설정과 함께 저장된다.

| 단계 | 동작 |
|---|---|
| `Unknown sources` OFF | 펌웨어가 심은 예제(첫-party)만 실행. 새로 넣은 `.lua` 를 실행하려 하면 `Unknown sources is off` 토스트와 함께 차단(서비스 포함) |
| `Unknown sources` ON, `Root` OFF | 모든 애드온 실행. 상태 읽기 + 기본 라디오 제어 + 화면/입력 + `/flash/addons` 안 파일 입출력 |
| `Root` ON | 위 전부 + 로우레벨 하드웨어/시스템 쓰기(SI4732 프로퍼티, GPIO, I²C, 밝기, 설정 강제 저장, 전원 끄기, `/flash` 전체 경로 쓰기·삭제) |

- 첫-party 판정은 `/flash/addons/.trust` 에 적힌 내용 CRC 와 파일 CRC 를 비교한다.
  예제 파일을 한 글자라도 고치면 서드파티로 취급되어 `Unknown sources` 가 필요하다.
- Root 가 꺼져 있을 때 Root 전용 API 를 부르면 **토스트 `Root required`** 를 띄우고
  `nil, "root required: <api>"` 를 돌려준다. 스크립트는 계속 실행된다.
- 시큐어 부트, 플래시 암호화, eFuse 기록은 **API 로도 열지 않는다.**

| 기능 | 일반 | Root |
|---|---|---|
| 상태 읽기 `get_*`, `preset_get`, `get_rds`, `get_batt`, `si_get_prop` | ✅ | ✅ |
| 기본 제어 `set_freq/band/mode/vol/step/bw/bfo`, `seek`, `scan_ats`, `preset_save/recall`, `set_mute/agc/avc/softmute/deemph/stereo`, `set_theme` | ✅ | ✅ |
| 화면(`clear/rect/text/line/circle/pixel/toast/flush`), 입력, `log` | ✅ (화면은 실행형만) | ✅ |
| 파일 `fs_*` — `/flash/addons` 안 | ✅ | ✅ |
| 파일 `fs_*` — `/flash` 전체·기타 경로, `.trust`/`.enabled` | ❌ | ✅ |
| `save_settings`, `si_set_prop`, `set_brightness`, `power_off` | ❌ | ✅ |
| `gpio_mode/read/write`, `i2c_write/read` | ❌ | ✅ |
| eFuse·시큐어 부트·플래시 암호화 | ❌ | ❌ (API 없음) |

> 앞으로 Wi-Fi/BLE 를 붙이면 네트워킹은 **일반 권한**으로 열어 둘 자리다.
> (`Root` 는 하드웨어·시스템 쓰기 전용으로 남긴다.)

---

## 3. 라디오 — 상태와 제어 (일반 권한)

주파수 단위는 **Hz**, 볼륨 0~63, AGC −1(자동)~26, AVC 12~90 dB, 소프트뮤트 0~63 dB.

| 함수 | 반환 | 설명 |
|---|---|---|
| `mr.get_freq()` | Hz | 현재 주파수 |
| `mr.set_freq(hz)` | Hz | 대역 안으로 자르고 스텝 격자에 맞춤 |
| `mr.get_band()` | 인덱스, 이름 | 예: `0, "VHF"` |
| `mr.get_band_name()` | 문자열 | 대역 이름 |
| `mr.set_band(idx)` | 인덱스, 이름 | 0~13. 그 대역의 마지막 주파수로 이동 |
| `mr.get_mode()` | 인덱스, 배지 | `0,"FM" / 1,"AM" / 2,"LSB" / 3,"USB"` |
| `mr.set_mode(mode)` | 인덱스, 배지 | 숫자 또는 `"FM"/"AM"/"LSB"/"USB"` |
| `mr.get_vol()` / `mr.set_vol(v)` | 0~63 | |
| `mr.get_rssi()` | dBµV | |
| `mr.get_snr()` | dB | |
| `mr.seek(dir)` | Hz | `1` 다음 방송, `-1` 이전 (FM/AM만) |
| `mr.get_step()` | Hz | 모드에 맞는 스텝 |
| `mr.set_step(v)` | Hz | Hz 값 또는 표 인덱스 |
| `mr.get_bw()` / `mr.set_bw(idx)` | 인덱스 | 모드별 대역폭 표 |
| `mr.get_bfo()` / `mr.set_bfo(hz)` | Hz | −5000~5000, SSB에서만 적용 |
| `mr.scan_ats()` | 저장한 개수 | 현재 대역을 훑어 프리셋에 저장(끝날 때까지 블록) |
| `mr.get_mute()` / `mr.set_mute(bool)` | bool | |
| `mr.get_agc()` / `mr.set_agc(idx)` | −1~26 | −1 = AUTO |
| `mr.get_avc()` / `mr.set_avc(db)` | 12~90 | |
| `mr.get_softmute()` / `mr.set_softmute(db)` | 0~63 | |
| `mr.get_deemph()` / `mr.set_deemph(v)` | 75 또는 50 | `75`, `50`, `true`, `false` |
| `mr.get_stereo()` / `mr.set_stereo(bool)` | bool | `false` = 강제 모노 |
| `mr.get_rds()` | PS, RT 또는 `nil` | FM RDS |
| `mr.get_batt()` | mV, % 또는 `nil` | |

### 프리셋

| 함수 | 설명 |
|---|---|
| `mr.preset_count()` | 전체 칸 수(32), 사용 중인 개수 |
| `mr.preset_get(i)` | `{hz=, band=, mode=, name=}` 또는 `nil` (i는 1부터) |
| `mr.preset_save(i, name)` | 현재 주파수를 i번 칸에 저장(이름 생략 가능) |
| `mr.preset_recall(i)` | i번 칸 호출, 이동한 Hz 반환 |

### SI4732 프로퍼티

| 함수 | 권한 | 설명 |
|---|---|---|
| `mr.si_get_prop(prop)` | 일반 | 16비트 프로퍼티 읽기, 실패 시 `nil` |
| `mr.si_set_prop(prop, val)` | **Root** | 0~65535. AN332 프로퍼티 직접 쓰기 |

### 표시·시스템

| 함수 | 권한 | 설명 |
|---|---|---|
| `mr.get_brightness()` | 일반 | 10~100 % |
| `mr.set_brightness(pct)` | **Root** | 백라이트 PWM |
| `mr.get_theme()` / `mr.set_theme(0/1)` | 일반 | 0 = Light, 1 = Dark |
| `mr.save_settings()` | **Root** | 지금 값을 플래시에 즉시 저장 |
| `mr.power_off()` | **Root** | 앰프·라디오·백라이트를 내린다 |

---

## 4. 화면 (실행형 애드온만)

`mr.clear/rect/...` 는 실행형에서만 동작한다. 백그라운드형이 부르면
`nil, "app only"` 를 돌려주고 아무 것도 그리지 않는다(토스트는 된다).

| 함수 | 설명 |
|---|---|
| `mr.clear(color)` | 화면 채우기(색 생략 시 테마 배경) |
| `mr.rect(x, y, w, h, color, r)` | 사각형. `r` > 0 이면 둥근 모서리 |
| `mr.text(x, y, s, color, size)` | 글자. size 8/10/12/15/30 → 작은 글자부터 큰 숫자까지 |
| `mr.line(x1, y1, x2, y2, color)` | 직선 |
| `mr.circle(cx, cy, r, color)` / `mr.fill_circle(...)` | 원 |
| `mr.pixel(x, y, color)` | 점 |
| `mr.toast(msg)` | 화면 아래에 잠깐 뜨는 알림(모든 애드온 가능) |
| `mr.flush()` | 그린 부분을 패널로 보낸다 |

그리기는 애드온 스레드가 하고, UI 스레드는 그동안 메인 화면을 그리지 않는다.
`mr.flush()` 를 주기적으로 불러야 화면이 갱신된다.

```
mr.COLOR_BG, COLOR_CARD, COLOR_CHIP, COLOR_TEXT, COLOR_TEXT2, COLOR_TEXT3,
COLOR_ACCENT, COLOR_LINE, COLOR_TRACK, COLOR_GREEN, COLOR_ORANGE, COLOR_RED,
COLOR_WHITE, COLOR_BLACK
mr.SCREEN_W (320), mr.SCREEN_H (170)
mr.rgb(r, g, b)  → RGB565 정수
```

---

## 5. 입력·시간

| 함수 | 설명 |
|---|---|
| `mr.poll_input()` | `"left"`, `"right"`, `"click"`, `"long"`, 없으면 `nil`. 두 번째 값은 회전 방향 ±1. **기다리지 않는다** |
| `mr.millis()` | 부팅 후 경과 ms |
| `mr.sleep(ms)` | 잠자기(최대 600000). 그동안 다른 작업은 계속 돈다 |
| `mr.exit()` | 애드온 종료(백그라운드형은 스스로 끄기) |
| `mr.log(msg)` | `/flash/addons/<이름>.log` 에 `초.밀리초 메시지` 로 덧붙임 |

**길게 누르기(hold)는 언제나 애드온을 닫는다.** `poll_input()` 이 `"long"` 을
돌려준 뒤 정리할 틈은 있지만, 그 뒤에는 강제로 종료된다.

실행형 뼈대:

```lua
-- @type app
-- @name My app

while true do
  mr.clear(mr.COLOR_BG)
  mr.text(10, 10, "RSSI " .. mr.get_rssi(), mr.COLOR_TEXT, 15)
  mr.flush()

  local ev = mr.poll_input()
  if ev == "long" then mr.exit() end
  if ev == "click" then mr.set_band((mr.get_band() + 1) % 14) end
  mr.sleep(200)
end
```

백그라운드 뼈대:

```lua
-- @type background
-- @name Band watch
-- @interval 500

local last = nil

function on_tick()
  local rssi = mr.get_rssi()
  if last and math.abs(rssi - last) >= 6 then
    mr.toast("signal " .. rssi .. " dBuV")
    mr.log(string.format("%d Hz rssi %d", mr.get_freq(), rssi))
  end
  last = rssi
end
```

백그라운드형은 애드온 목록에서 클릭으로 켜고 끈다(`BG ON` / `BG OFF`).
켜 둔 상태는 `/flash/addons/.enabled` 에 남아 다음 부팅에서도 이어진다.

---

## 6. 파일

경로는 `/flash` 기준 상대 경로(`"addons/x.lua"`) 또는 절대 경로(`"/flash/addons/x.lua"`).
`..` 로 `/flash` 밖을 나가면 오류다.

| 함수 | 설명 |
|---|---|
| `mr.fs_list([dir])` | `{{name=, size=, dir=, lua=}, ...}` (기본 `addons`) |
| `mr.fs_read(path)` | 문자열 (최대 32 KiB) |
| `mr.fs_write(path, data)` | 새로 쓰기, `true`/`false` |
| `mr.fs_append(path, data)` | 덧붙이기 |
| `mr.fs_size(path)` | 바이트, 없으면 −1 |
| `mr.fs_remove(path)` | 삭제 |
| `mr.fs_mkdir(path)` | 폴더 만들기 |

일반 권한에서는 `/flash/addons` 안쪽만, Root 에서는 `/flash` 전체.
`.trust`, `.enabled` 는 항상 Root 전용이다.

---

## 7. GPIO · I²C (Root 전용)

확장 모듈을 붙일 때 쓴다. 보드가 이미 쓰는 핀은 **안전 가드**로 막는다.

```lua
-- @type app
-- @name SHT sensor probe

function main()
  mr.gpio_mode(23, "in")            -- 23번을 입력으로
  mr.gpio_mode(22, "out")
  mr.gpio_write(22, 1)

  local ok = mr.i2c_write(0x44, {0x24, 0x00})   -- 예: SHT4x 측정 명령
  mr.sleep(20)
  local raw = mr.i2c_read(0x44, 6)              -- 6바이트
  mr.toast("read " .. #raw .. " bytes")
end
```

| 함수 | 설명 |
|---|---|
| `mr.gpio_mode(pin, mode)` | `"in"`, `"out"`, `"pullup"` |
| `mr.gpio_read(pin)` | 0/1, 실패 시 `nil` |
| `mr.gpio_write(pin, val)` | `true`/`false` |
| `mr.i2c_write(addr, bytes)` | `addr` 0x08~0x77, 1~32바이트 |
| `mr.i2c_read(addr, len)` | 문자열(바이너리), 1~32바이트 |

**막힌 핀** (호출하면 `nil, "<pin> is reserved on this board"`):

| 용도 | GPIO |
|---|---|
| 부팅 스트래핑 · 부트 버튼 | 0, 3, 45, 46 |
| 엔코더 A/B/버튼 | 1, 2, 21 |
| 오디오 뮤트 · 배터리 ADC · 앰프 | 3, 4, 10 |
| LCD 제어 · 데이터 · 백라이트 | 5, 6, 7, 8, 9, 38 ~ 48 |
| SI4732 I²C/리셋/LDO | 15, 16, 17, 18 |
| USB (D-/D+) | 19, 20 |
| SPI 플래시 · OPI PSRAM | 26 ~ 37 |

쓸 수 있는 빈 핀: **11, 12, 13, 14, 22, 23, 24, 25**.
I²C 는 `0x11`(SI4732) 을 막는다. SI4732 는 `mr.si_*` 로 다룬다.

> Root 기능은 하드웨어를 직접 만질 수 있으므로, 잘못 쓰면 라디오가 응답하지
> 않을 수 있다(전원 재투입으로 복구). 확장 모듈을 붙일 때만 켜 두는 것을 권장한다.

---

---

## 8. Wi-Fi · HTTP (일반 권한)

Root 없이도 쓸 수 있다. Wi-Fi 연결 자체는 메뉴 ▸ Network 에서 하거나,
저장된 AP가 있으면 부팅 때 자동으로 붙는다.

| 함수 | 설명 |
|---|---|
| `mr.wifi_status()` | `{ enabled, connected, state, ssid, ip, rssi }` 테이블 |
| `mr.http_get(url [, timeout_ms])` | HTTP/HTTPS GET. 본문(최대 32 KiB)과 상태 코드를 돌려준다. 실패하면 `nil, 오류` |

```lua
local w = mr.wifi_status()
if not w.connected then
  mr.toast("Wi-Fi not connected")
  return
end

local body, code = mr.http_get("http://example.com/", 5000)
if body ~= nil then
  mr.log(string.format("%d %d bytes", code, #body))
end
```

- `timeout_ms` 기본 8000, 1000~30000 으로 잘린다.
- HTTPS는 ESP-IDF 인증서 번들로 검증한다.
- 응답이 32 KiB를 넘으면 그만큼만 받고 끝낸다(메모리 보호).

---

## 9. 키보드 입력 (실행형 애드온만)

| 함수 | 설명 |
|---|---|
| `mr.input_text(title [, initial [, password]])` | 공용 QWERTY 키보드를 띄우고 입력을 기다린다. `password`가 true면 `*`로 가린다. 확인하면 문자열, 취소하면 `nil, "cancelled"` |

```lua
local name = mr.input_text("Station name", "KBS")
if name then
  mr.fs_write("addons/" .. name .. ".txt", "saved")
end
```

- 화면은 320×170, 엔코더로 조작한다: 돌리기 = 이동, 짧게 = 입력,
  길게 = 지우기. `Shift`/`123` 레이어, `space`, `.`, `OK`, `X` 키가 있다.
- 백그라운드형(`@type background`)은 화면을 가질 수 없으므로 호출이 거부된다.
- 최대 120초 기다린다. 그동안 UI와 라디오는 계속 돈다.

---

## 10. 동작 방식(참고)

- 애드온은 각각 pthread 로 돌고, 우선순위는 UI(100)보다 낮은 120 이다.
- UI 스레드는 30 fps 로 그리고, 애드온이 화면을 점유하면 그리기를 멈춘다.
  프레임버퍼는 뮤텍스로 보호한다.
- 애드온이 오류로 끝나면 첫 줄을 토스트로 보여 주고 시리얼에 `lua[이름]: ...` 을 남긴다.
- 실행형은 한 번에 하나, 백그라운드형은 최대 4개까지 동시에 돈다.
