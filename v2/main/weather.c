/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Weather app — Open-Meteo (no API key): current conditions, the next hours
 * and a three-day forecast, with the last good answer cached in /flash.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "app.h"
#include "net_bridge.h"
#include "flashfs.h"
#include "ui.h"
#include "weather.h"
#include "ui_shell.h"

static const char *TAG = "weather";

#define WX_STALE_MS  (10u * 60u * 1000u)
#define WX_BUF      8192

static volatile int  s_wx_state = 3;   /* 0 loading, 1 ok, 2 error */
static volatile bool s_wx_running;
static volatile bool s_wx_dirty;
static uint32_t      s_wx_ms;
static uint32_t      s_wx_gen;
static bool          s_wx_cached;

/* 마지막 요청이 왜 실패했는지 (화면 표시용 짧은 사유). */
static char          s_wx_why[24];

static char  s_place[40] = "POHANG";
static float s_lat = 36.0704f;
static float s_lon = 129.3348f;

static char  s_temp[16] = "";
static char  s_feels[16] = "";
static char  s_cond[32] = "";
static char  s_hum[16] = "";
static char  s_wind[16] = "";
static wx_hour_t s_hours[6];
static int       s_nh;
static wx_day_t  s_days[3];
static int       s_nd;
static int       s_frame;
static uint32_t  s_anim_ms;
static int       s_page;

static const char *wmo_text(int code)
{
    switch (code) {
    case 0:  return "CLEAR";
    case 1:  return "MAINLY CLEAR";
    case 2:  return "PARTLY CLOUDY";
    case 3:  return "OVERCAST";
    case 45: case 48: return "FOG";
    case 51: case 53: case 55: return "DRIZZLE";
    case 56: case 57: return "FREEZING DRIZZLE";
    case 61: return "LIGHT RAIN";
    case 63: return "RAIN";
    case 65: return "HEAVY RAIN";
    case 66: case 67: return "FREEZING RAIN";
    case 71: return "LIGHT SNOW";
    case 73: return "SNOW";
    case 75: return "HEAVY SNOW";
    case 77: return "SNOW GRAINS";
    case 80: return "SHOWERS";
    case 81: return "SHOWERS";
    case 82: return "HEAVY SHOWERS";
    case 85: case 86: return "SNOW SHOWERS";
    case 95: return "THUNDERSTORM";
    case 96: case 99: return "THUNDER + HAIL";
    default: return "UNKNOWN";
    }
}

static int wmo_kind(int code)
{
    if (code == 0 || code == 1) return 0;
    if (code == 2 || code == 3) return 1;
    if (code == 45 || code == 48) return 5;
    if (code >= 51 && code <= 67) return (code >= 61) ? 2 : 1;
    if (code >= 71 && code <= 77) return 3;
    if (code >= 80 && code <= 82) return 2;
    if (code >= 85 && code <= 86) return 3;
    if (code >= 95) return 4;
    return 1;
}

/* ------------------------------------------------------------ JSON 조각 */

static const char *find_key(const char *p, const char *key)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    return strstr(p, pat);
}

static bool json_num(const char *p, const char *key, float *out)
{
    const char *k = find_key(p, key);
    if (!k) {
        return false;
    }
    const char *c = strchr(k, ':');
    if (!c) {
        return false;
    }
    *out = strtof(c + 1, NULL);
    return true;
}

static int json_array(const char *p, const char *key, float *out, int max)
{
    const char *k = find_key(p, key);
    if (!k) {
        return 0;
    }
    const char *c = strchr(k, '[');
    if (!c) {
        return 0;
    }
    ++c;
    int n = 0;
    while (n < max) {
        while (*c == ' ' || *c == ',') {
            ++c;
        }
        if (*c == ']' || *c == '\0') {
            break;
        }
        char *end = NULL;
        float v = strtof(c, &end);
        if (end == c) {
            break;
        }
        out[n++] = v;
        c = end;
    }
    return n;
}

