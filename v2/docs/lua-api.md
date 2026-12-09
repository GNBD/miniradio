# miniradio v2 — Lua 애드온 API (`mr` 모듈)

`/flash/addons/*.lua` 를 Lua 5.4.7 로 실행한다. 애드온은 `mr` 테이블 하나로
라디오·화면·입력·파일을 다루고, `Root` 를 켜면 SI4732 프로퍼티·GPIO·I²C 까지
만질 수 있다.

- 화면: 320×170 RGB565, 좌표는 픽셀, 색은 `mr.COLOR_*` 또는 `mr.rgb(r,g,b)`
- 애드온 하나 = FreeRTOS 태스크 하나. 라디오와 UI 는 계속 돈다.
- Lua 힙과 태스크 스택은 **PSRAM** 에서 잡는다 (내부 SRAM·Wi-Fi/BLE 공존 보호).
- 스크립트 파일 상한 32 KiB, 백그라운드 서비스는 최대 4개.

---

## 1. 애드온 파일

```lua
-- @type app
-- @name Signal meter

function main()
  ...
end
```

| 헤더 | 뜻 |
|---|---|
| `-- @type app` | **실행형**. Add-ons/파일 관리자에서 고르면 전체 화면으로 실행 |
| `-- @type background` (별칭 `service`) | **백그라운드형**. 켜 두면 `on_tick()` 이 주기적으로 실행 |
| `-- @name 이름` | 목록에 보일 이름 (없으면 파일 이름) |
| `-- @interval 500` | 백그라운드 `on_tick()` 주기(ms). 기본 250, 50~60000 |

- `@type` 이 없어도 `on_tick` 함수가 있으면 백그라운드형으로 본다.
- 실행형은 본문을 먼저 실행하고, 전역 `main` 이 함수면 이어서 한 번 부른다.
- 백그라운드형은 본문에서 함수를 정의한 뒤 `on_tick()` 만 반복 호출된다.

### 넣는 법

1. **USB-Serial/JTAG 콘솔** — 터미널에서:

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

   - `mrls [dir]` : 목록, `mrdel <path>` : 삭제
   - `mrscreen files|addons|lang|radio|menu` : 해당 화면 열기(개발용)
   - 경로는 `/flash` 밖으로 나갈 수 없다.
2. **파일 관리자** (Settings ▸ Files): 폴더 이동, `.lua` 실행, 이름 변경, 삭제.
3. 첫 부팅 때 `signal.lua`, `morse.lua`, `watch.lua` 가 자동으로 만들어진다.

---

## 2. 권한 — `Unknown sources` 와 `Root`

두 토글은 Settings ▸ Add-ons 에 있고 NVS 에 저장된다.

| 단계 | 동작 |
|---|---|
| `Unknown sources` OFF | 펌웨어가 심은 예제(첫-party)만 실행. 다른 `.lua` 는 `Unknown sources is off` 토스트와 함께 차단 |
| `Unknown sources` ON, `Root` OFF | 모든 애드온 실행 + 상태 읽기 + 기본 라디오 제어 + 화면/입력 + `/flash/addons` 파일 I/O |
| `Root` ON | 위 전부 + `si_set_prop`, GPIO, I²C, 밝기, 설정 저장, 전원, `/flash` 전체 쓰기 |

- 첫-party 판정은 `/flash/addons/.trust` 의 CRC 목록과 파일 CRC 비교.
- Root 전용 API 를 부르면 `nil, "root required: <api>"` 를 돌려주고 토스트를 띄운다. 스크립트는 계속 실행된다.
- **eFuse·Secure Boot·Flash Encryption 은 API 로도 열지 않는다.**

---

## 3. 라디오 (일반 권한)

