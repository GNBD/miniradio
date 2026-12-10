/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Language packs.
 *
 *   /flash/lang/en.lua, /flash/lang/ko.lua, ...   (one Lua table each)
 *
 * Every pack is data only: the file returns a table
 *
 *   -- @name 한국어
 *   -- @flag KR
 *   return { ["Radio"] = "라디오", ... }
 *
 * English is the built-in identity pack (the source strings), Korean is built
 * in as well so the device is usable with an empty filesystem; any extra
 * .lua file in /flash/lang is listed next to them after a rescan.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "nvs.h"
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#include "esp_heap_caps.h"
#include "flashfs.h"
#include "lang.h"

static const char *TAG = "lang";

#define MAX_STR 160
#define KEY_LEN 40
#define VAL_LEN 96

typedef struct {
    char key[KEY_LEN];
    char val[VAL_LEN];
} lang_str_t;

typedef struct {
    char code[8];
    char name[24];
    char flag[4];
    bool builtin;
} lang_info_t;

static lang_str_t s_str[MAX_STR];
static int s_str_n;
static char s_code[8] = "en";

static lang_info_t s_list[12];
static int s_list_n;

/* ---------------------------------------------------------------- 한국어 */

typedef struct {
    const char *k;
    const char *v;
} kv_t;

static const kv_t KR[] = {
    {"Settings", "설정"},
    {"Radio", "라디오"}, {"Tune", "튜닝"}, {"Audio", "오디오"},
    {"Display", "화면"}, {"Network", "네트워크"}, {"Bluetooth", "블루투스"},
    {"BT", "블루투스"}, {"Presets", "프리셋"}, {"Tools", "도구"},
    {"System", "시스템"}, {"Decode", "디코드"}, {"Clock", "시계"},
    {"Weather", "날씨"}, {"Files", "파일"}, {"Add-ons", "애드온"},
    {"Language", "언어"},

    {"Band", "밴드"}, {"Receive band", "수신 대역"},
    {"Mode", "모드"}, {"AM / FM / LSB / USB", "AM / FM / LSB / USB"},
    {"Step", "스텝"}, {"Tuning step", "튜닝 간격"},
    {"Bandwidth", "대역폭"}, {"IF filter", "IF 필터"},
    {"BFO", "BFO"}, {"SSB offset", "SSB 오프셋"},
    {"AGC", "AGC"}, {"Automatic gain", "자동 이득"},

    {"Seek", "시크"}, {"Search next station", "다음 방송 찾기"},
    {"Scan", "스캔"}, {"Spectrum scan of the band", "대역 스펙트럼 스캔"},
    {"ATS", "ATS"}, {"Auto store FM stations", "FM 방송 자동 저장"},
    {"ATS list", "ATS 목록"}, {"Found stations", "찾은 방송"},

    {"Volume", "볼륨"}, {"Speaker level", "스피커 크기"},
    {"AVC", "AVC"}, {"AM/SSB max gain", "AM/SSB 최대 이득"},
    {"Soft mute", "소프트 뮤트"}, {"AM/SSB mute depth", "AM/SSB 감쇠"},
    {"Line filter", "라인 필터"}, {"AM audio filter", "AM 오디오 필터"},
    {"Squelch", "스켈치"}, {"RSSI / SNR mute", "RSSI / SNR 음소거"},

    {"Brightness", "밝기"}, {"Backlight level", "백라이트 밝기"},
    {"Auto brightness", "자동 밝기"}, {"Follow local time", "현지 시간 기준"},
    {"Theme", "테마"}, {"Colour palette", "색 팔레트"},
    {"Animations", "애니메이션"}, {"Menu motion", "메뉴 전환 효과"},
    {"Screen off", "화면 끄기"}, {"Idle display timeout", "대기 화면 시간"},
    {"Bottom bar", "하단 표시"}, {"Signal panel mode", "신호 패널 방식"},
    {"Signal rate", "신호 갱신"}, {"RSQ refresh", "RSQ 주기"},
    {"Language pack", "언어팩"},

    {"Wi-Fi", "Wi-Fi"}, {"Access point / station", "AP / 스테이션"},
    {"Bluetooth link", "블루투스 연결"},
    {"Paired reset", "페어링 초기화"}, {"Forget paired devices", "기기 삭제"},

    {"Store station", "방송 저장"}, {"Save current frequency", "현재 주파수 저장"},
    {"Favorites", "즐겨찾기"}, {"Saved presets", "저장한 프리셋"},

    {"EiBi", "EiBi"}, {"Shortwave schedule", "단파 방송 시간표"},
    {"Splash", "스플래시"}, {"Startup screen", "시작 화면"},
    {"About", "정보"}, {"Version and build", "버전과 빌드"},

    {"Battery", "배터리"}, {"Status battery view", "배터리 표시"},
    {"CPU", "CPU"}, {"Core clock", "코어 클럭"},
    {"Time", "시간"}, {"Set clock", "시계 설정"},
    {"UTC offset", "UTC 오프셋"}, {"Local time zone", "현지 시간대"},
    {"Unit", "단위"}, {"MHz / kHz", "MHz / kHz"},
    {"Power save", "절전"}, {"Lower clock and light", "클럭과 밝기 낮추기"},

    {"Decoder", "디코더"}, {"CW / RTTY / SSTV", "CW / RTTY / SSTV"},
    {"Decode Settings", "디코드 설정"},
    {"Input, save and Wi-Fi", "입력·저장·Wi-Fi"},
    {"Back", "뒤로"}, {"Go to Radio", "라디오로"},
    {"RDS", "RDS"}, {"Radio text data", "라디오 텍스트"},
    {"Hi-Cut", "하이컷"}, {"FM high cut", "FM 고음 컷"},
    {"Large clock display", "큰 시계 화면"},
    {"Forecast for your place", "내 위치 예보"},

    {"Browse /flash", "/flash 둘러보기"},
    {"New folder", "새 폴더"}, {"Rename", "이름 변경"},
    {"Delete", "삭제"}, {"Run", "실행"}, {"Open", "열기"},
    {"Back", "뒤로"}, {"Name", "이름"}, {"Cancel", "취소"},
    {"Unknown sources", "출처 불명 허용"}, {"Root", "Root"},
    {"Add-on Settings", "애드온 설정"},
    {"Run add-ons from Files", "애드온은 파일에서 실행"},
    {"pick a .lua file", ".lua 파일을 고르세요"},
    {"Language pack failed", "언어팩 설치 실패"},
    {"Root access", "Root 권한"},
    {"Add-on", "애드온"}, {"Background", "백그라운드"},
    {"Delete this item?", "이 항목을 삭제할까요?"},
    {"Delete folder and contents?", "폴더와 내용을 모두 삭제할까요?"},
    {"Create", "만들기"}, {"Not allowed", "허용되지 않음"},
    {"Unknown sources is off", "출처 불명 허용이 꺼져 있음"},
    {"Root required", "Root 권한 필요"},
    {"Running add-on", "애드온 실행 중"},
    {"Select a language", "언어를 선택하세요"},
    {"English", "영어"}, {"Korean", "한국어"},
    {"turn: select   press: ok   hold: back",
     "돌리기: 선택   누르기: 확인   길게: 뒤로"},
    {"turn: move   press: open   hold: back",
     "돌리기: 이동   누르기: 열기   길게: 뒤로"},
    {"turn: move   press: change   hold: back",
     "돌리기: 이동   누르기: 변경   길게: 뒤로"},
    {"turn: on/off   press: run   hold: back",
     "돌리기: 켜기/끄기   누르기: 실행   길게: 뒤로"},
    {"Free", "여유"}, {"Used", "사용"},
    {"Loading...", "불러오는 중..."},
    {"boot.loading", "불러오는 중..."},
};