static int json_str_array(const char *p, const char *key, char out[][20],
                          int max)
{
    const char *k = find_key(p, key);
    if (!k) {
        return 0;
    }
    const char *c = strchr(k, '[');
    if (!c) {
        return 0;
    }
    ++c;
    int n = 0;
    while (n < max) {
        const char *q = strchr(c, '"');
        if (!q) {
            break;
        }
        const char *e = strchr(q + 1, '"');
        if (!e) {
            break;
        }
        size_t len = (size_t)(e - q - 1);
        if (len > 19) {
            len = 19;
        }
        memcpy(out[n], q + 1, len);
        out[n][len] = '\0';
        ++n;
        c = e + 1;
    }
    return n;
}

static void clean_ascii(char *s)
{
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7e) {
            *s = ' ';
        }
    }
}

static void url_encode(const char *src, char *dst, size_t n)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 3 < n;
         ++p) {
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
            (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.') {
            dst[o++] = (char)*p;
        } else if (*p == ' ') {
            dst[o++] = '+';
        } else {
            dst[o++] = '%';
            dst[o++] = hex[*p >> 4];
            dst[o++] = hex[*p & 0x0f];
        }
    }
    dst[o] = '\0';
}

/* --------------------------------------------------------------- 전송 */

typedef struct {
    char *buf;
    int cap;
    int len;
} wx_acc_t;

static void wx_bridge_cb(const uint8_t *data, int len, void *ctx)
{
    wx_acc_t *a = (wx_acc_t *)ctx;
    int room = a->cap - 1 - a->len;
    if (len > room) {
        len = room;
    }
    if (len > 0) {
        memcpy(a->buf + a->len, data, len);
        a->len += len;
    }
}

/* STA 로 직접 GET. 실패하면 s_wx_why 에 짧은 사유를 남긴다. */
static int wx_sta_get(const char *url, char *buf, int cap)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        snprintf(s_wx_why, sizeof(s_wx_why), "bad url");
        return 0;
    }
    int len = 0;
    esp_err_t err = esp_http_client_open(c, 0);
    if (err != ESP_OK) {
        snprintf(s_wx_why, sizeof(s_wx_why), "tls/conn");
        ESP_LOGW(TAG, "open %s failed (%d)", url, (int)err);
        esp_http_client_cleanup(c);
        return 0;
    }
    int hdr = esp_http_client_fetch_headers(c);
    int status = esp_http_client_get_status_code(c);
    if (hdr < 0) {
        snprintf(s_wx_why, sizeof(s_wx_why), "header");
    } else if (status != 200) {
        snprintf(s_wx_why, sizeof(s_wx_why), "http %d", status);
    } else {
        int n = 0;
        while (len < cap - 1 &&
               (n = esp_http_client_read(c, buf + len, cap - 1 - len)) > 0) {
            len += n;
        }
        if (len <= 0) {
            snprintf(s_wx_why, sizeof(s_wx_why), "no body");
        }
    }
    ESP_LOGI(TAG, "GET %s -> %d, %d bytes", url, status, len);
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return len;
}

/* BLE 브리지가 있으면 그쪽, 아니면 STA 로 직접 GET.
   HTTPS 가 막히면(TLS 메모리/인증서) 같은 요청을 http 로 한 번 더 한다:
   Open-Meteo 는 https/http 두 주소 모두 같은 JSON 을 준다. */
static int wx_get(const char *url, char *buf, int cap)
{
    int len = 0;
    s_wx_why[0] = '\0';
    if (net_bridge_available()) {
        wx_acc_t acc = { buf, cap, 0 };
        int got = net_bridge_fetch(url, wx_bridge_cb, &acc, 15000);
        if (got > 0) {
            len = acc.len;
        } else {
            snprintf(s_wx_why, sizeof(s_wx_why), "bridge");
        }
    } else if (s_sta_connected && (s_wifi_mode == 2 || s_wifi_mode == 3)) {
        len = wx_sta_get(url, buf, cap);
        if (len <= 0 && strncmp(url, "https://", 8) == 0) {
            char alt[320];
            snprintf(alt, sizeof(alt), "http://%s", url + 8);
            int n2 = wx_sta_get(alt, buf, cap);
            if (n2 > 0) {
                ESP_LOGW(TAG, "https failed (%s), used http", s_wx_why);
                len = n2;
                snprintf(s_wx_why, sizeof(s_wx_why), "http");
            }
        }
    } else {
        snprintf(s_wx_why, sizeof(s_wx_why), "Wi-Fi off");
    }
    if (len > 0) {
        buf[len] = '\0';
    } else {
        buf[0] = '\0';
    }
    return len;
}

