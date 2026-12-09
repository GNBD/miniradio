/*
 * SPDX-License-Identifier: MIT
 *
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * miniradio main firmware.
 * HMI state machine, input handling, RDS/battery/power management.
 *
 * Input map:
 *   encoder turn        = frequency / volume / menu navigation
 *   encoder short press = enter menu action (menu/option/edit/confirm)
 *   encoder long press  = volume mode (back/cancel)
 *
 * This source file is licensed under the MIT License.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_check.h"
#include "esp_task_wdt.h"
#include "esp_sleep.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif_sntp.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_core_dump.h"
#include "esp_littlefs.h"
#include "esp_heap_caps.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"

#include "board.h"
#include "si4732.h"
#include "si4732_patch.h"
#include "band.h"
#include "display.h"
#include "ui.h"
#include "splash.h"
#include "encoder.h"
#include "audio.h"
#include "storage.h"
#include "battery.h"
#include "rds.h"
#include "app.h"
#include "menu_data.h"
#include "mod_runtime.h"
#include "ui_runtime.h"
#include "ui_exlu.h"
#include "ui_exlu_app.h"
#include "ui_lua.h"
#include "decode.h"
#include "weather.h"
#include "hmi.h"
#include "ui_shell.h"
#include "wifi_ui.h"
#include "addons.h"
#include "lang.h"
#include "console.h"
#include "flashfs.h"
#include "wifi.h"
#include "ble.h"
#include "net_bridge.h"
#include "ui_queue.h"

const char *TAG = "main";
bool     s_tune_save_pending;
uint32_t s_tune_save_ms;



int s_quick_cursor;
int64_t s_clock_saved_utc;
bool s_auto_bright;
int  s_cpu_saved = 80;
bool s_digit_swallow;
uint32_t s_input_lock;
static uint32_t s_overlay_seq;
uint32_t s_setup_reboot_ms;
void power_save_set(bool on)
{
    if (on) {
        if (!s_power_save) {
            s_cpu_saved = s_cpu_mhz;
        }
        s_power_save = true;
        s_cpu_mhz = 80;
    } else {
        s_power_save = false;
        s_cpu_mhz = (s_cpu_saved >= 80) ? s_cpu_saved : 80;
    }
    cpu_apply(s_cpu_mhz);
    brightness_apply();
    wifi_update_tx_power();
}

int mode_slot(radio_mode_t m)
{
    return (m == RADIO_MODE_FM) ? 0 : (m == RADIO_MODE_AM ? 1 : 2);
}

const char *mode_str(radio_mode_t m)
{
    switch (m) {
    case RADIO_MODE_FM:  return "FM";
    case RADIO_MODE_AM:  return "AM";
    case RADIO_MODE_LSB: return "LSB";
    case RADIO_MODE_USB: return "USB";
    }
    return "?";
}

int step_count(int slot)
{
    return (slot == 0) ? FM_STEP_COUNT
         : (slot == 1 ? AM_STEP_COUNT : SSB_STEP_COUNT);
}

uint32_t step_at(int slot, int idx)
{
    switch (slot) {
    case 0:  return FM_STEPS[idx % FM_STEP_COUNT];
    case 1:  return AM_STEPS[idx % AM_STEP_COUNT];
    default: return SSB_STEPS[idx % SSB_STEP_COUNT];
    }
}

uint32_t eff_step_hz(void)
{
    int slot = mode_slot(s_ui.mode);
    /* 밴드별 스텝이 있으면 그 밴드의 설정을쓴다(MW/LW/SW 각각 독립).
       없으면 기존 모드별 설정, 그것도 없으면 대역 기본값. */
    int idx = -1;
    if (s_ui.band_idx >= 0 && s_ui.band_idx < STORAGE_BAND_MEM) {
        idx = s_band_step[s_ui.band_idx];
    }
    if (idx < 0) {
        idx = s_step_idx[slot];
    }
    if (idx < 0) {
        return band_table[s_ui.band_idx].step_hz;
    }
    return step_at(slot, idx);
}

int step_idx_cur(void)
{
    int idx = -1;
    if (s_ui.band_idx >= 0 && s_ui.band_idx < STORAGE_BAND_MEM) {
        idx = s_band_step[s_ui.band_idx];
    }
    if (idx < 0) {
        idx = s_step_idx[mode_slot(s_ui.mode)];
    }
    return idx;
}

void set_step_idx_cur(int idx)
{
    if (s_ui.band_idx >= 0 && s_ui.band_idx < STORAGE_BAND_MEM) {
        s_band_step[s_ui.band_idx] = (int8_t)idx;
    }
}

void sync_step(void)
{
    s_ui.step_hz = (int)eff_step_hz();
    s_ui.bw_code = s_bw[mode_slot(s_ui.mode)];
    s_ui.bfo_hz = s_bfo;
    s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_ui.ats_slot = ats_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
}

void mark_change(void)
{
    s_ui.preset_slot = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_ui.ats_slot = ats_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
    s_dirty = true;
    s_change_ms = now_ms();
    if (s_sleep_min > 0) {
        s_sleep_deadline = s_change_ms + (uint32_t)s_sleep_min * 60000u;
        s_sleep_armed = true;
    }
}

/* 토스트가 덮는 영역: 지우는 순간 그 부분만 되돌린다 */
#define TOAST_X 60
#define TOAST_Y 122
#define TOAST_W 200
#define TOAST_H 40

static uint16_t *s_toast_bg;
static bool s_toast_saved;

void toast_save_bg(void)
{
    if (s_toast_saved) {
        return;
    }
    if (!s_toast_bg) {
        s_toast_bg = (uint16_t *)heap_caps_malloc(TOAST_W * TOAST_H * 2,
                                                  MALLOC_CAP_SPIRAM |
                                                  MALLOC_CAP_8BIT);
    }
    if (!s_toast_bg) {
        return;
    }
    s_toast_saved = (display_read_rect(TOAST_X, TOAST_Y, TOAST_W, TOAST_H,
                                       s_toast_bg) == ESP_OK);
}

void toast_restore_bg(void)
{
    if (s_toast_saved && s_toast_bg) {
        display_draw_rgb565(TOAST_X, TOAST_Y, TOAST_W, TOAST_H, s_toast_bg);
    }
    s_toast_saved = false;
}

void toast(const char *text)
{
    if (!text) {
        return;
    }
    if (!display_owner_is_current()) {
        /* 다른 태스크(웹·BLE·애드온)는 메인 루프에 표시만 요청한다 */
        ui_req_push(UI_REQ_TOAST, 0, text);
        return;
    }
    s_toast_saved = false;             /* 새 배경을 다시 잡는다 */
    toast_save_bg();
    snprintf(s_toast, sizeof(s_toast), "%s", text);
    s_toast_ms = now_ms();
    ui_draw_hint(&s_ui, s_toast);
}

/* 입력이 들어오면 타이머만 늘린다 (조작 중에는 계속 보인다) */
void toast_keep(void)
{
    if (s_toast[0]) {
        s_toast_ms = now_ms();
    }
}

