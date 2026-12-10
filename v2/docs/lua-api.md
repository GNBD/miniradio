# miniradio v2 — Lua 애드온 API (`mr` 모듈)

`/flash` 어디에 있든 `.lua` 파일 하나를 Lua 5.4.7 로 실행한다. 애드온은 `mr`
테이블 하나로 라디오·화면·입력·파일을 다루고, `Root` 를 켜면 SI4732
프로퍼티·GPIO·I²C 까지 만질 수 있다.

- 화면: 320×170 RGB565, 좌표는 픽셀, 색은 `mr.COLOR_*` 또는 `mr.rgb(r,g,b)`
- 애드온은 **실행형(app) 하나뿐**이다. 실행하는 동안 다른 기능(디코더·BLE·
  Wi-Fi·음원)은 멈춰 애드온이 화면과 입력을 독점하고, 끝나면 메인 라디오로
  돌아온다.
- 애드온 하나 = FreeRTOS 태스크 하나. **Lua 힙과 스크립트 버퍼는 PSRAM**,
  **태스크 스택(12 KiB, 내부 RAM 이 빠듯하면 10 KiB)은 내부 RAM** 에서 잡고
  끝날 때 전부 돌려준다. 스택을 PSRAM 에 두면 LittleFS/NVS/Wi-Fi 처럼 SPI
  플래시 캐시를 내리는 호출에서 바로 패닉하므로 내부 RAM 을 쓴다. 실행 중이
  아닐 때 애드온이 쓰는 메모리는 상태 플래그 몇 바이트뿐이다.
- 스크립트 파일 상한 64 KiB (그 이상은 Files 에서 실행되지 않는다).
- 쓸 수 있는 표준 라이브러리는 `base`, `table`, `string`, `math`, `utf8` 다.
- 한 번 실행에 8,000,000 명령까지 돈다. 넘으면 `E_BUDGET` 오류로 끝난다.

---

## 1. 애드온 파일

```lua
-- @name Signal meter

function main()
  ...
end
```

| 헤더 | 뜻 |
|---|---|
| `-- @wifi` | 네트워크가 필요하다는 선언. 실행할 때 Wi-Fi 만 살려 둔다 (7장) |
| `-- @name 이름` | 언어팩에서 쓰는 이름 (9장). 애드온은 파일 이름이 곧 이름이다 |

- 파일 본문을 먼저 실행하고, 전역 `main` 이 함수면 이어서 한 번 부른다.
- 헤더는 파일 맨 위 주석 블록에서만 읽는다. `-- @wifi` 는 그 블록 안에서
  줄 맨 앞에 있어야 인식된다.
- 상주형 진입점(`on_tick()` 같은 것)은 없다. 애드온은 실행형 하나뿐이다.

### 넣고 실행하는 법

1. **파일 관리자** (Settings ▸ Files): `/flash` 어디에든 `.lua` 를 두고, 목록에서
   그 파일을 고르면 `Run / Language pack / Back` 선택 시트가 뜬다.
   설치·이동 과정이 없다.
   - `Run` : `Unknown sources` 를 확인한 뒤 그 자리에서 실행
   - `Language pack` : `/flash/lang/<코드>.lua` 로 설치 (9장)