/* --------------------------------------------------------------- 파싱 */

static void parse_forecast(char *json)
{
    float v = 0;
    const char *cur = find_key(json, "current");
    const char *hourly = find_key(json, "hourly");
    const char *daily = find_key(json, "daily");

    if (!cur || !hourly || !daily ||
        !json_num(cur, "temperature_2m", &v)) {
        return;
    }
    snprintf(s_temp, sizeof(s_temp), "%dC", (int)lroundf(v));
    if (json_num(cur, "apparent_temperature", &v)) {
        snprintf(s_feels, sizeof(s_feels), "%dC", (int)lroundf(v));
    }
    if (json_num(cur, "relative_humidity_2m", &v)) {
        snprintf(s_hum, sizeof(s_hum), "%d%%", (int)lroundf(v));
    }
    if (json_num(cur, "wind_speed_10m", &v)) {
        snprintf(s_wind, sizeof(s_wind), "%.1f m/s", (double)v);
    }
    int code = 0;
    if (json_num(cur, "weather_code", &v)) {
        code = (int)lroundf(v);
    }
    snprintf(s_cond, sizeof(s_cond), "%s", wmo_text(code));

    /* 시간별: 현재 시각과 같은 시간대부터 6개 */
    static char times[48][20];
    int nt = json_str_array(hourly, "time", times, 48);
    float ht[48];
    float hc[48];
    int nh = json_array(hourly, "temperature_2m", ht, 48);
    int nc = json_array(hourly, "weather_code", hc, 48);
    if (nh > nc) {
        nh = nc;
    }
    if (nh > nt) {
        nh = nt;
    }
    s_nh = 0;
    if (nh > 0) {
        int start = 0;
        char nowt[20] = "";
        const char *tk = find_key(cur, "time");
        if (tk) {
            const char *q = strchr(tk, ':');
            if (q) {
                q = strchr(q, '"');
                if (q) {
                    const char *e = strchr(q + 1, '"');
                    if (e && (size_t)(e - q - 1) < sizeof(nowt)) {
                        memcpy(nowt, q + 1, (size_t)(e - q - 1));
                        nowt[e - q - 1] = '\0';
                    }
                }
            }
        }
        if (nowt[0]) {
            for (int i = 0; i < nt; ++i) {
                if (strncmp(times[i], nowt, 13) == 0) {
                    start = i;
                    break;
                }
            }
        }
        for (int i = 0; i < 6 && start + i < nh; ++i) {
            const char *t = times[start + i];
            const char *colon = strrchr(t, 'T');
            snprintf(s_hours[s_nh].hour, sizeof(s_hours[0].hour), "%s",
                     colon ? colon + 1 : t);
            if (strlen(s_hours[s_nh].hour) > 2) {
                s_hours[s_nh].hour[2] = '\0';
            }
            s_hours[s_nh].temp = (int)lroundf(ht[start + i]);
            s_hours[s_nh].code = (int)lroundf(hc[start + i]);
            ++s_nh;
        }
    }

    /* 3일: 날짜 라벨은 MM/DD */
    static char dtimes[8][20];
    int ndt = json_str_array(daily, "time", dtimes, 8);
    float dmax[8], dmin[8], dcode[8];
    int nmax = json_array(daily, "temperature_2m_max", dmax, 8);
    int nmin = json_array(daily, "temperature_2m_min", dmin, 8);
    int ncod = json_array(daily, "weather_code", dcode, 8);
    int n = nmax < nmin ? nmax : nmin;
    if (n > ncod) {
        n = ncod;
    }
    if (n > ndt) {
        n = ndt;
    }
    s_nd = 0;
    for (int i = 0; i < n && i < 3; ++i) {
        const char *d = dtimes[i];
        if (strlen(d) >= 10) {
            snprintf(s_days[s_nd].day, sizeof(s_days[0].day), "%c%c/%c%c",
                     d[5], d[6], d[8], d[9]);
        } else {
            snprintf(s_days[s_nd].day, sizeof(s_days[0].day), "%s", d);
        }
        s_days[s_nd].tmax = (int)lroundf(dmax[i]);
        s_days[s_nd].tmin = (int)lroundf(dmin[i]);
        s_days[s_nd].code = (int)lroundf(dcode[i]);
        ++s_nd;
    }
    clean_ascii(s_place);
    clean_ascii(s_temp);
    clean_ascii(s_cond);
    clean_ascii(s_feels);
    clean_ascii(s_hum);
    clean_ascii(s_wind);
}