bool toast_active(void)
{
    return s_toast[0] && (now_ms() - s_toast_ms) < TOAST_TIME;
}

void toast_redraw(void)
{
    if (toast_active()) {
        ui_draw_hint(&s_ui, s_toast);
    }
}

/* ---------------------------------------------------------- 오디오 제어 */

esp_err_t radio_set_volume(void)
{
    return audio_set_volume(s_ui.volume);
}

int mode_dsp_slot(radio_mode_t m)
{
    switch (m) {
    case RADIO_MODE_FM:  return 0;
    case RADIO_MODE_AM:  return 1;
    case RADIO_MODE_LSB: return 2;
    default:             return 3;
    }
}

/* AGC control: -1 = AUTO, 0..N = AGC off with a fixed gain index.
   FM LNA index range is 0..26; AM/SSB AGC index range is 0..37. */
uint8_t agc_max_idx(void)
{
    return (s_radio.func == SI4732_FUNC_FM) ? 26u : 37u;
}

int agc_sel_index(void)
{
    if (s_agc_idx < 0) {
        return 0;                 /* AUTO */
    }
    if (s_agc_idx == 0) {
        return 1;                 /* OFF (same as index 0) */
    }
    return (int)s_agc_idx + 1;    /* slider value: 2..N+1 */
}

const char *agc_label(void)
{
    static char buf[8];
    if (s_agc_idx < 0) {
        return "AUTO";
    }
    if (s_agc_idx == 0) {
        return "OFF";
    }
    snprintf(buf, sizeof(buf), "%d", (int)s_agc_idx);
    return buf;
}

void agc_apply(void)
{
    if (!s_radio_ok) {
        return;
    }
    esp_err_t err;
    uint8_t idx = (s_agc_idx < 0) ? 0u : (uint8_t)s_agc_idx;
    if (idx > agc_max_idx()) {
        idx = agc_max_idx();
    }
    if (s_radio.func == SI4732_FUNC_FM) {
        err = (s_agc_idx < 0)
              ? si4732_fm_agc_override(&s_radio, false, 0)
              : si4732_fm_agc_override(&s_radio, true, idx);
    } else {
        err = (s_agc_idx < 0)
              ? si4732_set_am_agc(&s_radio, true)
              : si4732_set_am_agc_attn(&s_radio, idx);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "agc apply failed (%s)", esp_err_to_name(err));
    }
}

void dsp_apply(void)
{
    if (!s_radio_ok) {
        return;
    }
    if (s_radio.func == SI4732_FUNC_FM) {
        si4732_set_fm_soft_mute(&s_radio, 16);
        agc_apply();
    } else {
        agc_apply();
        si4732_set_am_avc_max_gain(&s_radio, s_avc);
        si4732_set_am_soft_mute(&s_radio, s_softmute);
    }
}

esp_err_t cpu_apply(int mhz)
{
#if CONFIG_PM_ENABLE
    esp_pm_config_t cfg = {
        .max_freq_mhz = mhz,
        .min_freq_mhz = mhz,
        .light_sleep_enable = false,
    };
    return esp_pm_configure(&cfg);
#else
    (void)mhz;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
int s_kp_mode;

void sleep_check(uint32_t now)
{
    if (s_sleep_min == 0) {
        s_sleep_armed = false;
        return;
    }
    if (!s_sleep_armed) {
        s_sleep_armed = true;
        s_sleep_deadline = now + (uint32_t)s_sleep_min * 60000u;
        return;
    }
    {
        int32_t remain = (int32_t)(s_sleep_deadline - now);
        if (remain > 0) {
            return;
        }
    }
    ESP_LOGI(TAG, "sleep timer expired, entering deep sleep (reset to wake)");

    /* 오디오/표시/라디오 전원 차단 */
    board_amp(false);
    display_set_backlight(false);
    if (s_radio_ok) {
        si4732_power_down(&s_radio);
    }
    gpio_set_level((gpio_num_t)BOARD_RADIO_EN_GPIO, 0);

    /* 저장 대기 중인 설정을 마저 기록 */
    if (s_dirty || s_tune_save_pending) {
        do_save();
    }

    /* 슬립 중 전원 제어핀 상태 고정 (LDO/앰프/백라이트 OFF 유지) */
    gpio_hold_en((gpio_num_t)BOARD_RADIO_EN_GPIO);
    gpio_hold_en((gpio_num_t)BOARD_AMP_EN_GPIO);
    gpio_hold_en((gpio_num_t)BOARD_LCD_BL_GPIO);
    gpio_deep_sleep_hold_en();

    /* 웨이크 소스 없이 딥슬립: 리셋(전원 재투입) 전까지 유지 */
    ESP_LOGI(TAG, "deep sleep: all wake sources disabled (boot reason after "
                  "power cycle will show DEEPSLEEP, a reset shows another code)");
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_deep_sleep_start();
}

static bool redraw_overlay_page(void)
{
    switch (s_hmi) {
    case HMI_MENU:
        if (!anim_busy()) {
            shell_draw();
        }
        return true;
    case HMI_FAV:
        ui_draw_radio_panel(&s_ui);
        fav_side_draw();
        return true;
    case HMI_ATS_LIST:
        ui_draw_radio_panel(&s_ui);
        ats_side_draw();
        return true;
    case HMI_OPT:
        ui_draw_options(&s_opt);
        return true;
    case HMI_VOL:
        slider_volume_draw(&s_ui);
        return true;
    case HMI_BRT:
        slider_bright_draw();
        return true;
    default:
        return false;
    }
}

char s_reset_reason[16] = "POWERON";
static bool s_reset_bad;
static bool s_reset_written;

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:   return "POWERON";
    case ESP_RST_EXT:       return "EXT_PIN";
    case ESP_RST_SW:        return "SOFTWARE";
    case ESP_RST_PANIC:     return "PANIC";
    case ESP_RST_INT_WDT:   return "INT_WDT";
    case ESP_RST_TASK_WDT:  return "TASK_WDT";
    case ESP_RST_WDT:       return "WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "SDIO";
    default:                return "OTHER";
    }
}

/* ------------------------------------------------- BLE 원격 명령 처리 */

static void ble_build_status(char *msg, size_t n)
{
    int rssi = s_ui.have_rsq ? (int)s_ui.rsq.rssi : 0;
    int snr = s_ui.have_rsq ? (int)s_ui.rsq.snr : 0;
    int batt = s_ui.have_battery ? (int)s_ui.battery.percent : -1;
    int mv = s_ui.have_battery ? (int)s_ui.battery.millivolt : -1;
    snprintf(msg, n, "%lu,%d,%d,%u,%d,%d,%d,%d,%d",
             (unsigned long)s_ui.freq_hz, (int)s_ui.mode, s_ui.band_idx,
             (unsigned)audio_get_volume(), rssi, snr, batt, ble_get_state(), mv);
}

