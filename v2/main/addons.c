/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Add-on manager: /flash/addons.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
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
#include "decode.h"
#include "wifi.h"

static const char *TAG = "addons";

#define ADDON_DIR   "addons"
#define TRUST_FILE  "addons/.trust"
#define ENABLE_FILE "addons/.enabled"
/* Lua 힙은 PSRAM 을 쓰므로 C 스택은 12 KB 로 충분하다.
   24 KB 로 두면 내부 DRAM 이 조각나 E_MEM: task 가 났다. */
#define STACK_BYTES (12 * 1024)

static void addons_bg_sync(void);

static bool s_unknown;
static bool s_root;
static char s_en[2 * ADDON_MAX_BG][40];
static int  s_en_n;
static volatile bool s_app_active;
static volatile bool s_app_exit;
static volatile bool s_app_done;
static char s_err[96];
static SemaphoreHandle_t s_input_lock;
static int s_input_q[16];
static int s_input_head;
static int s_input_tail;

typedef struct {
    bool busy;
    volatile bool stop;
    TaskHandle_t task;
    char file[40];
    uint32_t interval;
} bg_slot_t;

static bg_slot_t s_bg[ADDON_MAX_BG];

/* 애드온 앱 독점 모드: 백그라운드/디코더/웹/BT 를 잠시 끄고 애드온만 돌린다.
   애드온이 네트워크/BT/라디오를 필요로 하면 Lua API 로 다시 켠다. */
static uint8_t s_prev_wifi;
static bool    s_prev_ble;
static bool    s_prev_decode;

static void addons_restrict_bg(void)
{
    s_prev_wifi = s_wifi_mode;
    s_prev_ble = s_ble_on;
    s_prev_decode = decode_running();
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        s_bg[i].stop = true;
    }
    if (s_prev_decode) {
        decode_stop();
    }
    if (s_prev_ble) {
        ble_set_enabled(false);
    }
    if (s_prev_wifi) {
        wifi_off();
    }
    /* 메인 태스크에서만 호출된다(웹/콘솔 실행은 UI 큐로 위임). 그래서
       여기서 WiFi/웹을 꺼도 httpd 자기정지 데드락이 없다. */
}

void addons_restore_bg(void)
{
    if (s_prev_ble) {
        ble_set_enabled(true);
    }
    if (s_prev_wifi == 1 || s_prev_wifi == 3) {
        wifi_start_ap();
    } else if (s_prev_wifi == 2) {
        wifi_sta_connect();
    }
    if (s_prev_decode) {
        decode_start();
    }
    addons_bg_tick(now_ms() + 5000);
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

/* ------------------------------------------------------------- 예제 */

static const char *EX_SIGNAL =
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

static const char *EX_MORSE =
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

static const char *EX_WATCH =
    "-- @type background\n"
    "-- @name Band watch\n"
    "-- @interval 500\n"
    "local last = nil\n"
    "function on_tick()\n"
    "  local rssi = mr.get_rssi()\n"
    "  if last and math.abs(rssi - last) >= 6 then\n"
    "    mr.toast(\"signal \" .. rssi .. \" dBuV\")\n"
    "    mr.log(string.format(\"%d Hz rssi %d\", mr.get_freq(), rssi))\n"
    "  end\n"
    "  last = rssi\n"
    "end\n";

static const char *EX_WATERFALL =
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

/* ------------------------------------------------------------- 설치 */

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
    static const char *names[] = {"signal.lua", "morse.lua", "watch.lua",
                                  "waterfall.lua"};
    char buf[320];
    size_t o = 0;
    for (int i = 0; i < 4; ++i) {
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%08x %s\n",
                              (unsigned)crc_of_file(names[i]), names[i]);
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
    struct {
        const char *name;
        const char *src;
    } ex[4] = {
        {"signal.lua", EX_SIGNAL},
        {"morse.lua", EX_MORSE},
        {"watch.lua", EX_WATCH},
        {"waterfall.lua", EX_WATERFALL},
    };
    bool added = false;
    for (int i = 0; i < 4; ++i) {
        char path[64];
        snprintf(path, sizeof(path), "%s/%s", ADDON_DIR, ex[i].name);
        if (flashfs_size(path) < 0) {
            flashfs_write_file(path, ex[i].src, strlen(ex[i].src), false);
            added = true;
        }
    }
    if (added || flashfs_size(TRUST_FILE) < 0) {
        write_trust();
    }
}

/* ------------------------------------------------------------- 스캔 */