/* 도시 이름이면 Open-Meteo 지오코딩으로 좌표를 찾는다. */
static bool geocode_place(const char *name)
{
    char enc[96];
    char url[192];
    char *buf = (char *)heap_caps_malloc(WX_BUF, MALLOC_CAP_SPIRAM);
    if (!buf) {
        buf = (char *)malloc(WX_BUF);
    }
    if (!buf) {
        return false;
    }
    url_encode(name, enc, sizeof(enc));
    snprintf(url, sizeof(url),
             "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=1"
             "&language=en&format=json", enc);
    bool ok = false;
    if (wx_get(url, buf, WX_BUF) > 0) {
        float la = 0, lo = 0;
        if (json_num(buf, "latitude", &la) && json_num(buf, "longitude", &lo)) {
            s_lat = la;
            s_lon = lo;
            const char *k = find_key(buf, "name");
            if (k) {
                const char *q = strchr(k, '"');
                if (q) {
                    q = strchr(q + 1, '"');
                }
                if (q) {
                    const char *e = strchr(q + 1, '"');
                    if (e) {
                        size_t len = (size_t)(e - q - 1);
                        if (len > sizeof(s_place) - 1) {
                            len = sizeof(s_place) - 1;
                        }
                        memcpy(s_place, q + 1, len);
                        s_place[len] = '\0';
                        for (char *pc = s_place; *pc; ++pc) {
                            if (*pc >= 'a' && *pc <= 'z') {
                                *pc = (char)(*pc - 32);
                            }
                        }
                    }
                }
            }
            ok = true;
        }
    }
    heap_caps_free(buf);
    return ok;
}

static void weather_task(void *arg)
{
    uint32_t gen = (uint32_t)(uintptr_t)arg;
    char url[320];
    char loc[96] = "";

    /* 위치 문자열: "lat,lon" 이면 좌표, 아니면 지오코딩 */
    if (strchr(s_weather_location, ',')) {
        float la = 0, lo = 0;
        if (sscanf(s_weather_location, "%f,%f", &la, &lo) == 2 &&
            fabsf(la) <= 90 && fabsf(lo) <= 180) {
            s_lat = la;
            s_lon = lo;
        }
    } else if (s_weather_location[0]) {
        if (strcmp(s_weather_location, "POHANG") == 0) {
            s_lat = 36.0704f;
            s_lon = 129.3348f;
            snprintf(s_place, sizeof(s_place), "POHANG");
        } else {
            geocode_place(s_weather_location);
        }
    }

    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,apparent_temperature,"
             "relative_humidity_2m,weather_code,wind_speed_10m"
             "&hourly=temperature_2m,weather_code"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min"
             "&wind_speed_unit=ms&timezone=auto&forecast_days=3",
             (double)s_lat, (double)s_lon);
    (void)loc;

    char *buf = (char *)heap_caps_malloc(WX_BUF, MALLOC_CAP_SPIRAM);
    if (!buf) {
        buf = (char *)malloc(WX_BUF);
    }
    bool ok = false;
    if (buf) {
        int got = wx_get(url, buf, WX_BUF);
        if (got > 0) {
            parse_forecast(buf);
            if (s_temp[0]) {
                ok = true;
                if (flashfs_ready()) {
                    flashfs_write_file("weather.json", buf, (size_t)got, false);
                }
            } else {
                snprintf(s_wx_why, sizeof(s_wx_why), "bad json");
                ESP_LOGW(TAG, "open-meteo %d bytes, parse failed", got);
            }
        } else {
            ESP_LOGW(TAG, "open-meteo failed: %s", s_wx_why);
        }
        heap_caps_free(buf);
    } else {
        snprintf(s_wx_why, sizeof(s_wx_why), "no memory");
    }

    if (!ok && flashfs_ready()) {
        /* 마지막 성공 응답으로 화면을 채운다 */
        char *cache = (char *)heap_caps_malloc(WX_BUF, MALLOC_CAP_SPIRAM);
        if (!cache) {
            cache = (char *)malloc(WX_BUF);
        }
        if (cache) {
            size_t len = 0;
            if (flashfs_read_file("weather.json", cache, WX_BUF, &len) &&
                len > 0) {
                parse_forecast(cache);
                if (s_temp[0]) {
                    ok = true;
                    s_wx_cached = true;
                }
            }
            heap_caps_free(cache);
        }
    }

    if (gen == s_wx_gen) {
        if (ok) {
            s_wx_state = 1;
            s_wx_ms = now_ms();
        } else {
            s_wx_state = 2;
        }
        s_wx_dirty = true;
    }
    s_wx_running = false;
    vTaskDelete(NULL);
}