2. **웹 파일 API** (`/files` 페이지, `/api/addons` 목록): `.lua` 업로드 후 `Run`.
3. **USB-Serial/JTAG 콘솔** — 터미널에서:

   ```
   mrput addons/hello.lua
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
   - `mraddon <이름>.lua` : `/flash/addons/<이름>.lua` 실행
   - `mrscreen files|lang|radio|menu` : 해당 화면 열기(개발용)
   - `mrwifi [scan]` : Wi-Fi 진단, `mrcrash` : 패닉/오류 화면 경로 확인(개발용)
   - 경로는 `/flash` 밖으로 나갈 수 없다.
4. 첫 부팅 때 `signal.lua`, `morse.lua`, `waterfall.lua` 가 `/flash/addons` 에,
   `ko.lua`·`ru.lua` 언어팩 예제가 `/flash/lang` 에 자동으로 만들어진다.

---

## 2. 권한 — `Unknown sources` 와 `Root`

두 토글은 Settings ▸ Add-ons ▸ Add-on Settings 에 있고 NVS 에 저장된다.

| 단계 | 동작 |
|---|---|
| `Unknown sources` OFF | 펌웨어가 심은 예제(첫-party)만 실행. 다른 `.lua` 는 `Unknown sources is off` 토스트와 함께 차단 |
| `Unknown sources` ON, `Root` OFF | 모든 애드온 실행 + 상태 읽기 + 기본 라디오 제어 + 화면/입력 + `/flash/addons` 목록·읽기 |
| `Root` ON | 위 전부 + `si_set_prop`, GPIO, I²C, 밝기, 설정 저장, 전원, `/flash` 전체 읽기 |

- 첫-party 판정은 `/flash/addons/.trust` 의 CRC 목록과 파일 CRC 비교.
- Root 전용 API 를 부르면 `nil, "root required: <api>"` 를 돌려주고
  `Root required` 토스트를 띄운다. 스크립트는 계속 실행된다.
- 점(`.`)으로 시작하는 파일과 `/flash/addons` 밖 경로는 Root 전용이다.
- **eFuse·Secure Boot·Flash Encryption 은 API 로도 열지 않는다.** 어떤 함수도
  그쪽을 건드리지 않는다.

---

## 3. 라디오 (일반 권한)

| 함수 | 반환 | 설명 |
|---|---|---|
| `mr.get_freq()` | Hz | 현재 주파수 |
| `mr.set_freq(hz)` | Hz | 현재 대역 안으로 잘라 이동 |
| `mr.get_band()` | 인덱스, 이름 | 예: `0, "VHF"` |
| `mr.get_band_name()` | 문자열 | |
| `mr.set_band(idx)` | 인덱스, 이름 | 그 대역의 마지막 주파수로 이동 |
| `mr.get_mode()` | 인덱스, 배지 | `0,"FM" 1,"AM" 2,"LSB" 3,"USB"` |
| `mr.set_mode(v)` | 인덱스, 배지 | 숫자 또는 `"FM"/"AM"/"LSB"/"USB"` |
| `mr.get_vol()` / `mr.set_vol(v)` | 0~63 | |
| `mr.get_rssi()` / `mr.get_snr()` | dBµV / dB | 아직 측정 전이면 0 |
| `mr.seek(dir)` | Hz | `true` 다음, `false` 이전. 탐색 중이면 `nil, "seek busy"` |
| `mr.get_step()` / `mr.set_step(v)` | Hz | Hz 값 또는 표 인덱스 |
| `mr.get_bw()` / `mr.set_bw(idx)` | 인덱스 | 모드별 대역폭 표 |
| `mr.get_bfo()` / `mr.set_bfo(hz)` | ±5000 Hz | SSB 에서만 적용 |
| `mr.scan_ats()` | 저장 개수 | FM 대역 자동 저장(끝날 때까지 블록). FM 이 아니면 `nil, "FM only"`, 시간 초과면 `nil, "timeout"` |
| `mr.get_mute()` / `mr.set_mute(b)` | bool | |
| `mr.get_agc()` / `mr.set_agc(idx)` | −1 = AUTO, 0~26 (FM) / 0~37 (AM·SSB) | 고정 이득 (AGC OFF) |
| `mr.get_avc()` / `mr.set_avc(db)` | 12~90 | |
| `mr.get_softmute()` / `mr.set_softmute(db)` | 0~63 | |
| `mr.get_deemph()` / `mr.set_deemph(v)` | 75 또는 50 | `75`, `50`, `true`, `false` |
| `mr.get_stereo()` / `mr.set_stereo(b)` | bool | `false` = 모노 고정 |
| `mr.get_rds()` | PS, RT | FM 이 아니거나 PS 를 못 받았으면 `nil, nil` |
| `mr.get_batt()` | mV, % | 배터리를 못 읽으면 `nil` |

### 프리셋

| 함수 | 설명 |
|---|---|
| `mr.preset_count()` | 전체 칸 수, 사용 중인 개수 |
| `mr.preset_get(i)` | `{hz=, band=, mode=, name=}` 또는 nil (i는 1부터) |
| `mr.preset_save(i, name)` | 현재 주파수 저장 (name 은 생략 가능) |
| `mr.preset_recall(i)` | 호출 후 이동한 Hz, 빈 칸이면 nil |

### SI4732 / 표시·시스템

| 함수 | 권한 | 설명 |
|---|---|---|
| `mr.si_get_prop(prop)` | 일반 | 16비트 프로퍼티 읽기 (라디오 미감지면 nil) |
| `mr.si_set_prop(prop, val)` | **Root** | AN332 프로퍼티 직접 쓰기 → bool |
| `mr.get_brightness()` | 일반 | 10~100 % |
| `mr.set_brightness(pct)` | **Root** | 백라이트 (10~100 으로 자름) |
| `mr.get_theme()` / `mr.set_theme(v)` | 일반 | 아래 표 참고 |
| `mr.save_settings()` | **Root** | 지금 값을 즉시 저장 (플래시 쓰기는 메인 루프가 한다) |
| `mr.power_off()` | **Root** | 앰프·라디오·백라이트 OFF |

테마 번호: `0`(또는 `3`) Light, `1` Black, `2` White, `4` Dark, `5` Green,
`7` Blue, `8` Amber, `9` Coral. `6` 은 커스텀 레이아웃 전용이라 애드온에서는
거부한다.

---

## 4. 화면 (실행형 전용)

| 함수 | 설명 |
|---|---|
| `mr.clear(color)` | 화면 채우기 |
| `mr.rect(x,y,w,h,color[,r])` | 사각형 (`r>0` 이면 둥글게) |
| `mr.text(x,y,s,color[,size])` | 글자. 왼쪽 위 기준, 배경은 화면 배경색 |
| `mr.line(x1,y1,x2,y2,color)` | 직선 |
| `mr.circle(cx,cy,r,color)` / `mr.fill_circle(cx,cy,r,color)` | 원 |
| `mr.pixel(x,y,color)` | 점 |
| `mr.toast(msg)` | 화면 아래 알림 (그리기 권한 없이도 됨) |
| `mr.flush()` | 그린 부분을 패널로 전송 |

`size`: `8` 이하 = 작은 글자(8px), `26` 이상 = 큰 글자(32px), 그 사이는 보통
글자(16px). 기본값은 15(보통 글자).

색: `mr.COLOR_BG, COLOR_CARD, COLOR_CHIP, COLOR_TEXT, COLOR_TEXT2,
COLOR_TEXT3, COLOR_ACCENT, COLOR_LINE, COLOR_TRACK, COLOR_GREEN,
COLOR_ORANGE, COLOR_RED, COLOR_WHITE, COLOR_BLACK`
크기: `mr.SCREEN_W` (320), `mr.SCREEN_H` (170), `mr.rgb(r,g,b)`.

애드온은 화면 소유 태스크가 아니다. 그리기 호출은 큐에 쌓이고 메인 루프가
실제로 그리므로, 한 프레임을 그린 뒤에는 `mr.flush()` 를 부르고 잠깐 쉬어
주는 편이 좋다.

---

## 5. 입력·시간

| 함수 | 설명 |
|---|---|
| `mr.poll_input()` | `"left"`, `"right"`, `"click"`, `"long"`, 없으면 `nil`. 두 번째 값은 좌우이면 −1/+1, 나머지는 0. **기다리지 않는다** |
| `mr.input_text(prompt[, default])` | 펌웨어 공용 4×10 쿼티 키보드로 문자열 입력. 확정하면 문자열, 길게 누르거나 60초가 지나면 `nil` |
| `mr.millis()` | 부팅 후 ms |
| `mr.sleep(ms)` | 잠자기(최대 600000). 그동안 다른 작업은 계속 돈다 |
| `mr.exit()` | 애드온 종료 |
| `mr.log(msg)` | 시리얼 로그에 남긴다 (`addon: <파일>: <msg>`) |

`mr.input_text` 는 펌웨어가 쓰는 그 키보드다: 4행 10열 쿼티(`1234567890`,
`qwertyuiop`, `asdfghjkl-`, `zxcvbnm._/`), 소문자/대문자(`aA`), 기호(`!@#`),
DEL, SPC, OK, 길게 누르면 취소. 입력 길이는 64자까지다.