/* 파일 앞부분에서 헤더를 읽고 <name> 을 돌려준다 */
static void parse_header(const char *src, size_t len, addon_info_t *info)
{
    info->type = 0;
    info->interval = 250;
    char line[96];
    size_t i = 0;
    bool has_tick = strstr(src, "function on_tick") != NULL;
    while (i < len) {
        size_t j = i;
        while (j < len && src[j] != '\n' && (j - i) < sizeof(line) - 1) {
            ++j;
        }
        size_t n = j - i;
        memcpy(line, src + i, n);
        line[n] = '\0';
        if (strncmp(line, "-- @type", 8) == 0) {
            const char *v = line + 8;
            while (*v == ' ') {
                ++v;
            }
            info->type = (strncmp(v, "background", 10) == 0 ||
                          strncmp(v, "service", 7) == 0) ? 1 : 0;
        } else if (strncmp(line, "-- @name", 8) == 0) {
            const char *v = line + 8;
            while (*v == ' ') {
                ++v;
            }
            snprintf(info->name, sizeof(info->name), "%s", v);
        } else if (strncmp(line, "-- @interval", 12) == 0) {
            long ms = strtol(line + 12, NULL, 10);
            if (ms < 50) {
                ms = 50;
            }
            if (ms > 60000) {
                ms = 60000;
            }
            info->interval = (uint32_t)ms;
        } else if (line[0] == '-' && line[1] == '-') {
            /* 다른 주석은 건너뜀 */
        } else if (line[0] != '\0') {
            break;   /* 헤더는 파일 맨 위 주석 블록만 */
        }
        if (j >= len) {
            break;
        }
        i = j + 1;
    }
    /* @type 이 없으면 on_tick() 유무로 백그라운드형 판단 */
    if (!strstr(src, "-- @type") && has_tick) {
        info->type = 1;
    }
}

int addons_scan(addon_info_t *out, int max)
{
    static flashfs_entry_t list[FLASHFS_MAX_ENTRIES];
    int n = flashfs_list(ADDON_DIR, list, FLASHFS_MAX_ENTRIES);
    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    int count = 0;
    if (!buf) {
        return 0;
    }
    for (int i = 0; i < n && count < max; ++i) {
        size_t nl = strlen(list[i].name);
        if (list[i].dir || nl < 5 ||
            strcasecmp(list[i].name + nl - 4, ".lua") != 0) {
            continue;
        }
        char path[64];
        snprintf(path, sizeof(path), "%s/%s", ADDON_DIR, list[i].name);
        size_t len = 0;
        if (!flashfs_read_file(path, buf, ADDON_SCRIPT_MAX, &len)) {
            continue;
        }
        addon_info_t *a = &out[count];
        memset(a, 0, sizeof(*a));
        snprintf(a->file, sizeof(a->file), "%s", list[i].name);
        snprintf(a->name, sizeof(a->name), "%s", list[i].name);
        parse_header(buf, len, a);
        a->crc = flashfs_crc(buf, len);
        a->trusted = trust_has(a->file, a->crc);
        ++count;
    }
    heap_caps_free(buf);
    return count;
}

/* --------------------------------------------------- enabled 목록 */

/* .enabled 파일을 RAM 목록으로 읽는다 (부팅 시 1회) */
static void enabled_load(void)
{
    s_en_n = 0;
    char buf[512];
    size_t len = 0;
    if (!flashfs_read_file(ENABLE_FILE, buf, sizeof(buf) - 1, &len)) {
        return;
    }
    const char *p = buf;
    while (len && p < buf + len && s_en_n < (int)(sizeof(s_en) / sizeof(s_en[0]))) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n > 0 && n < sizeof(s_en[0])) {
            memcpy(s_en[s_en_n], p, n);
            s_en[s_en_n][n] = '\0';
            ++s_en_n;
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
}

bool addons_enabled(const char *file)
{
    for (int i = 0; i < s_en_n; ++i) {
        if (strcmp(s_en[i], file) == 0) {
            return true;
        }
    }
    return false;
}

static void enabled_store(void)
{
    char buf[512];
    size_t o = 0;
    for (int i = 0; i < s_en_n && o + sizeof(s_en[0]) < sizeof(buf); ++i) {
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%s\n", s_en[i]);
    }
    flashfs_write_file(ENABLE_FILE, buf, o, false);
}

