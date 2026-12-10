/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Add-on loader: /flash 어디에 있든 .lua 하나를 실행형 앱으로 실행한다.
 *
 *  - 실행형(app)만 지원한다. 백그라운드 상주 애드온은 없다.
 *  - 실행 중이 아닐 때 이 모듈이 점유하는 RAM 은 상태 변수 몇 바이트뿐이다
 *    (Lua VM/태스크 스택/스크립트 버퍼는 실행 시에만 할당하고 전부 해제).
 *  - 실행하는 동안에는 독점 모드로 들어간다: 디코더/BLE/Wi-Fi 를 멈추고
 *    (스크립트가 -- @wifi 를 선언했으면 Wi-Fi 만 허용) 애드온만 단독 실행.
 *  - 종료하면(짧게: 스크립트 종료, 길게: 강제 종료) 자원을 회수하고
 *    메인 라디오 화면으로 돌아간다.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "lauxlib.h"

#include "display.h"
#include "ui.h"
#include "app.h"
#include "flashfs.h"
#include "lang.h"
#include "lua_mr.h"
#include "addons.h"
#include "ui_queue.h"
#include "audio_stream.h"
#include "ble.h"
#include "wifi.h"

static const char *TAG = "addons";

#define ADDON_DIR   "addons"
#define TRUST_FILE  "addons/.trust"
/* Lua 태스크 스택은 내부 RAM 에서 잡는다. PSRAM 스택은 SPI 플래시 캐시를
   내리는 호출(flashfs/LittleFS, NVS, Wi-Fi)과 같이 쓸 수 없다: 이 빌드는
   CONFIG_SPI_FLASH_AUTO_SUSPEND 가 꺼져 있어, 스택이 PSRAM 에 있는 태스크가
   플래시를 읽는 순간 캐시가 꺼진 채로 스택을 건드리게 되어 즉시 패닉한다.
   Lua VM·객체·바이트코드와 스크립트 버퍼는 그대로 PSRAM 을 쓴다.
   내부 RAM 이 빠듯할 때를 위해 12 KB → 10 KB 한 번만 폴백한다(6 KB 금지). */
#define ADDON_STACK_BYTES    (12 * 1024)
#define ADDON_STACK_FALLBACK (10 * 1024)

static bool s_unknown;
static bool s_root;
static volatile bool s_app_active;
static volatile bool s_app_exit;
static volatile bool s_app_done;
static char s_err[96];
static SemaphoreHandle_t s_input_lock;
static int s_input_q[16];
static int s_input_head;
static int s_input_tail;

/* 독점 모드에서 복원할 시스템 상태 (애드온 실행 중에만 의미가 있다) */
static uint8_t s_prev_wifi;
static bool    s_prev_ble;

/* ------------------------------------------------------------- 예제 */

static const char EX_SIGNAL[] =
    "-- @type app\n"
    "-- @name Signal meter\n"
    "-- Turn: nothing. Click: next band. Long: close.\n"
    "function main()\n"
    "  while true do\n"
    "    mr.clear(mr.COLOR_BG)\n"
    "    mr.rect(6, 6, 308, 34, mr.COLOR_CARD, 12)\n"
    "    mr.text(18, 12, \"SIGNAL\", mr.COLOR_TEXT2, 8)\n"
    "    mr.text(18, 22, string.format(\"%d kHz  %s\", mr.get_freq() // 1000,\n"
    "             mr.get_mode()), mr.COLOR_TEXT, 15)\n"
    "    local rssi = mr.get_rssi()\n"
    "    local snr = mr.get_snr()\n"
    "    mr.text(18, 52, \"RSSI \" .. rssi .. \" dBuV\", mr.COLOR_TEXT2, 10)\n"
    "    local w = math.floor((rssi - 10) * 4)\n"
    "    if w < 0 then w = 0 end\n"
    "    if w > 260 then w = 260 end\n"
    "    mr.rect(18, 68, 260, 10, mr.COLOR_TRACK, 5)\n"
    "    mr.rect(18, 68, w, 10, mr.COLOR_GREEN, 5)\n"
    "    mr.text(18, 88, \"SNR \" .. snr .. \" dB\", mr.COLOR_TEXT2, 10)\n"
    "    local s = math.floor(snr * 5)\n"
    "    if s < 0 then s = 0 end\n"
    "    if s > 260 then s = 260 end\n"
    "    mr.rect(18, 104, 260, 10, mr.COLOR_TRACK, 5)\n"
    "    mr.rect(18, 104, s, 10, mr.COLOR_ACCENT, 5)\n"
    "    mr.text(18, 130, \"band \" .. mr.get_band_name(), mr.COLOR_TEXT3, 8)\n"
    "    mr.text(18, 146, \"turn/click: band   long: close\",\n"
    "            mr.COLOR_TEXT3, 8)\n"
    "    mr.flush()\n"
    "    local ev = mr.poll_input()\n"
    "    if ev == \"long\" then mr.exit() end\n"
    "    if ev == \"click\" then mr.set_band((mr.get_band() + 1) % 14) end\n"
    "    if ev == \"left\" or ev == \"right\" then\n"
    "      mr.set_freq(mr.get_freq() + (ev == \"right\" and 10000 or -10000))\n"
    "    end\n"
    "    mr.sleep(150)\n"
    "  end\n"
    "end\n";