/* RDS / EiBi 방송국 텍스트 */
static void ble_station_text(char *out, size_t n)
{
    out[0] = '\0';
    if (s_ui.mode == RADIO_MODE_FM && s_rds.ps_valid && s_rds.ps[0]) {
        snprintf(out, n, "%s", s_rds.ps);
    } else if (s_rds.rt_valid && s_rds.rt[0]) {
        snprintf(out, n, "%s", s_rds.rt);
    } else if (s_ui.station && s_ui.station[0]) {
        snprintf(out, n, "%s", s_ui.station);
    }
}

static void ble_send_status(void)
{
    char msg[96];
    ble_build_status(msg, sizeof(msg));
    ble_notify(msg, strlen(msg));
}

static void ble_send_presets(void)
{
    char buf[80];
    snprintf(buf, sizeof(buf), "PC,%d", s_presets.count);
    ble_notify(buf, strlen(buf));
    for (int i = 0; i < s_presets.count; ++i) {
        preset_entry_t *e = &s_presets.slot[i];
        const char *nm = s_pnames.name[i];
        snprintf(buf, sizeof(buf), "P,%d,%lu,%d,%d,%s", i,
                 (unsigned long)e->freq_hz, e->band, e->mode, nm);
        if (!ble_notify(buf, strlen(buf))) {
            snprintf(buf, sizeof(buf), "P,%d,%lu,%d,%d", i,
                     (unsigned long)e->freq_hz, e->band, e->mode);
            ble_notify(buf, strlen(buf));
            snprintf(buf, sizeof(buf), "N,%d,%s", i, nm);
            ble_notify(buf, strlen(buf));
        }
    }
    ble_notify("PE", 2);
}

/* 원격 볼륨 변경 시 라디오 화면에도 VOL 오버레이 표시 */
static void ble_volume_osd(void)
{
    s_ui.volume = audio_get_volume();
    if (s_hmi == HMI_TUNE) {
        open_brightness();
    } else if (s_hmi == HMI_VOL) {
        s_vol_ms = now_ms();
        slider_volume_draw(&s_ui);
    } else {
        ui_draw_status(&s_ui);
    }
}

/* -------------------------------------------------- Radio 설정 스냅샷 */

static void ble_send_settings(void)
{
    char buf[220];
    int slot = mode_slot(s_ui.mode);

    /* 튜닝 스텝: 선택 인덱스, 개수, 각 스텝(Hz) */
    int sel = opt_sel(HMI_MENU, RM_STEP);
    int cnt = step_count(slot) + 1;
    int n = snprintf(buf, sizeof(buf), "RSTEP,%d,%d", sel, cnt);
    for (int i = 0; i < cnt && n < (int)sizeof(buf) - 12; ++i) {
        uint32_t hz = (i == 0) ? 0 : step_at(slot, i - 1);
        n += snprintf(buf + n, sizeof(buf) - n, ",%lu", (unsigned long)hz);
    }
    ble_notify(buf, strlen(buf));

    /* 대역폭: 선택 인덱스, 개수, 라벨(| 구분) */
    static const char *fm[]  = {"AUTO", "40K", "60K", "84K", "110K"};
    static const char *am[]  = {"1K", "1.8K", "2K", "2.5K", "3K", "4K", "6K"};
    static const char *ssb[] = {"500", "1K", "1.2K", "2.2K", "3K", "4K"};
    sel = opt_sel(HMI_MENU, RM_BW);
    cnt = bw_max() + 1;
    n = snprintf(buf, sizeof(buf), "RBW,%d,%d,", sel, cnt);
    for (int i = 0; i < cnt && n < (int)sizeof(buf) - 10; ++i) {
        const char *lb = (slot == 0) ? fm[i] : (slot == 1 ? am[i] : ssb[i]);
        n += snprintf(buf + n, sizeof(buf) - n, "%s%s", i ? "|" : "", lb);
    }
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RAGC,%d,%d",
             opt_sel(HMI_MENU, RM_AGC), (int)agc_max_idx());
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RSQ,%d", opt_sel(HMI_MENU, RM_SQUELCH));
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RRDS,%d", opt_sel(HMI_MENU, RM_RDS));
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RSTE,%d", opt_sel(HMI_MENU, RM_STEREO));
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RDE,%d", opt_sel(HMI_MENU, RM_DEEMPH));
    ble_notify(buf, strlen(buf));

    snprintf(buf, sizeof(buf), "RMODE,%d,%d", (int)s_ui.mode,
             band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM ? 1 : 0);
    ble_notify(buf, strlen(buf));
}