**길게 누르기는 언제나 애드온을 닫는다.** (키보드가 떠 있을 때는 그 키보드를
먼저 취소한다.)

```lua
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

이름을 하나 물어보고 화면에 쓰는 예:

```lua
-- @name Ask a name

function main()
  local name = mr.input_text("CALLSIGN", "")
  mr.clear(mr.COLOR_BG)
  mr.text(20, 60, name or "(cancelled)", mr.COLOR_TEXT, 15)
  mr.flush()
  mr.sleep(3000)
end
```

---

## 6. 파일 — `/flash` (읽기 전용)

경로는 `/flash` 기준 상대 경로(`"addons/x.lua"`) 또는 `/flash/...` 절대 경로.
`..` 로 `/flash` 밖으로 나갈 수 없다.

| 함수 | 설명 |
|---|---|
| `mr.fs_list([dir])` | `{{name=, size=, dir=, lua=}, ...}` (기본 `addons`) |
| `mr.fs_read(path)` | 문자열 (최대 64 KiB), 실패하면 `nil, "read failed"` |
| `mr.fs_size(path)` | 바이트, 없으면 −1 |
| `mr.fs_write(path, data[, append])` | 항상 `nil, "read-only add-on"` |
| `mr.fs_append(path, data)` | 위와 같음 |
| `mr.fs_remove(path)` | 위와 같음 |
| `mr.fs_mkdir(path)` | 위와 같음 |

애드온 자신의 스택이 PSRAM 에 있어 실행 중 플래시 쓰기가 금지돼 있다. 그래서
**애드온은 `/flash` 를 읽기만 한다.** 파일을 만들거나 고치는 일은 웹 파일
API(11장)나 파일 관리자에서 한다. 일반 권한은 `/flash/addons` 안쪽만, Root 는
`/flash` 전체를 읽는다.

---

## 7. 네트워크

| 함수 | 설명 |
|---|---|
| `mr.wifi_on([ "sta" \| "ap" ])` | Wi-Fi 를 켠다. `"ap"` 면 AP, 생략하면 STA. 저장된 AP 가 있으면 그중 가장 센 쪽으로 붙고, 없으면 AP 로 연다. 성공 여부(bool) 반환 |
| `mr.wifi_off()` | 끄기 (항상 `true`) |
| `mr.wifi_status()` | `{mode="off"\|"ap"\|"sta", ssid=, ip=, rssi=}` |
| `mr.http_get(url[, max])` | 본문 문자열, HTTP 상태, 실패 사유. Wi-Fi 가 꺼져 있으면 `nil, "Wi-Fi is off"` |

- `max` 는 본문 상한(기본 4096, 64~16384 로 자름).
- 세 번째 값은 성공이면 `nil`, 실패면 `"open failed (-1)"`, `"http 404"`,
  `"empty body"` 같은 짧은 사유다. 두 값만 받아 쓰던 스크립트도 그대로 돈다.
- `http_get` 은 URL 을 그대로 쓴다. `https://` 는 인증서 번들로 검증하고,
  TLS 버퍼는 PSRAM 에서 잡는다.