void addons_set_enabled(const char *file, bool on)
{
    bool now = addons_enabled(file);
    if (now == on) {
        return;
    }
    if (on) {
        if (s_en_n < (int)(sizeof(s_en) / sizeof(s_en[0]))) {
            snprintf(s_en[s_en_n], sizeof(s_en[0]), "%s", file);
            ++s_en_n;
        }
    } else {
        int n = 0;
        for (int i = 0; i < s_en_n; ++i) {
            if (strcmp(s_en[i], file) != 0) {
                snprintf(s_en[n], sizeof(s_en[0]), "%s", s_en[i]);
                ++n;
            }
        }
        s_en_n = n;
    }
    enabled_store();
    addons_bg_sync();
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

/* ------------------------------------------------------------- 실행 */

typedef struct {
    char file[40];
    bool root;
} app_job_t;

static void app_task(void *arg)
{
    app_job_t *job = (app_job_t *)arg;
    const char *path = job->file;

    char *src = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    size_t len = 0;
    if (!src || !flashfs_read_file(path, src, ADDON_SCRIPT_MAX, &len)) {
        snprintf(s_err, sizeof(s_err), "%s: read failed", job->file);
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
    s_app_active = false;
    s_app_done = true;
    heap_caps_free(job);
    vTaskDelete(NULL);
}

/* /flash 기준 상대 경로의 .lua 를 실행한다. */
bool addons_run_path(const char *path)
{
    if (s_app_active) {
        return false;
    }
    size_t plen = strlen(path);
    if (plen < 5 || strcasecmp(path + plen - 4, ".lua") != 0) {
        snprintf(s_err, sizeof(s_err), "not a .lua file");
        return false;
    }
    addon_info_t a;
    memset(&a, 0, sizeof(a));
    snprintf(a.file, sizeof(a.file), "%s", path);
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
    parse_header(buf, len, &a);
    a.crc = flashfs_crc(buf, len);
    a.trusted = trust_has(path, a.crc);
    heap_caps_free(buf);

    if (a.type != 0) {
        snprintf(s_err, sizeof(s_err), "background add-on");
        return false;
    }
    if (!a.trusted && !s_unknown) {
        addons_toast(tr("Unknown sources is off"));
        snprintf(s_err, sizeof(s_err), "%s", tr("Unknown sources is off"));
        return false;
    }

    app_job_t *job = heap_caps_calloc(1, sizeof(app_job_t), MALLOC_CAP_SPIRAM);
    if (!job) {
        snprintf(s_err, sizeof(s_err), "E_MEM: job");
        return false;
    }
    snprintf(job->file, sizeof(job->file), "%s", path);
    job->root = s_root;

    s_app_exit = false;
    s_app_done = false;
    s_app_active = true;
    addons_loading_screen("ADD-ON LOADING...");
    addons_restrict_bg();

    /* 내부 RAM 이 WiFi/BLE 로 줄면 12KB 연속 스택이 안 잡힌다.
       Lua 힙은 PSRAM 이라 C 스택은 얕아도 되므로 단계적으로 줄여 재시도. */
    TaskHandle_t th = NULL;
    static const uint32_t kStack[] = { STACK_BYTES, 8 * 1024, 6 * 1024 };
    BaseType_t rc = pdFAIL;
    for (size_t k = 0; k < sizeof(kStack) / sizeof(kStack[0]); ++k) {
        rc = xTaskCreatePinnedToCore(app_task, "addon_app", kStack[k], job, 2,
                                     &th, 1);
        if (rc == pdPASS) {
            break;
        }
    }
    if (rc != pdPASS) {
        s_app_active = false;
        heap_caps_free(job);
        snprintf(s_err, sizeof(s_err), "E_MEM: task (int %u B)",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        return false;
    }
    /* 웹/콘솔에서도 실행되므로 애드온이 화면을 소유하도록 상태를 바꾼다. */
    s_hmi = HMI_LUA;
    return true;
}

/* --------------------------------------------------------- 백그라운드 */

typedef struct {
    char file[40];
    uint32_t interval;
    bool root;
} bg_job_t;

static void bg_task(void *arg)
{
    bg_job_t *job = (bg_job_t *)arg;
    const char *path = job->file;
    char *src = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    size_t len = 0;

    bg_slot_t *slot = NULL;
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        if (s_bg[i].busy && strcmp(s_bg[i].file, job->file) == 0) {
            slot = &s_bg[i];
        }
    }
    lua_State *L = NULL;
    if (!src || !flashfs_read_file(path, src, ADDON_SCRIPT_MAX, &len)) {
        goto out;
    }
    L = mr_lua_new(false, job->file, job->root);
    if (!L) {
        goto out;
    }
    if (mr_lua_exec(L, src, len, job->file)) {
        goto out;
    }
    while (slot && !slot->stop && !s_app_exit) {
        if (mr_lua_call_tick(L)) {
            ESP_LOGW(TAG, "%s: %s", job->file, mr_lua_error());
            break;
        }
        uint32_t ms = job->interval ? job->interval : 250;
        for (uint32_t t = 0; t < ms && slot && !slot->stop; t += 50) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
out:
    if (L) {
        mr_lua_close(L);
    }
    if (src) {
        heap_caps_free(src);
    }
    if (slot) {
        slot->busy = false;
        slot->task = NULL;
    }
    heap_caps_free(job);
    vTaskDelete(NULL);
}

static void bg_start(const char *file, uint32_t interval, bool root)
{
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        if (s_bg[i].busy) {
            continue;
        }
        bg_job_t *job = heap_caps_calloc(1, sizeof(bg_job_t), MALLOC_CAP_SPIRAM);
        if (!job) {
            return;
        }
        snprintf(job->file, sizeof(job->file), "%s", file);
        job->interval = interval;
        job->root = root;
        s_bg[i].busy = true;
        s_bg[i].stop = false;
        snprintf(s_bg[i].file, sizeof(s_bg[i].file), "%s", file);
        s_bg[i].interval = interval;
        static const uint32_t kBgStack[] = { STACK_BYTES, 8 * 1024, 6 * 1024 };
        BaseType_t rc = pdFAIL;
        for (size_t k = 0; k < sizeof(kBgStack) / sizeof(kBgStack[0]); ++k) {
            rc = xTaskCreatePinnedToCore(bg_task, "addon_bg", kBgStack[k], job, 1,
                                         &s_bg[i].task, 1);
            if (rc == pdPASS) {
                break;
            }
        }
        if (rc != pdPASS) {
            s_bg[i].busy = false;
            heap_caps_free(job);
        }
        return;
    }
}

static void bg_stop(const char *file)
{
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        if (s_bg[i].busy && strcmp(s_bg[i].file, file) == 0) {
            s_bg[i].stop = true;
        }
    }
}

int addons_bg_running(void)
{
    int n = 0;
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        if (s_bg[i].busy) {
            ++n;
        }
    }
    return n;
}