static void ble_apply_cmd(int c, int arg)
{
    switch (c) {
    case 'U':
        remote_tune_step(1);
        break;

    case 'D':
        remote_tune_step(-1);
        break;

    case 'u':
        set_band((s_ui.band_idx + 1) % (int)band_count);
        page_radio();
        break;

    case 'd':
        set_band((s_ui.band_idx + (int)band_count - 1) % (int)band_count);
        page_radio();
        break;

    case 'M': {
        static const radio_mode_t seq[] = {
            RADIO_MODE_FM, RADIO_MODE_AM, RADIO_MODE_LSB, RADIO_MODE_USB
        };
        radio_mode_t m = seq[0];
        for (int i = 0; i < 4; ++i) {
            if (seq[i] == s_ui.mode) {
                m = seq[(i + 1) % 4];
                break;
            }
        }
        if (band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM) {
            m = RADIO_MODE_FM;
        } else if (m == RADIO_MODE_FM) {
            m = RADIO_MODE_AM;
        }
        if (m != s_ui.mode) {
            s_ui.mode = m;
            sync_step();
            apply_step_snap();
            radio_apply();
            mark_change();
            s_freq_dirty = true;
            page_radio();
        }
    } break;

    case '+':
    case '-': {
        int v = (int)audio_get_volume() + (c == '+' ? 1 : -1);
        if (v < 0) { v = 0; }
        if (v > AUDIO_VOLUME_MAX) { v = AUDIO_VOLUME_MAX; }
        audio_set_volume((uint8_t)v);
        s_ui.volume = audio_get_volume();
        mark_change();
        ble_volume_osd();
        break;
    }

    case 'V': {
        int v = arg;
        if (v < 0) { v = 0; }
        if (v > AUDIO_VOLUME_MAX) { v = AUDIO_VOLUME_MAX; }
        audio_set_volume((uint8_t)v);
        s_ui.volume = audio_get_volume();
        mark_change();
        ble_volume_osd();
        break;
    }

    case 'F': {
        /* 절대 주파수 설정 (Hz) */
        uint32_t f = band_clamp_freq(s_ui.band_idx, (uint32_t)arg);
        s_ui.freq_hz = f;
        sync_step();
        apply_step_snap();
        f = s_ui.freq_hz;
        if (radio_tune() != ESP_OK) {
            ESP_LOGW(TAG, "remote freq failed");
        }
        s_freq_dirty = true;
        s_ui.preset_slot = preset_index_for_freq(f, s_ui.band_idx);
        s_ui.ats_slot = ats_index_for_freq(f, s_ui.band_idx);
        mark_change();
        if (s_hmi == HMI_TUNE) {
            ui_draw_radio_freq(&s_ui);
        } else {
            page_radio();
        }
        break;
    }

    case 'B':
        if (arg >= 0 && arg < (int)band_count) {
            set_band(arg);
            page_radio();
        }
        break;

    case 'O': {
        /* 절대 모드 설정 (radio_mode_t) */
        radio_mode_t m = (radio_mode_t)arg;
        if (band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM) {
            m = RADIO_MODE_FM;
        } else if (m == RADIO_MODE_FM || m > RADIO_MODE_USB) {
            m = RADIO_MODE_AM;
        }
        if (m != s_ui.mode) {
            s_ui.mode = m;
            sync_step();
            apply_step_snap();
            radio_apply();
            mark_change();
            s_freq_dirty = true;
            page_radio();
        }
        break;
    }

    case 'S':
        seek_start(true);
        break;

    case 's':
        seek_start(false);
        break;

    case 'P':
        if (s_presets.count > 0) {
            int cur = preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx);
            int next = (cur + 1) % s_presets.count;
            tune_entry(&s_presets.slot[next]);
            page_radio();
        }
        break;

    case 'W':
        s_wifi_mode = (uint8_t)((s_wifi_mode + 1) % 3);
        if (s_wifi_mode == 0) {
            wifi_off();
        } else if (s_wifi_mode == 1) {
            if (wifi_start_ap() != ESP_OK) { s_wifi_mode = 0; }
        } else {
            if (s_wifi_ssid[0] && wifi_sta_connect() == ESP_OK) {
                /* 연결 시도 */
            } else {
                s_wifi_mode = 0;
                wifi_off();
            }
        }
        s_ui.wifi_state = s_wifi_mode;
        ui_refresh_top();
        break;

    case 'Q':
        ble_send_status();
        break;

    case 'L':
        ble_send_presets();
        break;

    case 'y':
        on_encoder(-1);
        break;

    case 'Y':
        on_encoder(1);
        break;

    case 'j':
        on_button(false);
        break;

    case 'J':
        on_button(true);
        break;

    case 'g':
        ble_send_settings();
        break;

    case 'c': {
        static const uint8_t map[] = {
            RM_STEP, RM_BW, RM_AGC, RM_SQUELCH,
            RM_RDS, RM_STEREO, RM_DEEMPH,
        };
        int item = arg & 0xFF;
        int val = (arg >> 8) & 0xFF;
        if (item >= 0 && item < (int)(sizeof(map) / sizeof(map[0]))) {
            opt_apply(HMI_MENU, map[item], val);
            ble_send_settings();
            ble_send_status();
        }
        break;
    }

    case 'T':
        if (arg >= 0 && arg < s_presets.count) {
            tune_entry(&s_presets.slot[arg]);
            page_radio();
        }
        break;

    case 'K':
        if (preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx) < 0 &&
            s_presets.count < STORAGE_PRESET_SLOTS) {
            int i = s_presets.count++;
            s_presets.slot[i].freq_hz = s_ui.freq_hz;
            s_presets.slot[i].band = (uint8_t)s_ui.band_idx;
            s_presets.slot[i].mode = (uint8_t)s_ui.mode;
            s_pnames.name[i][0] = '\0';
            storage_save_presets(&s_presets);
            storage_save_names(&s_pnames);
            toast("PRESET SAVED");
        } else {
            toast("ALREADY SAVED");
        }
        ble_send_presets();
        break;

    case 'X':
        if (arg >= 0 && arg < s_presets.count) {
            for (int i = arg; i < s_presets.count - 1; ++i) {
                s_presets.slot[i] = s_presets.slot[i + 1];
                memcpy(s_pnames.name[i], s_pnames.name[i + 1],
                       STORAGE_NAME_LEN);
            }
            s_presets.count--;
            s_pnames.name[s_presets.count][0] = '\0';
            storage_save_presets(&s_presets);
            storage_save_names(&s_pnames);
            toast("PRESET DELETED");
        }
        ble_send_presets();
        break;

    default:
        break;
    }
}

/* ------------------------------------------------- BLE 시간 동기화 */

static volatile bool s_ble_time_busy;
static volatile uint32_t s_ble_time_ok_ms;
static uint32_t s_ble_time_try_ms;

static void ble_time_task(void *arg)
{
    (void)arg;
    uint64_t epoch = 0;
    if (net_bridge_request_time(&epoch, 6000) == 0) {
        s_clock_base = (int64_t)epoch;
        s_clock_ms0 = now_ms();
        s_clock_set = true;
        s_ble_time_ok_ms = now_ms();
        clock_save_now();
        clock_update();
        ui_refresh_top();
        ESP_LOGI(TAG, "time via BLE: %lld", (long long)epoch);
    } else {
        ESP_LOGW(TAG, "time via BLE failed");
    }
    s_ble_time_busy = false;
    vTaskDelete(NULL);
}

static void ble_time_poll(uint32_t now)
{
    if (ble_get_state() != 2 || s_ble_time_busy) {
        return;
    }
    bool due = !s_clock_set ||
               (uint32_t)(now - s_ble_time_ok_ms) > (6u * 3600u * 1000u);
    if (!due) {
        return;
    }
    if (s_ble_time_try_ms != 0 && (uint32_t)(now - s_ble_time_try_ms) < 3000u) {
        return;
    }
    s_ble_time_try_ms = now;
    s_ble_time_busy = true;
    if (xTaskCreate(ble_time_task, "bletime", 4096, NULL, 3, NULL) != pdPASS) {
        s_ble_time_busy = false;
    }
}

/* ------------------------------------------------------------ 진단 로그 */

/* 스택 여유가 1 KB 미만인 태스크를 경고한다 (정지/오버플로 조기 감지). */
static void log_low_stacks(void)
{
    static TaskStatus_t ts[24];
    UBaseType_t n = uxTaskGetSystemState(ts, 24, NULL);
    for (UBaseType_t i = 0; i < n; ++i) {
        if (ts[i].usStackHighWaterMark < 1024) {
            ESP_LOGW(TAG, "low stack: %s  %u B free", ts[i].pcTaskName,
                     (unsigned)ts[i].usStackHighWaterMark);
        }
    }
}

/* 1분에 한 번: 힙/PSRAM/스택 여유와 프레임 계측치를 남긴다.
   실기에서 장시간 돌린 뒤 추세를 보기 위한 것이고 화면에는 아무 영향이 없다. */
static void health_log(uint32_t now)
{
    static uint32_t s_last;
    if (s_last && (uint32_t)(now - s_last) < 60000u) {
        return;
    }
    s_last = now;
    uint32_t flushes = 0, pixels = 0;
    uint64_t us = 0;
    display_stats(&flushes, &pixels, &us);
    bool wdt = false;
#ifdef CONFIG_ESP_TASK_WDT_EN
    wdt = true;
#endif
    ESP_LOGI(TAG, "health: int=%u/%u min=%u blk=%u | psram=%u/%u min=%u blk=%u | "
                  "stack=%u wdt=%d flush=%u px=%u us=%u drop=%u/%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_total_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)uxTaskGetStackHighWaterMark(NULL),
             wdt ? 1 : 0,
             (unsigned)flushes, (unsigned)pixels, (unsigned)us,
             (unsigned)ui_req_dropped(), (unsigned)display_cmd_dropped());
    log_low_stacks();
}