static const char EX_MORSE[] =
    "-- @type app\n"
    "-- @name Morse beacon\n"
    "-- CQ CQ CQ in 15 WPM, drawn as light flashes.\n"
    "local msg = \"CQ DE MINIRADIO\"\n"
    "local dot = 80\n"
    "local code = {\n"
    "  C=\"-.-.\", Q=\"--.-\", D=\"-..\", E=\".\", M=\"--\", I=\"..\",\n"
    "  N=\"-.\", R=\".-.\", A=\".-\", O=\"---\",\n"
    "}\n"
    "function main()\n"
    "  while true do\n"
    "    mr.clear(mr.COLOR_BLACK)\n"
    "    mr.text(160, 60, msg, mr.COLOR_TEXT3, 10)\n"
    "    mr.flush()\n"
    "    for i = 1, #msg do\n"
    "      local ch = msg:sub(i, i)\n"
    "      local c = code[ch]\n"
    "      if c then\n"
    "        for j = 1, #c do\n"
    "          local len = (c:sub(j, j) == \".\") and dot or dot * 3\n"
    "          mr.rect(150, 80, 20, 20, mr.COLOR_ACCENT, 10)\n"
    "          mr.flush()\n"
    "          mr.sleep(len)\n"
    "          mr.rect(150, 80, 20, 20, mr.COLOR_BLACK, 10)\n"
    "          mr.flush()\n"
    "          mr.sleep(dot)\n"
    "        end\n"
    "        mr.sleep(dot * 2)\n"
    "      else\n"
    "        mr.sleep(dot * 4)\n"
    "      end\n"
    "      if mr.poll_input() == \"long\" then mr.exit() end\n"
    "    end\n"
    "    mr.sleep(1200)\n"
    "  end\n"
    "end\n";

static const char EX_WATERFALL[] =
    "-- @type app\n"
    "-- @name Waterfall\n"
    "-- RSSI 기반 신호 히스토리 워터폴 (오른쪽으로 한 열씩)\n"
    "local W = mr.SCREEN_W\n"
    "local H = mr.SCREEN_H\n"
    "local TOP, BOT = 30, 148\n"
    "local function bcol(n)\n"
    "  if n > 75 then return mr.COLOR_RED end\n"
    "  if n > 55 then return mr.COLOR_ORANGE end\n"
    "  if n > 30 then return mr.COLOR_GREEN end\n"
    "  return mr.COLOR_ACCENT\n"
    "end\n"
    "local function header()\n"
    "  mr.rect(0, 0, W, 27, mr.COLOR_BG, 0)\n"
    "  mr.text(6, 4, string.format('%.3f MHz', mr.get_freq() / 1000000),\n"
    "          mr.COLOR_ACCENT, 15)\n"
    "  mr.text(6, 18, mr.get_mode() .. '  ' .. mr.get_band_name(),\n"
    "          mr.COLOR_TEXT2, 8)\n"
    "end\n"
    "function main()\n"
    "  mr.clear(mr.COLOR_BLACK)\n"
    "  header()\n"
    "  local x = 0\n"
    "  while true do\n"
    "    local rssi = mr.get_rssi()\n"
    "    local snr = mr.get_snr()\n"
    "    local d = rssi - 10\n"
    "    if d < 0 then d = 0 end\n"
    "    if d > 60 then d = 60 end\n"
    "    local h = math.floor(d * (BOT - TOP) / 60)\n"
    "    mr.rect(x, TOP, 1, BOT - TOP, mr.COLOR_BLACK, 0)\n"
    "    if h > 0 then\n"
    "      mr.rect(x, BOT - h, 1, h, bcol(math.floor(d * 100 / 60)), 0)\n"
    "    end\n"
    "    if x % 8 == 0 then\n"
    "      header()\n"
    "      mr.text(150, 18, string.format('RSSI %d  SNR %d', rssi, snr),\n"
    "              mr.COLOR_TEXT, 8)\n"
    "    end\n"
    "    mr.flush()\n"
    "    x = (x + 1) % W\n"
    "    if mr.poll_input() == 'long' then mr.exit() end\n"
    "    mr.sleep(70)\n"
    "  end\n"
    "end\n";