애드온은 기본적으로 **독점 모드**로 돌기 때문에 Wi-Fi·BLE 가 꺼진 상태에서
시작한다. 파일 맨 위에 `-- @wifi` 를 선언하면 실행할 때 Wi-Fi 만 켜 두고(저장된
AP 자동 연결, 없으면 AP), 실행 중에 `mr.wifi_on()` / `mr.wifi_off()` 로 직접
다룰 수도 있다. 애드온이 끝나면 실행 전 상태로 되돌린다.

```lua
-- @name Weather line
-- @wifi

function main()
  mr.wifi_on("sta")
  local body, code, why = mr.http_get("http://example.com/now.txt", 256)
  mr.clear(mr.COLOR_BG)
  mr.text(10, 20, tostring(code) .. " " .. (why or "ok"), mr.COLOR_TEXT, 15)
  mr.text(10, 40, body or "-", mr.COLOR_TEXT2, 10)
  mr.flush()
  mr.sleep(5000)
end
```

---

## 8. 오디오 (I²S · 인터넷 라디오)

애드온이 직접 I²S 핀을 열고 MP3 스트림을 재생할 수 있다. 파이프라인만
펌웨어가 제공하고 핀·URL·볼륨은 스크립트가 정한다.

| 함수 | 설명 |
|---|---|
| `mr.i2s_setup(bclk, lrck, din[, mclk, rate])` | I²S 송신 초기화. `mclk` 는 −1 이면 없음, `rate` 기본 44100 → bool |
| `mr.audio_play(url)` | HTTP/HTTPS MP3 스트림(ICECAST 포함) 재생 시작 → bool |
| `mr.audio_stop()` | 재생 정지 |
| `mr.audio_volume(pct)` | 0~100 |
| `mr.audio_active()` | 재생 중이면 `true` |