#define KR_N ((int)(sizeof(KR) / sizeof(KR[0])))

/* --------------------------------------------------------------- 내부 */

static const char *builtin_lookup(const char *code, const char *key)
{
    if (strcmp(code, "ko") == 0) {
        for (int i = 0; i < KR_N; ++i) {
            if (strcmp(KR[i].k, key) == 0) {
                return KR[i].v;
            }
        }
    }
    return NULL;
}

static void add_str(const char *key, const char *val)
{
    if (s_str_n >= MAX_STR || !key || !val || !key[0]) {
        return;
    }
    for (int i = 0; i < s_str_n; ++i) {
        if (strcmp(s_str[i].key, key) == 0) {
            snprintf(s_str[i].val, VAL_LEN, "%s", val);
            return;
        }
    }
    snprintf(s_str[s_str_n].key, KEY_LEN, "%s", key);
    snprintf(s_str[s_str_n].val, VAL_LEN, "%s", val);
    ++s_str_n;
}

/* -- @name / -- @flag 를 파일 앞부분에서 읽는다 */
static void read_header(const char *path, char *name, size_t nn, char *flag,
                        size_t fn)
{
    char head[400];
    size_t len = 0;
    name[0] = '\0';
    flag[0] = '\0';
    if (!flashfs_read_file(path, head, sizeof(head) - 1, &len)) {
        return;
    }
    char *line = head;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) {
            *nl = '\0';
        }
        if (strncmp(line, "-- @name", 8) == 0) {
            const char *v = line + 8;
            while (*v == ' ') {
                ++v;
            }
            snprintf(name, nn, "%s", v);
        } else if (strncmp(line, "-- @flag", 8) == 0) {
            const char *v = line + 8;
            while (*v == ' ') {
                ++v;
            }
            snprintf(flag, fn, "%s", v);
        }
        line = nl ? nl + 1 : NULL;
    }
}