| 함수 | 반환 | 설명 |
|---|---|---|
| `mr.get_freq()` | Hz | 현재 주파수 |
| `mr.set_freq(hz)` | Hz | 대역 안으로 자름 |
| `mr.get_band()` | 인덱스, 이름 | 예: `0, "VHF"` |
| `mr.get_band_name()` | 문자열 | |
| `mr.set_band(idx)` | 인덱스, 이름 | 그 대역의 마지막 주파수로 이동 |
| `mr.get_mode()` | 인덱스, 배지 | `0,"FM" 1,"AM" 2,"LSB" 3,"USB"` |
| `mr.set_mode(v)` | 인덱스, 배지 | 숫자 또는 `"FM"/"AM"/"LSB"/"USB"` |
| `mr.get_vol()` / `mr.set_vol(v)` | 0~63 | |
| `mr.get_rssi()` / `mr.get_snr()` | dBµV / dB | |
| `mr.seek(dir)` | Hz | `true` 다음, `false` 이전 |
| `mr.get_step()` / `mr.set_step(v)` | Hz | Hz 값 또는 표 인덱스 |
| `mr.get_bw()` / `mr.set_bw(idx)` | 인덱스 | 모드별 대역폭 표 |
| `mr.get_bfo()` / `mr.set_bfo(hz)` | ±5000 Hz | SSB 에서만 적용 |
| `mr.scan_ats()` | 저장 개수 | FM 대역 자동 저장(끝날 때까지 블록) |
| `mr.get_mute()` / `mr.set_mute(b)` | bool | |
| `mr.get_agc()` / `mr.set_agc(idx)` | −1~26 | −1 = AUTO |
| `mr.get_avc()` / `mr.set_avc(db)` | 12~90 | |
| `mr.get_softmute()` / `mr.set_softmute(db)` | 0~63 | |
| `mr.get_deemph()` / `mr.set_deemph(v)` | 75 또는 50 | `75`, `50`, `true`, `false` |
| `mr.get_stereo()` / `mr.set_stereo(b)` | bool | `false` = 모노 고정 |
| `mr.get_rds()` | PS, RT 또는 nil | FM RDS |
| `mr.get_batt()` | mV, % 또는 nil | |

### 프리셋

| 함수 | 설명 |
|---|---|
| `mr.preset_count()` | 전체 칸 수, 사용 중인 개수 |
| `mr.preset_get(i)` | `{hz=, band=, mode=, name=}` 또는 nil (i는 1부터) |
| `mr.preset_save(i, name)` | 현재 주파수 저장 |
| `mr.preset_recall(i)` | 호출 후 이동한 Hz |

### SI4732 / 표시·시스템

| 함수 | 권한 | 설명 |
|---|---|---|
| `mr.si_get_prop(prop)` | 일반 | 16비트 프로퍼티 읽기 |
| `mr.si_set_prop(prop, val)` | **Root** | AN332 프로퍼티 직접 쓰기 |
| `mr.get_brightness()` | 일반 | 10~100 % |
| `mr.set_brightness(pct)` | **Root** | 백라이트 |
| `mr.get_theme()` / `mr.set_theme(v)` | 일반 | 1=Black 2=White 3=Light 4=Dark 5=Green |
| `mr.save_settings()` | **Root** | 지금 값을 즉시 저장 |
| `mr.power_off()` | **Root** | 앰프·라디오·백라이트 OFF |

---

## 4. 화면 (실행형만)

| 함수 | 설명 |
|---|---|
| `mr.clear(color)` | 화면 채우기 |
| `mr.rect(x,y,w,h,color,r)` | 사각형 (`r>0` 이면 둥글게) |
| `mr.text(x,y,s,color,size)` | 글자. size 8/10~18/26+ → 작은 글자~큰 글자 |
| `mr.line(x1,y1,x2,y2,color)` | 직선 |
| `mr.circle(cx,cy,r,color)` / `mr.fill_circle(...)` | 원 |
| `mr.pixel(x,y,color)` | 점 |
| `mr.toast(msg)` | 화면 아래 알림(모든 애드온 가능) |
| `mr.flush()` | 그린 부분을 패널로 전송 |

색: `mr.COLOR_BG, COLOR_CARD, COLOR_CHIP, COLOR_TEXT, COLOR_TEXT2,
COLOR_TEXT3, COLOR_ACCENT, COLOR_LINE, COLOR_TRACK, COLOR_GREEN,
COLOR_ORANGE, COLOR_RED, COLOR_WHITE, COLOR_BLACK`
크기: `mr.SCREEN_W` (320), `mr.SCREEN_H` (170), `mr.rgb(r,g,b)`.

---

## 5. 입력·시간

| 함수 | 설명 |
|---|---|
| `mr.poll_input()` | `"left"`, `"right"`, `"click"`, `"long"`, 없으면 `nil`. 두 번째 값은 ±1. **기다리지 않는다** |
| `mr.input_text(prompt, default)` | 화면 키패드로 문자열 입력 (실행형만) |
| `mr.millis()` | 부팅 후 ms |
| `mr.sleep(ms)` | 잠자기(최대 600000). 그동안 다른 작업은 계속 돈다 |
| `mr.exit()` | 애드온 종료 |
| `mr.log(msg)` | `/flash/addons/<이름>.log` 에 덧붙임 |

**길게 누르기는 언제나 애드온을 닫는다.**

```lua
-- @type app
-- @name My app

while true do
  mr.clear(mr.COLOR_BG)
  mr.text(10, 10, "RSSI " .. mr.get_rssi(), mr.COLOR_TEXT, 15)
  mr.flush()
  local ev = mr.poll_input()
  if ev == "long" then mr.exit() end
  mr.sleep(200)
end
```

백그라운드:

```lua
-- @type background
-- @name Band watch
-- @interval 500

local last = nil
function on_tick()
  local rssi = mr.get_rssi()
  if last and math.abs(rssi - last) >= 6 then
    mr.toast("signal " .. rssi .. " dBuV")
  end
  last = rssi
end
```

켜 둔 백그라운드 서비스는 `/flash/addons/.enabled` 에 남아 다음 부팅에서도 이어진다.

---

## 6. 파일 — `/flash`

경로는 `/flash` 기준 상대 경로(`"addons/x.lua"`) 또는 `..` 없는 절대 경로.

| 함수 | 설명 |
|---|---|
| `mr.fs_list([dir])` | `{{name=, size=, dir=, lua=}, ...}` (기본 `addons`) |
| `mr.fs_read(path)` | 문자열 (최대 32 KiB) |
| `mr.fs_write(path, data[, append])` | 쓰기/덧붙이기 |
| `mr.fs_size(path)` | 바이트, 없으면 −1 |
| `mr.fs_remove(path)` | 삭제 |
| `mr.fs_mkdir(path)` | 폴더 만들기 |

일반 권한은 `/flash/addons` 안쪽만, Root 는 `/flash` 전체. `.trust`, `.enabled`
같은 점(.) 파일은 항상 Root 전용이다.

---

## 7. 네트워크 (일반 권한)

| 함수 | 설명 |
|---|---|
| `mr.wifi_status()` | `{mode="off|ap|sta", ssid=, ip=, rssi=}` |
| `mr.http_get(url[, max])` | 본문 문자열, HTTP 상태. Wi-Fi 가 꺼져 있으면 `nil, "Wi-Fi is off"` |

---

## 8. GPIO · I²C (Root 전용)

```lua
-- @type app
-- @name SHT sensor probe

function main()
  mr.gpio_mode(23, "in")
  mr.gpio_mode(22, "out")
  mr.gpio_write(22, 1)
  local ok = mr.i2c_write(0x44, {0x24, 0x00})
  mr.sleep(20)
  local raw = mr.i2c_read(0x44, 6)
  mr.toast("read " .. #raw .. " bytes")
end
```

쓸 수 있는 핀은 **11, 12, 13, 14, 22, 23, 24, 25** 뿐이다. 보드가 쓰는 핀은
`nil, "<pin> is reserved on this board"` 로 거부한다. I²C 는 `0x11`(SI4732) 을 막는다.

---

## 9. 언어팩 (`/flash/lang`)

언어팩은 데이터 전용 Lua 파일이다.

```lua
-- @lang ko
-- @name 한국어
-- @flag KR
return {
  ["Radio"] = "라디오",
  ["Settings"] = "설정",
}
```

- 기본 언어는 **영어**다. 한글은 `ko` 팩을 선택했을 때만 나온다.
  `/flash/lang/*.lua` 를 추가하면 Settings ▸ System ▸ Language 의 5×2 국기
  화면에 함께 나온다.
- 한글은 16×16 비트맵(NanumGothic 기반, OFL)으로 그린다.
- 부팅 스플래시의 진행 문구는 `boot.loading` 키를 탄다. 영어 기본값은
  `Loading...`, `ko` 팩에서는 `불러오는 중...` 이다. 언어 설정이 없거나 팩을
  읽기 전(부트 극초반)에는 영어 기본값 `Loading...` 을 그대로 쓴다.

```lua
return {
  ["boot.loading"] = "불러오는 중...",
}
```

---

## 10. 웹 파일 API (`/api/files`)

STA/AP 로 접속한 웹 UI 에서 `/flash` 를 그대로 다룬다.

| 요청 | 하는 일 |
|---|---|
| `GET /api/files?path=/flash/addons` | 폴더 목록 JSON (`name`, `dir`, `size`) |
| `POST /api/files/upload?path=/flash/addons/x.lua` | 본문을 파일로 저장 (스트리밍, 최대 256 KiB) |
| `GET /api/files/download?path=/flash/decode/cw-....txt` | 파일 내려받기 |
| `DELETE /api/files?path=/flash/addons/x.lua` | 파일/폴더 삭제 |

- `/files` 페이지에 업로드·목록·내려받기·삭제 UI 가 있다.
- `/flash/web/index.html` 이 있으면 `/` 가 기본 페이지 대신 그 파일을 서빙하고,
  `/flash/web/` 의 정적 파일은 `/web/<이름>` 으로 열린다. 즉 웹 UI 자체를
  LittleFS 로 바꿔 끼울 수 있다.

## 11. 참고

- 애드온 태스크 우선순위는 UI 보다 낮고, 앱 하나 + 백그라운드 4개까지 동시에 돈다.
- 오류로 끝나면 첫 줄을 토스트와 시리얼 로그로 남긴다.