/* 예제 이름 → 본문. 실행형(app) 세 개만 둔다. */
static const struct {
    const char *name;
    const char *src;
} s_examples[] = {
    { "signal.lua",    EX_SIGNAL    },
    { "morse.lua",     EX_MORSE     },
    { "waterfall.lua", EX_WATERFALL },
};
#define EXAMPLE_COUNT ((int)(sizeof(s_examples) / sizeof(s_examples[0])))

/* ------------------------------------------------------------- NVS */
static void pref_load(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("addons", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "unknown", &v) == ESP_OK) {
            s_unknown = v != 0;
        }
        if (nvs_get_u8(h, "root", &v) == ESP_OK) {
            s_root = v != 0;
        }
        nvs_close(h);
    }
}

static void pref_save(const char *key, bool on)
{
    nvs_handle_t h;
    if (nvs_open("addons", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool addons_unknown_sources(void)
{
    return s_unknown;
}

void addons_set_unknown_sources(bool on)
{
    s_unknown = on;
    pref_save("unknown", on);
}

bool addons_root(void)
{
    return s_root;
}

void addons_set_root(bool on)
{
    s_root = on;
    pref_save("root", on);
}

/* ------------------------------------------------------------- trust */

static uint32_t crc_of_file(const char *file)
{
    char path[64];
    snprintf(path, sizeof(path), "%s/%s", ADDON_DIR, file);
    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return 0;
    }
    size_t len = 0;
    uint32_t crc = 0;
    if (flashfs_read_file(path, buf, ADDON_SCRIPT_MAX, &len)) {
        crc = flashfs_crc(buf, len);
    }
    heap_caps_free(buf);
    return crc;
}

static void write_trust(void)
{
    char buf[320];
    size_t o = 0;
    for (int i = 0; i < EXAMPLE_COUNT; ++i) {
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%08x %s\n",
                              (unsigned)crc_of_file(s_examples[i].name),
                              s_examples[i].name);
    }
    flashfs_write_file(TRUST_FILE, buf, o, false);
}

static bool trust_has(const char *file, uint32_t crc)
{
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    char buf[512];
    size_t len = 0;
    if (!flashfs_read_file(TRUST_FILE, buf, sizeof(buf) - 1, &len)) {
        return false;
    }
    char line[64];
    const char *p = buf;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n < sizeof(line)) {
            memcpy(line, p, n);
            line[n] = '\0';
            unsigned c = 0;
            char name[40];
            if (sscanf(line, "%x %39s", &c, name) == 2 &&
                strcmp(name, base) == 0 && c == crc) {
                return true;
            }
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
    return false;
}

static void install_examples(void)
{
    flashfs_mkdir(ADDON_DIR);
    bool added = false;
    for (int i = 0; i < EXAMPLE_COUNT; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "%s/%s", ADDON_DIR, s_examples[i].name);
        if (flashfs_size(path) < 0) {
            flashfs_write_file(path, s_examples[i].src,
                               strlen(s_examples[i].src), false);
            added = true;
        }
    }
    if (added || flashfs_size(TRUST_FILE) < 0) {
        write_trust();
    }
}

/* ------------------------------------------------------------- 입력 */