```lua
-- @name Stream test
-- @wifi

function main()
  mr.wifi_on("sta")
  if not mr.i2s_setup(15, 16, 17) then
    mr.toast("I2S ERR")
    return
  end
  if not mr.audio_play("http://example.com/stream.mp3") then
    mr.toast("PLAY ERR")
    return
  end
  mr.audio_volume(70)
  for i = 1, 30 do
    if not mr.audio_active() then break end
    mr.sleep(1000)
  end
  mr.audio_stop()
end
```

애드온이 끝나면 재생과 I²S 는 자동으로 정리된다.

---

## 9. GPIO · I²C (Root 전용)

```lua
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

| 함수 | 설명 |
|---|---|
| `mr.gpio_mode(pin, mode)` | `"out"`, `"in"`, `"pullup"` |
| `mr.gpio_read(pin)` | 0 또는 1 |
| `mr.gpio_write(pin, v)` | `true`/`false`, `1`/`0` |
| `mr.i2c_write(addr, {b1, b2, ...})` | 1~32 바이트 → bool |
| `mr.i2c_read(addr, len)` | 1~32 바이트 문자열, 실패하면 `nil, "i2c read failed"` |

쓸 수 있는 핀은 **11, 12, 13, 14, 22, 23, 24, 25** 뿐이다. 보드가 쓰는 핀은
`nil, "<pin> is reserved on this board"` 로 거부한다. I²C 주소는 `0x08`~`0x77`
이고 `0x11`(SI4732) 은 막는다.

---

## 10. 언어팩 (`/flash/lang`)

언어팩은 데이터 전용 Lua 파일이다. 화면 문자열 키를 그 언어 글로 바꿔 준다.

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
  화면에 함께 나온다. 키가 없는 항목은 영어로 떨어진다.
- 파일 관리자에서 `.lua` 를 고르고 **Language pack** 을 누르면 헤더의
  `-- @lang <코드>` (없으면 파일 이름)를 코드로 `/flash/lang/<코드>.lua` 에
  설치한다. 같은 코드가 있으면 덮어쓴다.
- 한글은 16×16 비트맵(NanumGothic 기반, OFL)으로 그린다.
- 부팅 스플래시의 진행 문구는 `boot.loading` 키를 탄다. 영어 기본값은
  `Loading...`, `ko` 팩에서는 `불러오는 중...` 이다. 언어 설정이 없거나 팩을
  읽기 전(부트 극초반)에는 영어 기본값 `Loading...` 을 그대로 쓴다.

---

## 11. 웹 파일 API (`/api/files`)

STA/AP 로 접속한 웹 UI 에서 `/flash` 를 그대로 다룬다. 애드온이 `/flash` 에
쓸 수 없으므로 파일을 올리고 고치는 일은 이 API 로 한다.

| 요청 | 하는 일 |
|---|---|
| `GET /api/files?path=/flash/addons` | 폴더 목록 JSON (`name`, `dir`, `size`) |
| `POST /api/files/upload?path=/flash/addons/x.lua` | 본문을 파일로 저장 (스트리밍, 최대 256 KiB) |
| `GET /api/files/download?path=/flash/decode/x.txt` | 파일 내려받기 |
| `DELETE /api/files?path=/flash/addons/x.lua` | 파일/폴더 삭제 |
| `POST /api/files/mkdir?path=/flash/newdir` | 폴더 만들기 |
| `POST /api/files/copy?src=/flash/a.txt&dst=/flash/sub` | 폴더로 복사 |
| `POST /api/files/move?src=/flash/a.txt&dst=/flash/sub` | 폴더로 이동/이름 변경 |
| `GET /api/addons` | `/flash/addons` 의 `.lua` 목록 (`file`, `name`, `trusted`) |
| `POST /api/addons/upload?name=x.lua` | 애드온 업로드 (최대 64 KiB) |
| `POST /api/addons/run?file=x.lua` | 실행 (메인 루프에 요청만 넣고 바로 응답) |
| `POST /api/addons/delete?file=x.lua` | 삭제 |

- `/files` 페이지에 업로드·목록·내려받기·삭제 UI 가 있다.
- `/flash/web/index.html` 이 있으면 `/` 가 기본 페이지 대신 그 파일을 서빙하고,
  `/flash/web/` 의 정적 파일은 `/web/<이름>` 으로 열린다. 즉 웹 UI 자체를
  LittleFS 로 바꿔 끼울 수 있다.
- 예전 펌웨어가 남긴 `wifi.txt` 는 목록에도 내려받기에도 나오지 않는다.
  Wi-Fi 저장 목록은 지금은 NVS 에만 있다.

---

## 12. 참고

- 애드온 태스크는 우선순위가 UI 메인 루프와 같고, 한 번에 하나만 돈다.
  화면 그리기는 메인 루프가 대신 처리하므로 그리는 중에도 입력이 밀리지 않는다.
- 실행 중에는 디코더·BLE·Wi-Fi·음원 스트림을 멈춘다(`-- @wifi` 예외).
- 실행을 시작할 때 Wi-Fi/BLE 를 내린 뒤 50 ms 쉬고 Lua 태스크를 띄운다.
  태스크 스택은 내부 RAM 12 KiB(실패 시 10 KiB)라, 독점 모드 진입으로 내부
  RAM 이 회수된 뒤에 잡힌다.
- 스크립트는 `addons_run_path()` 가 한 번만 읽어 CRC·`-- @wifi` 검사에 쓰고
  그 버퍼를 그대로 태스크에 넘긴다(태스크가 플래시를 다시 읽지 않는다).
- 끝나거나 길게 눌러 나가면 Lua 상태·태스크 스택·스크립트 버퍼를 모두
  해제하고 메인 라디오 화면으로 돌아간다.
- 오류로 끝나면 첫 줄을 토스트와 시리얼 로그(`addon: <파일>: ...`)로 남긴다.
  문법 오류는 `E_SYNTAX: ...`, 실행 오류는 `E_RUNTIME: ...` 로 표시된다.