/* 비정상 리셋(패닉/WDT/브라운아웃) 후 부팅 시 오류 화면.
   coredump 가 flash 에 남아 있으면 함께 알린다. */
static void crash_report_screen(void)
{
    char b[72];
    size_t addr = 0, sz = 0;
    bool core = (esp_core_dump_image_get(&addr, &sz) == ESP_OK && sz > 0);

    display_fill_screen(0x0000);
    display_draw_text((int16_t)(UI_W / 2), 8, "! SYSTEM ERROR !",
                      DISPLAY_FONT_SMALL, 0xF800, 0x0000, DISPLAY_DATUM_TC);
    snprintf(b, sizeof(b), "reset: %s", s_reset_reason);
    display_draw_text(10, 30, b, DISPLAY_FONT_SMALL, 0xFFFF, 0x0000,
                      DISPLAY_DATUM_TL);
    snprintf(b, sizeof(b), "core dump: %s", core ? "saved" : "none");
    display_draw_text(10, 48, b, DISPLAY_FONT_SMALL,
                      core ? 0xFFE0 : 0x8410, 0x0000, DISPLAY_DATUM_TL);
    snprintf(b, sizeof(b), "uptime: %lu s",
             (unsigned long)(now_ms() / 1000));
    display_draw_text(10, 66, b, DISPLAY_FONT_SMALL, 0xFFFF, 0x0000,
                      DISPLAY_DATUM_TL);
    snprintf(b, sizeof(b), "int RAM: %u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    display_draw_text(10, 84, b, DISPLAY_FONT_SMALL, 0xFFFF, 0x0000,
                      DISPLAY_DATUM_TL);
    display_draw_text(10, 108, "Hold button to boot",
                      DISPLAY_FONT_TINY, 0x8410, 0x0000, DISPLAY_DATUM_TL);
    display_flush();

    /* 자동 진행 없음: 버튼을 약 0.8초 이상 누르고 있어야 부팅한다. */
    uint32_t held = 0;
    for (;;) {
        if (gpio_get_level((gpio_num_t)BOARD_ENC_PUSH_GPIO) == 0) {
            if (++held >= 16) {
                break;
            }
        } else {
            held = 0;
        }
        vTaskDelay(TICK_MS(50));
    }
    /* 한 번 보여준 뒤 지운다: 다음 부팅에서 같은 오류 화면을 반복하지 않는다 */
    if (core) {
        esp_core_dump_image_erase();
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(board_power_init());
    {
        esp_reset_reason_t rr = esp_reset_reason();
        snprintf(s_reset_reason, sizeof(s_reset_reason), "%s",
                 reset_reason_str(rr));
        s_reset_bad = (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT ||
                       rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT ||
                       rr == ESP_RST_BROWNOUT);
        ESP_LOGI(TAG, "reset reason=%d (%s) wakeup=%d%s", (int)rr,
                 s_reset_reason, (int)esp_sleep_get_wakeup_cause(),
                 s_reset_bad ? " [abnormal]" : "");
    }
    s_clock_ms0 = now_ms();
    s_periodic_ms = now_ms();
    s_last_input_ms = now_ms();

    if (storage_init() != ESP_OK) {
        ESP_LOGW(TAG, "NVS init failed");
    }
    if (storage_load_weather_location(s_weather_location,
                                      sizeof(s_weather_location)) != ESP_OK ||
        s_weather_location[0] == '\0') {
        snprintf(s_weather_location, sizeof(s_weather_location), "POHANG");
    }
    storage_settings_t settings;
    esp_err_t settings_err = storage_load_settings(&settings);
    restore_settings(&settings);
    radio_hicut_load();
    decode_opts_load();
    /* 저장된 클럭을 부팅 시점에 실제로 적용한다.
       (restore_settings는 값만 복원하고 하드웨어에는 반영하지 않는다) */
    if (cpu_apply(s_cpu_mhz) != ESP_OK) {
        ESP_LOGW(TAG, "cpu_apply(%d) failed", s_cpu_mhz);
    }
    {
        bool setup_done = false;
        esp_err_t setup_err = storage_load_setup_done(&setup_done);
        if (setup_err == ESP_ERR_NOT_FOUND) {
            setup_done = (settings_err == ESP_OK);
            if (setup_done) {
                storage_save_setup_done(true);
            }
        }
        s_setup_done = setup_done;
    }
    {
        int64_t epoch = 0;
        if (storage_load_clock(&epoch) == ESP_OK &&
            epoch > 1700000000LL && epoch < 4102444800LL) {
            s_clock_base = epoch;
            s_clock_ms0 = now_ms();
            s_clock_set = true;
            s_clock_saved_utc = epoch;
        }
    }
    if (storage_load_presets(&s_presets) != ESP_OK) {
        memset(&s_presets, 0, sizeof(s_presets));
    }
    if (storage_load_names(&s_pnames) != ESP_OK) {
        memset(&s_pnames, 0, sizeof(s_pnames));
        s_pnames.magic = STORAGE_MAGIC_NAMES;
    }
    if (storage_load_ats(&s_ats_list) != ESP_OK) {
        memset(&s_ats_list, 0, sizeof(s_ats_list));
    }
    eibi_fs_mount();
    lang_init();
    addons_init();
#if EXLU_ENABLE
    if (s_theme == UI_THEME_CUSTOM) {
        exlu_boot_apply_theme();   /* littlefs 의 테마 EXLU 자동 적용 */
    }
#endif
    ui_runtime_init(s_theme == UI_THEME_CUSTOM);
    if (s_theme == UI_THEME_CUSTOM && !ui_runtime_enabled()) {
        s_theme = 0;
    }
    {
        /* Lua 런타임 자가 점검 (PSRAM 힙/샌드박스 확인) */
        lua_State *L = lua_port_new();
        if (L) {
            const char *e = lua_port_exec(L, "return 1+1", 10, "=selftest");
            ESP_LOGI(TAG, "lua selftest %s", e ? e : "ok");
            lua_port_close(L);
        }
    }
    rds_parser_reset(&s_rds);

    /* 디스플레이 설정 */
    display_config_t lcd_cfg = {
        .pin_wr  = BOARD_LCD_WR_GPIO,
        .pin_rd  = BOARD_LCD_RD_GPIO,
        .pin_cs  = BOARD_LCD_CS_GPIO,
        .pin_dc  = BOARD_LCD_DC_GPIO,
        .pin_rst = BOARD_LCD_RST_GPIO,
        .pin_bl  = BOARD_LCD_BL_GPIO,
        .pin_d  = {
            BOARD_LCD_D0_GPIO, BOARD_LCD_D1_GPIO, BOARD_LCD_D2_GPIO, BOARD_LCD_D3_GPIO,
            BOARD_LCD_D4_GPIO, BOARD_LCD_D5_GPIO, BOARD_LCD_D6_GPIO, BOARD_LCD_D7_GPIO,
        },
        .width   = BOARD_LCD_WIDTH,
        .height  = BOARD_LCD_HEIGHT,
        .rotate_landscape = BOARD_LCD_ROTATE_LANDSCAPE,
        .x_gap   = BOARD_LCD_GAP_X,
        .y_gap   = BOARD_LCD_GAP_Y,
        .use_psram = true,
    };

    /* 입력(엔코더/버튼)은 스플래시 복구 메뉴를 위해 디스플레이보다 먼저 초기화 */
    if (encoder_init(BOARD_ENC_A_GPIO, BOARD_ENC_B_GPIO) != ESP_OK) {
        ESP_LOGW(TAG, "encoder init failed");
    }
    gpio_config_t btn_cfg = {
        .pin_bit_mask = 1ULL << BOARD_ENC_PUSH_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn_cfg));

    if (display_init(&lcd_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "display init failed");
    } else {
        display_set_owner_task(NULL);   /* 메인 태스크가 화면을 소유한다 */
        ui_req_init();
        hold_ring_init();
        ui_init();
        if (s_theme == UI_THEME_CUSTOM) {
            ui_runtime_apply_theme();
        }
        brightness_apply();
        splash_show();
        splash_service_input();
        {
            /* recovery 부트로더를 거치면 reset reason 이 PANIC(4) 대신
               SOFTWARE(3) 로 보인다. 그래서 coredump 존재로도 판단한다. */
            size_t ca = 0, cs = 0;
            bool core = (esp_core_dump_image_get(&ca, &cs) == ESP_OK && cs > 0);
            if (s_reset_bad || core) {
                crash_report_screen();
            }
        }
#if EXLU_ENABLE
        /* littlefs 의 EXLU 선택 (없으면 즉시 통과) */
        exlu_boot_select();
#endif
    }

    splash_progress("STORAGE", 15);

    if (!s_setup_done) {
        setup_mode();
    }

    /* 엔코더 + 버튼 */


    /* 배터리 */
    battery_init(BOARD_VBAT_ADC_GPIO);
    splash_progress("BATTERY", 30);

    /* SI4732 */
    gpio_set_level((gpio_num_t)BOARD_RADIO_EN_GPIO, 1);
    vTaskDelay(TICK_MS(50));

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &s_i2c_bus));

    si4732_config_t radio_cfg = SI4732_CONFIG_DEFAULT();
    radio_cfg.i2c_hz = BOARD_I2C_FREQ_HZ;
    radio_cfg.reset_gpio = BOARD_SI4732_RESET_GPIO;
    radio_cfg.timeout_ms = 60;   /* CTS 대기: 60 ms x 2 재시도 */
    if (si4732_init(&s_radio, s_i2c_bus, &radio_cfg) == ESP_OK) {
        audio_init(&s_radio);
        audio_set_volume(settings.volume);
        s_radio_ok = true;
    } else {
        ESP_LOGE(TAG, "SI4732 init failed (check board.h)");
        s_radio_ok = false;
    }

    /* 밴드/모드 복원 */
    int band_idx = (settings.band_index < band_count) ? (int)settings.band_index : 0;
    radio_mode_t mode = (radio_mode_t)settings.mode;
    if (mode > RADIO_MODE_USB) {
        mode = band_table[band_idx].default_mode;
    }
    uint32_t freq = band_clamp_freq(band_idx, settings.freq_hz);
    int freq_band = band_index_for_freq(freq);
    if (freq_band >= 0) {
        band_idx = freq_band;
    }
    if (band_table[band_idx].default_mode == RADIO_MODE_FM) {
        mode = RADIO_MODE_FM;
    } else if (mode == RADIO_MODE_FM) {
        mode = band_table[band_idx].default_mode;
    }

    s_ui.band_idx  = band_idx;
    s_ui.mode      = mode;
    s_ui.freq_hz   = freq;
    s_ui.radio_ok  = s_radio_ok;
    s_ui.rds_on    = s_rds_on;
    s_ui.rds       = &s_rds;
    s_ui.preset_slot = preset_index_for_freq(freq, band_idx);
    sync_step();
    apply_step_snap();

    if (s_radio_ok) {
        esp_err_t err = radio_apply();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "initial tune failed (%s), retry", esp_err_to_name(err));
            vTaskDelay(TICK_MS(100));
            err = radio_apply();
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "initial tune failed (%s)", esp_err_to_name(err));
            s_radio_ok = false;
            s_ui.radio_ok = false;
        } else {
            si4732_rev_t rev;
            if (si4732_get_rev(&s_radio, &rev) == ESP_OK) {
                ESP_LOGI(TAG, "SI4732 PN=0x%02X FW=%u.%u CHIPREV=0x%02X",
                         rev.pn, rev.fw_major, rev.fw_minor, rev.chip_rev);
            }
            board_amp(true);
            splash_progress("RADIO", 60);
            ESP_LOGI(TAG, "start band=%s mode=%s freq=%lu Hz vol=%u patch=%u",
                     band_table[s_ui.band_idx].name, mode_str(s_ui.mode),
                     (unsigned long)s_ui.freq_hz, audio_get_volume(),
                     (unsigned)si4732_ssb_patch_size);
        }
    }

    battery_poll(now_ms());

    if (s_reset_bad && s_wifi_mode == 2) {
        /* A STA connect that keeps resetting the radio must not be retried on
           every boot: start with Wi-Fi off and let the operator connect again
           from the Wi-Fi screen. */
        ESP_LOGW(TAG, "safe boot: Wi-Fi STA skipped after %s reset",
                 s_reset_reason);
        s_wifi_mode = 0;
        snprintf(s_toast, sizeof(s_toast), "RESET: %s - WI-FI OFF",
                 s_reset_reason);
    } else if (s_wifi_mode == 1) {
        if (wifi_start_ap() != ESP_OK) { s_wifi_mode = 0; }
    } else if (s_wifi_mode == 2 && s_wifi_ssid[0]) {
        if (wifi_sta_connect() != ESP_OK) { s_wifi_mode = 0; }
    }

    s_ui.wifi_state = s_wifi_mode;
    splash_progress("NETWORK", 78);
    clock_update();
    splash_progress("UI", 90);
    ui_boot_reveal();
    mod_runtime_init();

    if (s_ble_on) {
        ble_init();
    }
    mr_console_start();