static void input_push(int code)
{
    if (!s_input_lock) {
        return;
    }
    xSemaphoreTake(s_input_lock, portMAX_DELAY);
    int next = (s_input_tail + 1) % 16;
    if (next != s_input_head) {
        s_input_q[s_input_tail] = code;
        s_input_tail = next;
    }
    xSemaphoreGive(s_input_lock);
}

bool addons_take_input(int *code)
{
    bool got = false;
    if (s_input_lock) {
        xSemaphoreTake(s_input_lock, portMAX_DELAY);
        if (s_input_head != s_input_tail) {
            *code = s_input_q[s_input_head];
            s_input_head = (s_input_head + 1) % 16;
            got = true;
        }
        xSemaphoreGive(s_input_lock);
    }
    return got;
}

bool addons_wait_input(int *code, uint32_t timeout_ms)
{
    uint32_t t0 = (uint32_t)(esp_timer_get_time() / 1000);
    while ((uint32_t)(esp_timer_get_time() / 1000) - t0 < timeout_ms) {
        if (addons_take_input(code)) {
            return true;
        }
        if (s_app_exit) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

bool addons_capture_input(void)
{
    return s_app_active;
}

void addons_input(int code)
{
    s_last_input_ms = now_ms();
    if (code == ADDON_IN_LONG) {
        s_app_exit = true;
    }
    input_push(code);
}

void addons_request_exit(void)
{
    s_app_exit = true;
}

bool addons_exit_requested(void)
{
    return s_app_exit;
}

bool addons_take_done(void)
{
    bool done = s_app_done;
    s_app_done = false;
    return done;
}

bool addons_app_active(void)
{
    return s_app_active;
}

const char *addons_last_error(void)
{
    return s_err;
}

/* ------------------------------------------------------------- 토스트 */

void addons_toast(const char *msg)
{
    if (!msg || !*msg) {
        return;
    }
    if (!display_owner_is_current()) {
        /* 애드온 태스크는 직접 그리지 않고 메인 루프에 요청만 남긴다 */
        ui_req_push(UI_REQ_TOAST, 0, msg);
        return;
    }
    int tw = display_text_width(msg, DISPLAY_FONT_TINY);
    int w = tw + 24;
    if (w > UI_W - 12) {
        w = UI_W - 12;
    }
    int x = (UI_W - w) / 2;
    int y = UI_H - 26;
    display_fill_round_rect((int16_t)x, (int16_t)y, (uint16_t)w, 18, 9,
                            UI_PANEL);
    display_draw_text((int16_t)(x + w / 2), (int16_t)(y + 3), msg,
                      DISPLAY_FONT_TINY, UI_FG, UI_PANEL, DISPLAY_DATUM_TC);
    display_flush();
}

/* --------------------------------------------------------- 헤더 판독 */

/* 파일 맨 위 주석 블록에서 -- @wifi 를 찾는다. */
static bool header_wants_wifi(const char *src, size_t len)
{
    size_t i = 0;
    while (i < len) {
        size_t j = i;
        while (j < len && src[j] != '\n') {
            ++j;
        }
        size_t n = j - i;
        if (n >= 6 && strncmp(src + i, "-- @wifi", 8) == 0) {
            return true;
        }
        /* 헤더는 맨 위 주석 블록만: 첫 코드 줄에서 멈춘다 */
        if (n > 0 && !(src[i] == '-' && i + 1 < len && src[i + 1] == '-') &&
            src[i] != '\r' && src[i] != ' ' && src[i] != '\t') {
            break;
        }
        if (j >= len) {
            break;
        }
        i = j + 1;
    }
    return false;
}

bool addons_wants_wifi(const char *path)
{
    if (!path) {
        return false;
    }
    char *buf = heap_caps_malloc(1024, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return false;
    }
    size_t len = 0;
    bool wifi = false;
    if (flashfs_read_file(path, buf, 1024, &len)) {
        wifi = header_wants_wifi(buf, len);
    }
    heap_caps_free(buf);
    return wifi;
}

/* 펌웨어에 들어 있는 예제인지( .trust CRC 목록 ) 검사. */
bool addons_is_trusted(const char *path)
{
    if (!path) {
        return false;
    }
    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return false;
    }
    size_t len = 0;
    bool ok = flashfs_read_file(path, buf, ADDON_SCRIPT_MAX, &len);
    bool trusted = ok && trust_has(path, flashfs_crc(buf, len));
    heap_caps_free(buf);
    return trusted;
}

/* ------------------------------------------------------- 독점 모드 */

/* 애드온이 화면/입력을 독점한다. 진행 중이던 스캔/탐색과 다른
   백그라운드 작업은 모두 멈춘다. */
static void addons_enter_exclusive(bool allow_wifi)
{
    s_prev_wifi = s_wifi_mode;
    s_prev_ble = s_ble_on;

    seek_stop();
    ats_cancel();
    spectrum_scan_cancel();
    if (s_prev_ble) {
        ble_set_enabled(false);
    }
    if (s_prev_wifi) {
        wifi_off();
    }
    if (allow_wifi) {
        /* -- @wifi: 저장된 AP 로 붙고, 없으면 AP 모드로 연다. */
        if (wifi_saved_count() > 0) {
            wifi_saved_auto_connect();
        } else if (s_wifi_ssid[0]) {
            wifi_sta_connect();
        } else {
            wifi_start_ap();
        }
    }
    /* Wi-Fi/BLE 를 내린 직후에는 드라이버 태스크/버퍼가 아직 정리 중이라
       내부 RAM 이 곧바로 돌아오지 않는다. 애드온 태스크 스택은 내부 RAM
       에서 잡으므로, 회수·단편화 정리가 끝난 뒤 올리도록 잠깐 쉰다. */
    vTaskDelay(pdMS_TO_TICKS(50));
    /* 메인 태스크에서만 호출된다(웹/콘솔 실행은 UI 큐로 위임). 그래서
       여기서 Wi-Fi 를 꺼도 httpd 자기정지 데드락이 없다. */
}

void addons_restore_system(void)
{
    if (s_prev_ble) {
        ble_set_enabled(true);
    }
    if (s_prev_wifi == 1 || s_prev_wifi == 3) {
        wifi_start_ap();
    } else if (s_prev_wifi == 2) {
        wifi_sta_connect();
    }
}

/* 전환 중 최소 로딩 화면 */
void addons_loading_screen(const char *msg)
{
    if (!display_owner_is_current()) {
        return;
    }
    display_fill_screen(UI_BG);
    display_draw_text((int16_t)(UI_W / 2), (int16_t)(UI_H / 2 - 16),
                      "MINI RADIO", DISPLAY_FONT_TINY, UI_MUTED, UI_BG,
                      DISPLAY_DATUM_TC);
    display_draw_text((int16_t)(UI_W / 2), (int16_t)(UI_H / 2),
                      msg ? msg : "LOADING...", DISPLAY_FONT_SMALL, UI_FG,
                      UI_BG, DISPLAY_DATUM_TC);
    display_flush();
}

/* ------------------------------------------------------------- 실행 */

typedef struct {
    char file[64];
    bool root;
    char *src;      /* addons_run_path() 가 이미 읽어 둔 스크립트(PSRAM) */
    size_t len;
} app_job_t;

static void app_task(void *arg)
{
    app_job_t *job = (app_job_t *)arg;
    /* 스크립트는 여기서 다시 읽지 않는다: 플래시를 읽는 호출은 실행 경로
       (addons_run_path)에서 끝냈고, 이 태스크는 넘겨받은 버퍼만 쓴다. */
    char *src = job->src;
    size_t len = job->len;
    job->src = NULL;

    if (!src) {
        snprintf(s_err, sizeof(s_err), "%s: read failed", job->file);
        addons_toast(s_err);
        goto done;
    }

    lua_State *L = mr_lua_new(true, job->file, job->root);
    if (!L) {
        snprintf(s_err, sizeof(s_err), "E_MEM: Lua state");
        goto done;
    }
    const char *err = mr_lua_exec(L, src, len, job->file);
    if (err) {
        snprintf(s_err, sizeof(s_err), "%s", err);
        ESP_LOGW(TAG, "%s", s_err);
        addons_toast(s_err);
        mr_lua_close(L);
        goto done;
    }
    err = mr_lua_call_main(L);
    if (err) {
        snprintf(s_err, sizeof(s_err), "%s", err);
        ESP_LOGW(TAG, "%s", s_err);
        addons_toast(s_err);
    }
    mr_lua_close(L);

done:
    if (src) {
        heap_caps_free(src);
    }
    audio_stream_release();   /* 애드온이 연 웹 라디오/I2S 도 함께 끈다 */
    heap_caps_free(job);
    s_app_done = true;
    s_app_active = false;
    ESP_LOGI(TAG, "add-on finished (heap %u, psram %u)",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    vTaskDelete(NULL);
}

/* /flash 기준 상대 경로의 .lua 를 실행형 애드온으로 실행한다. */
bool addons_run_path(const char *path)
{
    if (s_app_active) {
        return false;
    }
    size_t plen = path ? strlen(path) : 0;
    if (plen < 5 || strcasecmp(path + plen - 4, ".lua") != 0) {
        snprintf(s_err, sizeof(s_err), "not a .lua file");
        return false;
    }

    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) {
        snprintf(s_err, sizeof(s_err), "E_MEM: script");
        return false;
    }
    size_t len = 0;
    if (!flashfs_read_file(path, buf, ADDON_SCRIPT_MAX, &len)) {
        heap_caps_free(buf);
        snprintf(s_err, sizeof(s_err), "%s: read failed", path);
        return false;
    }
    uint32_t crc = flashfs_crc(buf, len);
    bool wifi = header_wants_wifi(buf, len);

    if (!trust_has(path, crc) && !s_unknown) {
        heap_caps_free(buf);
        addons_toast(tr("Unknown sources is off"));
        snprintf(s_err, sizeof(s_err), "%s", tr("Unknown sources is off"));
        return false;
    }

    app_job_t *job = heap_caps_calloc(1, sizeof(app_job_t), MALLOC_CAP_SPIRAM);
    if (!job) {
        heap_caps_free(buf);
        snprintf(s_err, sizeof(s_err), "E_MEM: job");
        return false;
    }
    snprintf(job->file, sizeof(job->file), "%s", path);
    job->root = s_root;
    job->src = buf;     /* 검사에 쓴 버퍼를 그대로 넘긴다(다시 읽지 않음) */
    job->len = len;

    s_app_exit = false;
    s_app_done = false;
    addons_loading_screen("ADD-ON LOADING...");
    addons_enter_exclusive(wifi);
    ESP_LOGI(TAG, "enter add-on %s (wifi %d, heap %u, psram %u)", path,
             (int)wifi, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    /* 스택(12 KB)과 TCB 는 내부 RAM 에서 잡는다(xTaskCreate 의 기본 캡).
       실패하면 10 KB 로 한 번만 줄여 보고, 그래도 안 되면 실행하지 않는다.
       우선순위는 UI 메인 루프(1)와 같게 둔다: 높이면 화면/입력 처리가 밀린다. */
    s_app_active = true;
    TaskHandle_t th = NULL;
    BaseType_t rc = xTaskCreate(app_task, "addon_app", ADDON_STACK_BYTES,
                                job, 1, &th);
    if (rc != pdPASS) {
        ESP_LOGW(TAG, "12 KB stack failed, retry with 10 KB (heap %u)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        rc = xTaskCreate(app_task, "addon_app", ADDON_STACK_FALLBACK,
                         job, 1, &th);
    }
    if (rc != pdPASS) {
        s_app_active = false;
        heap_caps_free(job->src);
        heap_caps_free(job);
        addons_restore_system();
        snprintf(s_err, sizeof(s_err), "E_MEM: task (heap %u B)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        return false;
    }
    ESP_LOGI(TAG, "add-on start %s (heap %u, psram %u)", path,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    /* 웹/콘솔에서도 실행되므로 애드온이 화면을 소유하도록 상태를 바꾼다. */
    s_hmi = HMI_LUA;
    return true;
}

void addons_stop_all(void)
{
    s_app_exit = true;
    audio_stream_release();
}

/* ------------------------------------------------------------- 초기화 */

void addons_init(void)
{
    if (!s_input_lock) {
        s_input_lock = xSemaphoreCreateMutex();
    }
    pref_load();
    if (!flashfs_ready()) {
        return;
    }
    install_examples();
    lang_install_examples();
    ESP_LOGI(TAG, "add-ons ready (unknown=%d root=%d)", s_unknown, s_root);
}