/* 파일 하나의 헤더/CRC/trust (스캔 없이) */
static bool addon_load_info(const char *path, addon_info_t *out)
{
    char *buf = heap_caps_malloc(ADDON_SCRIPT_MAX, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return false;
    }
    size_t len = 0;
    bool ok = flashfs_read_file(path, buf, ADDON_SCRIPT_MAX, &len);
    if (ok) {
        memset(out, 0, sizeof(*out));
        snprintf(out->file, sizeof(out->file), "%s", path);
        snprintf(out->name, sizeof(out->name), "%s", path);
        parse_header(buf, len, out);
        out->crc = flashfs_crc(buf, len);
        out->trusted = trust_has(path, out->crc);
    }
    heap_caps_free(buf);
    return ok;
}

/* .enabled 목록과 실행 상태를 맞춘다 */
static void addons_bg_sync(void)
{
    for (int i = 0; i < s_en_n; ++i) {
        bool running = false;
        for (int b = 0; b < ADDON_MAX_BG; ++b) {
            if (s_bg[b].busy && strcmp(s_bg[b].file, s_en[i]) == 0) {
                running = true;
            }
        }
        if (running) {
            continue;
        }
        addon_info_t a;
        if (!addon_load_info(s_en[i], &a) || a.type != 1) {
            continue;
        }
        if (!a.trusted && !s_unknown) {
            continue;   /* Unknown sources 가 꺼져 있으면 서드파티는 못 돈다 */
        }
        bg_start(s_en[i], a.interval, s_root);
    }
    /* 목록에서 빠졌는데 아직 도는 서비스 정지 */
    for (int b = 0; b < ADDON_MAX_BG; ++b) {
        if (!s_bg[b].busy) {
            continue;
        }
        bool want = false;
        for (int i = 0; i < s_en_n; ++i) {
            if (strcmp(s_en[i], s_bg[b].file) == 0) {
                want = true;
            }
        }
        if (!want) {
            s_bg[b].stop = true;
        }
    }
}

void addons_bg_tick(uint32_t now)
{
    static uint32_t last;
    if ((now - last) < 3000) {
        return;
    }
    last = now;
    if (s_en_n > 0) {
        addons_bg_sync();
    }
}

void addons_stop_all(void)
{
    s_app_exit = true;
    audio_stream_release();
    for (int i = 0; i < ADDON_MAX_BG; ++i) {
        s_bg[i].stop = true;
    }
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
    enabled_load();
    ESP_LOGI(TAG, "add-ons ready (unknown=%d root=%d)", s_unknown, s_root);
}