#ifdef CONFIG_ESP_TASK_WDT_EN
    /* 태스크 워치독: 메인 루프가 돌지 않으면 리셋된다 */
    esp_err_t wdt_err = esp_task_wdt_add(NULL);
    if (wdt_err != ESP_OK) {
        ESP_LOGW(TAG, "task wdt add: %s", esp_err_to_name(wdt_err));
    }
#endif

    s_last_tune_ms = now_ms();

    while (1) {
        /* 메뉴 우선 렌더: 라디오 UI가 다시 그려지면 오버레이를 위에 재draw */
        uint32_t now = now_ms();
#ifdef CONFIG_ESP_TASK_WDT_EN
        esp_task_wdt_reset();
#endif
        /* 다른 태스크가 남긴 그리기/화면 요청을 여기서 처리한다 */
        display_drain_deferred();
        ui_req_drain();
        health_log(now);
        on_encoder(encoder_get_delta());
        button_poll(now);
        anim_tick(now);
        ble_poll();
        {
            /* BLE 연결 순간 자동 시간 동기화 */
            static int s_prev_ble_state;
            int bs = ble_get_state();
            if (bs == 2 && s_prev_ble_state != 2) {
                s_ble_time_ok_ms = 0;
                s_ble_time_try_ms = 0;
            }
            s_prev_ble_state = bs;
        }
        ble_time_poll(now);
        {
            int c, arg;
            while ((c = ble_take_cmd(&arg)) >= 0) {
                ble_apply_cmd(c, arg);
            }
            if (ble_get_state() == 2 && !net_bridge_busy()) {
                static char last[96];
                static char last_stn[72];
                static uint32_t s_ble_status_ms;
                char cur[96];
                ble_build_status(cur, sizeof(cur));
                bool changed = strcmp(cur, last) != 0;
                if ((changed && (now - s_ble_status_ms) >= 250) ||
                    (now - s_ble_status_ms) >= 1000) {
                    s_ble_status_ms = now;
                    strcpy(last, cur);
                    ble_notify(cur, strlen(cur));

                    char stn[72];
                    ble_station_text(stn, sizeof(stn));
                    if (strcmp(stn, last_stn) != 0) {
                        strcpy(last_stn, stn);
                        char msg[80];
                        snprintf(msg, sizeof(msg), "SI,%s", stn);
                        ble_notify(msg, strlen(msg));
                    }
                }
            }
        }
        tune_commit(now);
        if (s_tune_save_pending &&
            (now - s_tune_save_ms) >= 5000u) {
            s_tune_save_pending = false;
            mark_change();
            s_change_ms = now - SAVE_DELAY;
        }
        web_poll();
        if (s_main_redraw) {
            s_main_redraw = false;
            if ((s_hmi == HMI_TUNE || s_hmi == HMI_SEEK) && !anim_busy()) {
                ui_draw_all(&s_ui);
            }
        }
        if (s_freq_dirty && s_pending_steps == 0 && !anim_busy()) {
            s_freq_dirty = false;
            if (s_hmi == HMI_MENU) {
                shell_draw();
            } else if (s_hmi == HMI_FAV) {
                ui_draw_radio_panel(&s_ui);
                fav_side_draw();
            } else if (s_hmi == HMI_ATS_LIST) {
                ui_draw_radio_panel(&s_ui);
                ats_side_draw();
            } else if (s_hmi == HMI_CLOCK) {
                ui_draw_clock(&s_ui);
            } else if (s_hmi == HMI_WEATHER) {
                weather_redraw();
            } else if (s_hmi == HMI_SCAN) {
                ui_draw_spectrum(&s_ui, band_table[s_spec_band].name,
                                 s_spec_min, s_spec_max, s_spec_rssi,
                                 s_spec_snr, s_spec_count, s_spec_idx,
                                  s_spec_cursor, s_spec_done);
            } else if (s_hmi == HMI_TUNE || s_hmi == HMI_SEEK) {
                ui_draw_radio_freq(&s_ui);
            } else if (s_hmi == HMI_DECODE) {
                ui_decode_refresh();
            }
        }
        if ((s_hmi == HMI_TUNE || s_hmi == HMI_SEEK) &&
            s_sleep_min > 0 && s_sleep_armed) {
            static uint32_t sleep_badge_ms;
            if ((now - sleep_badge_ms) >= 1000u) {
                sleep_badge_ms = now;
                ui_draw_sleep_badge();
            }
        }
        seek_poll(now);
        ats_poll(now);
        if (s_hmi == HMI_DECODE && decode_poll(now)) {
            /* 화면은 12 fps 로만 갱신한다: ADC 블록(22 ms)과 전송이
               겹쳐 지직거리지 않도록 */
            static uint32_t s_dx_draw_ms;
            if ((now - s_dx_draw_ms) >= 80u) {
                s_dx_draw_ms = now;
                ui_decode_refresh();
            }
        }
        {
            static ats_state_t s_prev_ats = ATS_IDLE;
            bool just_done = (s_prev_ats == ATS_SEEK && s_ats == ATS_DONE);
            s_prev_ats = s_ats;
            if ((just_done || s_ats_autolist) && s_hmi != HMI_ATS_LIST) {
                s_ats_autolist = false;
                s_toast[0] = '\0';
                open_ats_list();
            } else if (s_ats_autolist) {
                s_ats_autolist = false;
            }
            if (s_ats_show_until) {
                s_ats_show_until = 0;
                if (s_hmi != HMI_ATS_LIST) {
                    open_ats_list();
                }
            }
        }
        spectrum_scan_poll(now);
        if (s_powered) {
            rsq_poll(now);
            rds_poll(now);
        }
        mod_runtime_tick(now);
        if (addons_take_done()) {
            addons_loading_screen("LOADING...");
            addons_restore_bg();
            s_hmi = HMI_MENU;
            shell_return();
            display_flush();
        }
        if (s_hmi != HMI_LUA) {
            addons_bg_tick(now);
        }
        battery_poll(now);
        weather_poll();
        about_tick(now);
        if (s_vol_osd &&
            (s_quick_cursor != 5 || (now - s_vol_ms) > 1800u ||
             (s_hmi != HMI_TUNE && s_hmi != HMI_VOL))) {
            s_vol_osd = false;
            if (s_hmi == HMI_TUNE) {
                ui_draw_all(&s_ui);
            }
        }

        if (s_scan_running && s_scan_done) {
            s_scan_running = false;
            if (s_hmi == HMI_SCANNING) {
                open_scan_list();
            } else {
                wifi_scan_settled();
            }
        }
        if (!s_reset_written && s_reset_bad && flashfs_ready()) {
            s_reset_written = true;
            char line[64];
            int n = snprintf(line, sizeof(line), "%s uptime %lu s\n",
                             s_reset_reason,
                             (unsigned long)(now_ms() / 1000));
            flashfs_write_file("last_reset.txt", line, (size_t)n, false);
        }
        wifi_pending_work();
        wifi_app_tick(now);
        if (s_wifi_got_ip) {
            s_wifi_got_ip = false;
            if (s_hmi == HMI_WIFIAPP || s_hmi == HMI_SCANNING ||
                s_hmi == HMI_WIFISCAN) {
                page_radio();
                toast("WI-FI CONNECTED");
            }
        }
        if (s_eibi_state == 2) {
            s_eibi_state = 0;
            s_eibi_force = true;
            ESP_LOGI(TAG, "EIBI stored %d entries", eibi_record_count());
            if (s_hmi == HMI_EIBI_DL) {
                open_eibi_app();
            }
            toast("EIBI OK");
            eibi_refresh();
        } else if (s_eibi_state == 3) {
            s_eibi_state = 0;
            if (s_hmi == HMI_EIBI_DL) {
                open_eibi_app();
            }
            toast("EIBI FAIL");
        }
        if (s_hmi == HMI_EIBI_DL && s_eibi_state == 1 &&
            (now - s_eibi_dl_ms) > 250) {
            s_eibi_dl_ms = now;
            ui_draw_eibi_dl(s_eibi_entries, s_eibi_bytes, (int)(now / 250));
        }
        if ((now - s_eibi_ms) > 1000) {
            s_eibi_ms = now;
            eibi_refresh();
            if (s_hmi == HMI_EIBI_VIEW) {
                ui_draw_eibi_clock();
            }
        }
        {
            static uint32_t st_ms;
            if (s_ui.mode != RADIO_MODE_FM &&
                s_ui.station && (now - st_ms) > 300) {
                st_ms = now;
                if (s_hmi == HMI_TUNE) {
                    ui_draw_all(&s_ui);
                } else if (s_hmi == HMI_MENU ||
                           s_hmi == HMI_FAV || s_hmi == HMI_ATS_LIST) {
                    /* 커스텀 UI 는 패널 재그림 시 화면 전체를 다시 그리므로
                       EIBI 갱신마다 깜빡임 -> 커스텀 모드에서는 redraw 하지 않고
                       값만 저장(메뉴 종료 후 라디오로 돌아올 때 반영) */
                    if (!ui_custom_active()) {
                        ui_draw_radio_panel(&s_ui);
                    }
                }
            }
        }
        if (s_hmi == HMI_SCANNING && (now - s_scan_anim_ms) > 250) {
            s_scan_anim_ms = now;
            ui_draw_wifi_scanning((int)(now / 250));
        }

        if (s_sntp_started && esp_netif_sntp_sync_wait(0) == ESP_OK) {
            time_t t = time(NULL);
            if (t > 1700000000) {
                int64_t cur = s_clock_set ? clock_utc_now() : 0;
                if (!s_clock_set || t < cur - 5 || t > cur + 5) {
                    s_clock_base = (int64_t)t;
                    s_clock_ms0 = now;
                    s_clock_set = true;
                    clock_save_now();
                }
            }
        }
        clock_update();
        if (s_clock_set) {
            int64_t utc = clock_utc_now();
            /* 시계는 10분에 한 번만 저장한다 (매분 NVS 쓰기 방지).
               시간이 뒤로 돌았거나 처음 설정된 경우엔 바로 저장. */
            if (utc < s_clock_saved_utc ||
                utc - s_clock_saved_utc >= 600) {
                storage_save_clock(utc);
                s_clock_saved_utc = utc;
            }
        }
        if (s_digit_mode && s_hmi != HMI_TUNE) {
            s_digit_mode = false;
            s_digit_swallow = false;
        }
        if (s_auto_bright) {
            static int last_auto_min = -1;
            int yy, mo, dd, hh, mm;
            local_datetime(&yy, &mo, &dd, &hh, &mm);
            int cur = hh * 60 + mm;
            if (s_clock_set && cur != last_auto_min) {
                last_auto_min = cur;
                brightness_apply();
            }
        }
        if ((s_hmi == HMI_ATS_LIST || s_hmi == HMI_FAV) &&
            (now - s_list_redraw_ms) > 200) {
            s_list_redraw_ms = now;
            if (s_hmi == HMI_ATS_LIST) {
                ats_side_draw();
            } else {
                fav_side_draw();
            }
        }

        if (s_hmi == HMI_VOL && (now - s_vol_ms) > VOL_TIMEOUT) {
            close_volume();
        }
        if (s_hmi == HMI_BRT && (now - s_vol_ms) > VOL_TIMEOUT) {
            s_nav_ms = now;
            shell_return();
        }
        if (s_hmi == HMI_OPT) {
            if ((int32_t)(now - s_nav_ms) > OPT_TIMEOUT) {
                options_close(true);
            }
        } else if (s_hmi == HMI_MENU &&
                   (int32_t)(now - s_nav_ms) > MENU_IDLE_MS * 6) {
            page_radio();
        } else if ((s_hmi == HMI_FAV || s_hmi == HMI_ATS_LIST) &&
                   (int32_t)(now - s_nav_ms) > LIST_IDLE_MS) {
            list_cancel();
            page_radio();
        }
        if (s_screen_sec > 0 && !s_screen_off &&
            (now - s_last_input_ms) >= (uint32_t)s_screen_sec * 1000u) {
            display_set_backlight(false);
            s_screen_off = true;
        }
        if (s_toast[0] && (int32_t)(now - s_toast_ms) > TOAST_TIME) {
            s_toast[0] = '\0';
            if (s_toast_saved) {
                /* 백업해 둔 픽셀만 되돌린다 (전체 재드로우 없음) */
                toast_restore_bg();
                display_flush();
                goto toast_done;
            }
            if (s_hmi == HMI_TUNE || s_hmi == HMI_SEEK) {
                ui_draw_hint(&s_ui, NULL);
            } else if (s_hmi == HMI_MENU) {
                page_redraw();
            } else if (s_hmi == HMI_OPT) {
                ui_draw_options(&s_opt);
            } else if (s_hmi == HMI_WIFIAPP) {
                wifi_app_draw();
            } else if (s_hmi == HMI_SCANNING) {
                ui_draw_wifi_scanning(0);
            } else if (s_hmi == HMI_WIFISCAN) {
                scan_list_draw();
            } else if (s_hmi == HMI_KEYPAD) {
                ui_draw_keypad(&s_kp);
            } else if (s_hmi == HMI_FAV) {
                fav_side_draw();
            } else if (s_hmi == HMI_ATS_LIST) {
                ats_side_draw();
            } else if (s_hmi == HMI_CLOCK) {
                ui_draw_clock(&s_ui);
            } else if (s_hmi == HMI_VOL) {
                slider_volume_draw(&s_ui);
            } else if (s_hmi == HMI_BRT) {
                slider_bright_draw();
            } else if (s_hmi == HMI_EIBI) {
                ui_draw_eibi_app(s_eibi_cursor, eibi_available(),
                                 eibi_record_count());
            } else if (s_hmi == HMI_EIBI_VIEW) {
                ui_draw_eibi_view(s_eibi_view_cur, s_eibi_view_top,
                                  eibi_record_count());
            } else if (s_hmi == HMI_EIBI_DL) {
                ui_draw_eibi_dl(s_eibi_entries, s_eibi_bytes, (int)(now / 250));
            }
toast_done:;
        }
        if (s_ui.save_active && (now - s_save_ms) > 1200) {
            s_ui.save_active = false;
            ui_refresh_top();
        }
        save_flush(now);
        sleep_check(now);
        if (s_radio_draw_seq != s_overlay_seq && redraw_overlay_page()) {
            s_overlay_seq = s_radio_draw_seq;
        }
        /* 애니메이션은 자기 프레임을 직접 flush 한다: 겹쳐 그리지 않는다 */
        if (!anim_busy()) {
            toast_redraw();
            display_flush();
        }

        if (s_hmi == HMI_TUNE || s_hmi == HMI_SEEK ||
            s_hmi == HMI_DECODE) {
            vTaskDelay(TICK_MS(10));
        } else {
            vTaskDelay(TICK_MS(20));
        }
    }
}