static void scan_packs(void)
{
    s_list_n = 0;
    snprintf(s_list[0].code, sizeof(s_list[0].code), "en");
    snprintf(s_list[0].name, sizeof(s_list[0].name), "English");
    snprintf(s_list[0].flag, sizeof(s_list[0].flag), "GB");
    s_list[0].builtin = true;
    snprintf(s_list[1].code, sizeof(s_list[1].code), "ko");
    snprintf(s_list[1].name, sizeof(s_list[1].name), "한국어");
    snprintf(s_list[1].flag, sizeof(s_list[1].flag), "KR");
    s_list[1].builtin = true;
    s_list_n = 2;

    static flashfs_entry_t list[FLASHFS_MAX_ENTRIES];
    int n = flashfs_list("lang", list, FLASHFS_MAX_ENTRIES);
    for (int i = 0; i < n && s_list_n < (int)(sizeof(s_list) / sizeof(s_list[0])); ++i) {
        size_t nl = strlen(list[i].name);
        if (list[i].dir || nl < 5 || strcasecmp(list[i].name + nl - 4, ".lua") != 0) {
            continue;
        }
        char code[8];
        snprintf(code, sizeof(code), "%.*s", (int)(nl - 4), list[i].name);
        bool dup = false;
        for (int j = 0; j < s_list_n; ++j) {
            if (strcmp(s_list[j].code, code) == 0) {
                dup = true;
            }
        }
        if (dup) {
            continue;
        }
        char path[64];
        snprintf(path, sizeof(path), "lang/%s", list[i].name);
        char name[24], flag[4];
        read_header(path, name, sizeof(name), flag, sizeof(flag));
        snprintf(s_list[s_list_n].code, sizeof(s_list[0].code), "%s", code);
        snprintf(s_list[s_list_n].name, sizeof(s_list[0].name), "%s",
                 name[0] ? name : code);
        snprintf(s_list[s_list_n].flag, sizeof(s_list[0].flag), "%s",
                 flag[0] ? flag : "UN");
        s_list[s_list_n].builtin = false;
        ++s_list_n;
    }
}

/* ------------------------------------------------------------- Lua 팩 */

static const char *s_lua_script =
    "local t = ...\n"
    "for k, v in pairs(t) do\n"
    "  if type(k) == 'string' and type(v) == 'string' then\n"
    "    out(k, v)\n"
    "  end\n"
    "end\n";

static void lang_hook(lua_State *L, lua_Debug *ar)
{
    (void)ar;
    static int ticks;
    if (++ticks > 200) {
        ticks = 0;
        luaL_error(L, "E_CPU: language pack instruction budget");
    }
}

static int l_out(lua_State *L)
{
    const char *k = luaL_checkstring(L, 1);
    const char *v = luaL_checkstring(L, 2);
    add_str(k, v);
    return 0;
}

static bool load_lua_pack(const char *code)
{
    char path[64];
    snprintf(path, sizeof(path), "lang/%s.lua", code);
    char *src = heap_caps_malloc(32 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!src) {
        return false;
    }
    size_t len = 0;
    if (!flashfs_read_file(path, src, 32 * 1024, &len)) {
        heap_caps_free(src);
        return false;
    }
    lua_State *L = luaL_newstate();
    if (!L) {
        heap_caps_free(src);
        return false;
    }
    /* 언어팩도 같은 제한: 표준 라이브러리 전체를 열지 않는다 */
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L, 1);
    /* 명령 예산: 언어팩 하나가 4M 명령을 넘으면 중단한다 */
    lua_sethook(L, lang_hook, LUA_MASKCOUNT, 20000);
    lua_pushcfunction(L, l_out);
    lua_setglobal(L, "out");
    int rc = luaL_loadbufferx(L, src, len, path, "t");
    if (rc == LUA_OK) {
        rc = lua_pcall(L, 0, 1, 0);
    }
    bool ok = false;
    if (rc == LUA_OK && lua_istable(L, -1)) {
        /* 테이블을 pairs 로 순회하며 out(k, v) 를 호출한다.
           (out 을 테이블 하나로 직접 부르면 luaL_checkstring 이 실패한다) */
        if (luaL_loadbufferx(L, s_lua_script, strlen(s_lua_script),
                             "=langpack", "t") == LUA_OK) {
            lua_pushvalue(L, -2);          /* 테이블을 ... 인자로 전달 */
            if (lua_pcall(L, 1, 0, 0) == LUA_OK) {
                ok = true;
            } else {
                ESP_LOGW(TAG, "%s: %s", path, lua_tostring(L, -1));
            }
        } else {
            ESP_LOGW(TAG, "%s: script", path);
        }
    } else if (rc != LUA_OK) {
        ESP_LOGW(TAG, "%s: %s", path, lua_tostring(L, -1));
    }
    lua_close(L);
    heap_caps_free(src);
    return ok;
}