static void weather_start(bool force)
{
    if (s_wx_running) {
        return;
    }
    if (!force && s_wx_state == 1 && (now_ms() - s_wx_ms) < WX_STALE_MS) {
        return;
    }
    s_wx_state = 0;
    s_wx_cached = false;
    s_wx_why[0] = '\0';
    s_wx_running = true;
    ++s_wx_gen;
    uint32_t gen = s_wx_gen;
    if (xTaskCreate(weather_task, "weather", 7168,
                    (void *)(uintptr_t)gen, 4, NULL) != pdPASS) {
        s_wx_running = false;
        s_wx_state = 2;
        snprintf(s_wx_why, sizeof(s_wx_why), "no memory");
    }
}

void weather_redraw(void)
{
    const char *label = s_place;
    if (s_weather_location[0] && !strchr(s_weather_location, ',')) {
        label = s_weather_location;
    }
    ui_draw_weather(&s_ui, s_wx_state, s_page, label, s_temp, s_cond, s_feels,
                    s_hum, s_wind, s_hours, s_nh, s_days, s_nd, s_frame,
                    s_wx_cached, s_wx_why);
}

void weather_open(void)
{
    s_hmi = HMI_WEATHER;
    s_nav_ms = now_ms();
    s_anim_ms = now_ms();
    if (s_weather_location[0] == '\0') {
        snprintf(s_weather_location, sizeof(s_weather_location), "POHANG");
    }
    weather_start(false);
    weather_redraw();
}

void weather_set_mode(int mode)
{
    (void)mode;
}

void weather_page_move(int d)
{
    s_page = (s_page + (d > 0 ? 1 : -1) + 2) % 2;
    weather_redraw();
}

void weather_refresh(void)
{
    weather_start(true);
    weather_redraw();
}

void weather_location_changed(void)
{
    s_wx_state = 0;
    s_wx_ms = 0;
    ++s_wx_gen;
    s_page = 0;
}

float weather_lat(void) { return s_lat; }

float weather_lon(void) { return s_lon; }

void weather_poll(void)
{
    if (s_hmi == HMI_WEATHER && !s_wx_running && s_wx_state == 0) {
        weather_redraw();
    }
    if (s_hmi == HMI_WEATHER) {
        bool anim = true;
        if (s_anim_on == false) {
            anim = false;
        }
        if (anim && (now_ms() - s_anim_ms) >= 100u) {
            s_anim_ms = now_ms();
            ++s_frame;
            if (s_wx_state != 0) {
                weather_redraw();
            }
        }
    }
    if (s_wx_dirty) {
        s_wx_dirty = false;
        if (s_hmi == HMI_WEATHER) {
            weather_redraw();
        }
    }
}