/* ------------------------------------------------------------- 공개 API */

void lang_init(void)
{
    scan_packs();
    nvs_handle_t h;
    char code[8] = "en";
    size_t n = sizeof(code);
    if (nvs_open("ui", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_str(h, "lang", code, &n);
        nvs_close(h);
    }
    lang_set(code);
}

int lang_count(void)
{
    return s_list_n;
}

const char *lang_code_at(int i)
{
    return (i >= 0 && i < s_list_n) ? s_list[i].code : "en";
}

const char *lang_name_at(int i)
{
    return (i >= 0 && i < s_list_n) ? s_list[i].name : "English";
}

const char *lang_flag_at(int i)
{
    return (i >= 0 && i < s_list_n) ? s_list[i].flag : "UN";
}

const char *lang_code(void)
{
    return s_code;
}

void lang_rescan(void)
{
    scan_packs();
}

bool lang_set(const char *code)
{
    if (!code || !code[0]) {
        code = "en";
    }
    s_str_n = 0;
    snprintf(s_code, sizeof(s_code), "%s", code);
    if (strcmp(code, "en") != 0) {
        if (!load_lua_pack(code)) {
            for (int i = 0; i < KR_N; ++i) {
                if (strcmp(code, "ko") == 0) {
                    add_str(KR[i].k, KR[i].v);
                }
            }
        }
    }
    nvs_handle_t h;
    if (nvs_open("ui", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "lang", s_code);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "language %s (%d strings)", s_code, s_str_n);
    return true;
}

const char *lang_str(const char *key, const char *fallback)
{
    if (key) {
        for (int i = 0; i < s_str_n; ++i) {
            if (strcmp(s_str[i].key, key) == 0) {
                return s_str[i].val;
            }
        }
        const char *b = builtin_lookup(s_code, key);
        if (b) {
            return b;
        }
    }
    return fallback ? fallback : (key ? key : "");
}

const char *tr(const char *en)
{
    return lang_str(en, en);
}

/* /flash 안의 .lua 를 언어팩(/flash/lang/<code>.lua)으로 설치한다.
 *   -- @lang xx 헤더를 쓰고, 없으면 파일 이름을 코드로 쓴다. */
bool lang_install_file(const char *path, char *code_out, size_t n)
{
    if (code_out && n) {
        code_out[0] = '\0';
    }
    if (!path || !path[0]) {
        return false;
    }
    char *buf = heap_caps_malloc(8192, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        return false;
    }
    size_t len = 0;
    if (!flashfs_read_file(path, buf, 8191, &len) || len == 0) {
        heap_caps_free(buf);
        return false;
    }
    buf[len] = '\0';

    char code[8] = {0};
    /* 헤더: -- @lang xx */
    const char *p = buf;
    while (p && *p == '-') {
        const char *e = strchr(p, '\n');
        size_t ln = e ? (size_t)(e - p) : strlen(p);
        if (ln > 8 && strncmp(p, "-- @lang", 8) == 0) {
            const char *v = p + 8;
            while (*v == ' ' || *v == '\t') {
                ++v;
            }
            size_t k = 0;
            while (v < p + ln && k < sizeof(code) - 1 &&
                   (isalnum((unsigned char)*v) || *v == '_' || *v == '-')) {
                code[k++] = (char)tolower((unsigned char)*v++);
            }
            code[k] = '\0';
            break;
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
    /* 헤더가 없으면 파일 이름에서 */
    if (!code[0]) {
        const char *base = strrchr(path, '/');
        base = base ? base + 1 : path;
        size_t k = 0;
        while (base[k] && k < sizeof(code) - 1 &&
               (isalnum((unsigned char)base[k]) || base[k] == '_' ||
                base[k] == '-')) {
            code[k] = (char)tolower((unsigned char)base[k]);
            ++k;
        }
        code[k] = '\0';
    }
    if (!code[0] || strcmp(code, "en") == 0) {
        heap_caps_free(buf);
        return false;   /* 영어는 내장팩: 다른 이름 필요 */
    }
    /* "lang/xx.lua" 한 번 더 감싸지 않도록 헤더만 보고 바로 쓴다. */
    char out[32];
    snprintf(out, sizeof(out), "lang/%s.lua", code);
    flashfs_mkdir("lang");
    /* 같은 코드가 이미 있으면 덮어쓴다 (임시파일 후 rename). */
    bool ok = flashfs_write_file(out, buf, len, false);
    heap_caps_free(buf);
    if (!ok) {
        return false;
    }
    lang_rescan();
    if (code_out && n) {
        snprintf(code_out, n, "%s", code);
    }
    ESP_LOGI(TAG, "language pack installed: %s", out);
    return true;
}

/* 첫 부팅: 언어팩 폴더와 한국어 팩 파일을 만들어 둔다 (편집 가능한 예제) */
void lang_install_examples(void)
{
    flashfs_mkdir("lang");
    if (flashfs_size("lang/ko.lua") >= 0) {
        return;
    }
    static char buf[8192];
    size_t o = 0;
    o += (size_t)snprintf(buf + o, sizeof(buf) - o,
                          "-- @lang ko\n-- @name 한국어\n-- @flag KR\n"
                          "-- /flash/lang 안의 언어팩은 같은 형식으로 추가할 수 있습니다.\n"
                          "return {\n");
    for (int i = 0; i < KR_N && o < sizeof(buf) - 200; ++i) {
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "  [\"%s\"]=\"%s\",\n",
                              KR[i].k, KR[i].v);
    }
    o += (size_t)snprintf(buf + o, sizeof(buf) - o, "}\n");
    if (flashfs_write_file("lang/ko.lua", buf, o, false)) {
        ESP_LOGI(TAG, "wrote /flash/lang/ko.lua (%u bytes)", (unsigned)o);
    }
    /* Russian sample pack: the menu, Wi-Fi and decoder vocabulary a user
       meets first. Anything missing falls back to English. */
    if (flashfs_size("lang/ru.lua") < 0) {
        static const char *const RU[][2] = {
            {"menu.radio", "\xD0\xA0\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBE"},
            {"menu.tune", "\xD0\x9D\xD0\xB0\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xB9\xD0\xBA\xD0\xB0"},
            {"menu.audio", "\xD0\x97\xD0\xB2\xD1\x83\xD0\xBA"},
            {"menu.display", "\xD0\xAD\xD0\xBA\xD1\x80\xD0\xB0\xD0\xBD"},
            {"menu.network", "\xD0\xA1\xD0\xB5\xD1\x82\xD1\x8C"},
            {"menu.system", "\xD0\xA1\xD0\xB8\xD1\x81\xD1\x82\xD0\xB5\xD0\xBC\xD0\xB0"},
            {"settings", "\xD0\x9D\xD0\xB0\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xB9\xD0\xBA\xD0\xB8"},
            {"decode", "\xD0\x94\xD0\xB5\xD0\xBA\xD0\xBE\xD0\xB4\xD0\xB5\xD1\x80"},
            {"boot.loading", "\xD0\x97\xD0\xB0\xD0\xB3\xD1\x80\xD1\x83\xD0\xB7\xD0\xBA\xD0\xB0..."},
            {"back", "\xD0\x9D\xD0\xB0\xD0\xB7\xD0\xB0\xD0\xB4"},
        };
        char rb[1024];
        size_t ro = 0;
        ro += (size_t)snprintf(rb + ro, sizeof(rb) - ro,
                               "-- @lang ru\n-- @name \xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9\n-- @flag RU\n"
                               "return {\n");
        for (size_t i = 0; i < sizeof(RU) / sizeof(RU[0]) && ro < sizeof(rb) - 120; ++i) {
            ro += (size_t)snprintf(rb + ro, sizeof(rb) - ro, "  [\"%s\"]=\"%s\",\n",
                                   RU[i][0], RU[i][1]);
        }
        ro += (size_t)snprintf(rb + ro, sizeof(rb) - ro, "}\n");
        if (flashfs_write_file("lang/ru.lua", rb, ro, false)) {
            ESP_LOGI(TAG, "wrote /flash/lang/ru.lua (%u bytes)", (unsigned)ro);
        }
    }
}
