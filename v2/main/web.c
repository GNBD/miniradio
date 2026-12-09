/*
 * SPDX-License-Identifier: MIT
 * Copyright (c) miniradio Contributors
 * Copyright (c) 2026 GNBD
 *
 * Embedded web UI and HTTP API.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <sys/stat.h>
#include <dirent.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include "esp_littlefs.h"
#include "audio.h"
#include "app.h"
#include "ui_web.h"
#include "display.h"
#include "flashfs.h"
#include "addons.h"
#include "web_ui.h"
#include "ui_queue.h"

/* HTTP handlers run sequentially in one task, so share a single page buffer.
   40 KB 를 내부 DRAM 에 두면 Wi-Fi/BLE 까지 켰을 때 애드온 태스크 스택이
   들어갈 자리가 모자라므로 PSRAM 에서 한 번만 잡는다. */
#define WEB_PAGE_MAX 40960
static char *s_page;

static char *web_page(void)
{
    if (!s_page) {
        s_page = (char *)heap_caps_malloc(WEB_PAGE_MAX,
                                          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_page) {
            s_page = (char *)heap_caps_malloc(WEB_PAGE_MAX, MALLOC_CAP_8BIT);
        }
        if (s_page) {
            s_page[0] = '\0';
        }
    }
    return s_page;
}
#define page (web_page())
static const char *TAG = "web";

void json_escape(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    if (n == 0) {
        return;
    }
    for (; src && *src && o + 2 < n; ++src) {
        unsigned char c = (unsigned char)*src;
        if (c == '"' || c == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c < 0x20) {
            dst[o++] = ' ';
        } else {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
}

void html_escape(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    if (n == 0) {
        return;
    }
    for (; src && *src && o + 6 < n; ++src) {
        switch (*src) {
        case '&':  memcpy(dst + o, "&amp;", 5);  o += 5; break;
        case '<':  memcpy(dst + o, "&lt;", 4);   o += 4; break;
        case '>':  memcpy(dst + o, "&gt;", 4);   o += 4; break;
        case '"':  memcpy(dst + o, "&quot;", 6); o += 6; break;
        case '\'': memcpy(dst + o, "&#39;", 5);  o += 5; break;
        default:   dst[o++] = *src; break;
        }
    }
    dst[o] = '\0';
}

#define WEB_THEME_HEAD \
    "<meta name='color-scheme' content='light dark'>" \
    "<script>try{var t=localStorage.getItem('mrTheme');" \
    "if(t==='dark'||t==='light')document.documentElement.dataset.theme=t;}" \
    "catch(e){}</script>"

static const char WEB_STYLE[] =
    ":root{--bg:#eef1f7;--glow:#fff;--card:#fff;--text:#111827;--muted:#667085;"
    "--line:#e4e7ec;--accent:#0072de;--accent-soft:#e8f1fd;--danger:#d92d20;"
    "--danger-soft:#fee4e2;--chip:#f2f4f7;--round-text:#344054;"
    "--navbg:rgba(255,255,255,.92);--nav-muted:#98a2b3;"
    "--topbg:linear-gradient(180deg,rgba(238,241,247,.96),rgba(238,241,247,.72));"
    "--backdrop:rgba(16,24,40,.42);--handle:#d0d5dd;"
    "--iconbg:#f2f4f7;--icontext:#475467;"
    "--shadow:0 4px 20px rgba(16,24,40,.06);color-scheme:light}"
    "@media(prefers-color-scheme:dark){:root{--bg:#0b0f16;--glow:#151b26;"
    "--card:#161c26;--text:#e8edf5;--muted:#97a3b6;--line:#26303e;"
    "--accent:#4da3ff;--accent-soft:#12253d;--danger:#ff8a80;"
    "--danger-soft:#3a1d1d;--chip:#222b38;--round-text:#d5deea;"
    "--navbg:rgba(17,23,32,.94);--nav-muted:#7d8a9c;"
    "--topbg:linear-gradient(180deg,rgba(11,15,22,.96),rgba(11,15,22,.72));"
    "--backdrop:rgba(0,0,0,.58);--handle:#3a4553;--iconbg:#222b38;"
    "--icontext:#c7d2e0;--shadow:0 4px 20px rgba(0,0,0,.38);color-scheme:dark}}"
    ":root[data-theme=light]{--bg:#eef1f7;--glow:#fff;--card:#fff;"
    "--text:#111827;--muted:#667085;--line:#e4e7ec;--accent:#0072de;"
    "--accent-soft:#e8f1fd;--danger:#d92d20;--danger-soft:#fee4e2;"
    "--chip:#f2f4f7;--round-text:#344054;--navbg:rgba(255,255,255,.92);"
    "--nav-muted:#98a2b3;--topbg:linear-gradient(180deg,rgba(238,241,247,.96),"
    "rgba(238,241,247,.72));--backdrop:rgba(16,24,40,.42);--handle:#d0d5dd;"
    "--iconbg:#f2f4f7;--icontext:#475467;"
    "--shadow:0 4px 20px rgba(16,24,40,.06);color-scheme:light}"
    ":root[data-theme=dark]{--bg:#0b0f16;--glow:#151b26;--card:#161c26;"
    "--text:#e8edf5;--muted:#97a3b6;--line:#26303e;--accent:#4da3ff;"
    "--accent-soft:#12253d;--danger:#ff8a80;--danger-soft:#3a1d1d;"
    "--chip:#222b38;--round-text:#d5deea;--navbg:rgba(17,23,32,.94);"
    "--nav-muted:#7d8a9c;--topbg:linear-gradient(180deg,rgba(11,15,22,.96),"
    "rgba(11,15,22,.72));--backdrop:rgba(0,0,0,.58);--handle:#3a4553;"
    "--iconbg:#222b38;--icontext:#c7d2e0;--shadow:0 4px 20px rgba(0,0,0,.38);"
    "color-scheme:dark}"
    "*{box-sizing:border-box}html{-webkit-text-size-adjust:100%}"
    "body{margin:0;padding:0 0 104px;color:var(--text);line-height:1.45;"
    "font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,"
    "'Noto Sans KR','Malgun Gothic',sans-serif;"
    "background:radial-gradient(120% 80% at 50% -10%,var(--glow) 0%,var(--bg) 62%) fixed}"
    "a{color:var(--accent);text-decoration:none}"
    ".top{position:sticky;top:0;z-index:9;display:flex;align-items:center;"
    "justify-content:space-between;padding:18px 20px 12px;"
    "background:var(--topbg);"
    "backdrop-filter:blur(18px);-webkit-backdrop-filter:blur(18px)}"
    ".brand{font-size:26px;font-weight:800;letter-spacing:-.7px}"
    ".pill{display:inline-flex;align-items:center;gap:6px;font-size:11px;"
    "font-weight:700;background:var(--accent-soft);color:var(--accent);"
    "border-radius:99px;padding:7px 12px;white-space:nowrap}"
    ".pill.gray{background:var(--chip);color:var(--muted)}"
    ".wrap{max-width:560px;margin:0 auto;padding:4px 16px 0}"
    ".card{background:var(--card);border-radius:28px;padding:22px;"
    "margin-bottom:14px;box-shadow:var(--shadow)}"
    ".hero{text-align:center;padding:28px 20px 24px}"
    ".freq{font-size:48px;font-weight:800;letter-spacing:-2px;line-height:1.1}"
    ".chips{display:flex;justify-content:center;gap:8px;flex-wrap:wrap;margin-top:12px}"
    ".chip{background:var(--accent-soft);color:var(--accent);font-size:12px;"
    "font-weight:700;padding:6px 12px;border-radius:99px}"
    ".chip.gray{background:var(--chip);color:var(--muted)}"
    ".station{min-height:18px;margin-top:12px;font-size:13px;font-weight:600;"
    "color:var(--muted)}"
    ".grid3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;text-align:center}"
    ".metric{padding:6px 2px}.metric .v{font-size:19px;font-weight:800;"
    "letter-spacing:-.3px}.metric .k{font-size:10px;font-weight:700;"
    "color:var(--muted);letter-spacing:.6px;margin-top:4px}"
    ".sec{font-size:12px;font-weight:800;color:var(--muted);"
    "letter-spacing:.4px;margin:0 0 12px}"
    ".tuner{display:flex;justify-content:center;gap:18px;margin:6px 0 16px}"
    ".round{width:78px;height:78px;border:0;border-radius:50%;background:var(--chip);"
    "color:var(--round-text);font-size:32px;font-weight:600;cursor:pointer;display:flex;"
    "align-items:center;justify-content:center;touch-action:manipulation;"
    "transition:transform .12s ease,background .12s ease}"
    ".round:active{transform:scale(.95);background:var(--accent-soft);color:var(--accent)}"
    ".btns{display:flex;flex-wrap:wrap;gap:8px}"
    ".btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;"
    "padding:12px 16px;border:0;border-radius:16px;background:var(--chip);"
    "color:var(--text);font-size:14px;font-weight:700;cursor:pointer;"
    "text-decoration:none;touch-action:manipulation}"
    ".btn.primary{background:var(--accent);color:#fff;"
    "box-shadow:0 6px 16px rgba(0,114,222,.22)}"
    ".btn.soft{background:var(--accent-soft);color:var(--accent)}"
    ".btn.danger{background:var(--danger-soft);color:var(--danger)}"
    ".btn:active,.chipbtn:active{transform:scale(.98)}"
    ".field{display:flex;gap:8px}"
    "input,select{width:100%;padding:13px 14px;border:0;border-radius:16px;"
    "background:var(--chip);color:var(--text);font-size:15px;outline:none;"
    "font-family:inherit}"
    "input:focus{box-shadow:0 0 0 3px rgba(0,114,222,.18)}"
    "input[type=range]{padding:0;background:transparent;accent-color:var(--accent);"
    "height:28px}input[type=radio]{width:20px;height:20px;flex:0 0 auto;"
    "padding:0;margin:0;accent-color:var(--accent)}"
    ".chipbtn{border:0;border-radius:14px;padding:10px 14px;background:var(--chip);"
    "color:var(--muted);font-size:13px;font-weight:700;cursor:pointer;"
    "font-family:inherit;touch-action:manipulation}"
    ".chipbtn.on{background:var(--accent);color:#fff;"
    "box-shadow:0 4px 12px rgba(0,114,222,.2)}"
    ".rowline{display:flex;align-items:center;justify-content:space-between;"
    "padding:13px 0;border-bottom:1px solid var(--line);font-size:14px}"
    ".rowline:last-child{border-bottom:0}.rowline .k{color:var(--muted);"
    "font-weight:600}.rowline .v{font-weight:700;text-align:right}"
    ".setrow{display:flex;align-items:center;justify-content:space-between;"
    "gap:12px;padding:9px 0}.setrow .k{color:var(--muted);font-weight:600;"
    "font-size:14px}.setrow .v{font-weight:700;font-size:14px}"
    ".setrow select{width:auto;min-width:112px;padding:9px 12px;"
    "border-radius:12px;font-size:14px;font-weight:700;text-align:right}"
    ".hint{color:var(--muted);font-size:12px;margin-top:8px}"
    ".switch{position:relative;display:inline-block;width:46px;height:26px;"
    "flex:0 0 auto}.switch input{opacity:0;width:0;height:0}"
    ".slider{position:absolute;cursor:pointer;top:0;left:0;right:0;bottom:0;"
    "background:#cbd5e1;border-radius:999px;transition:.2s}"
    ".slider:before{content:'';position:absolute;height:20px;width:20px;"
    "left:3px;top:3px;background:#fff;border-radius:50%;transition:.2s;"
    "box-shadow:0 1px 3px rgba(0,0,0,.25)}"
    ".switch input:checked+.slider{background:#2563eb}"
    ".switch input:checked+.slider:before{transform:translateX(20px)}"
    ".fold{padding:0;overflow:hidden}"
    ".fold>summary{list-style:none;display:flex;align-items:center;"
    "justify-content:space-between;padding:20px 22px;cursor:pointer;"
    "-webkit-tap-highlight-color:transparent}"
    ".fold>summary::-webkit-details-marker{display:none}"
    ".fold>summary .sec{margin:0}.foldbody{padding:0 22px 22px}"
    ".chev{width:9px;height:9px;border-right:2px solid var(--nav-muted);"
    "border-bottom:2px solid var(--nav-muted);transform:rotate(45deg);"
    "margin:-4px 4px 0 0;transition:transform .2s ease}"
    ".fold[open] .chev{transform:rotate(-135deg);margin-top:4px}"
    ".item{display:flex;align-items:center;gap:12px;padding:14px 0;"
    "border-bottom:1px solid var(--line)}.item:last-child{border-bottom:0}"
    ".item .pick{display:flex;align-items:center;gap:12px;flex:1;"
    "min-width:0;color:inherit}"
    ".item .num{flex:0 0 44px;height:44px;border-radius:14px;"
    "background:var(--accent-soft);color:var(--accent);font-size:12px;"
    "font-weight:800;display:flex;align-items:center;justify-content:center}"
    ".item .txt{display:flex;flex-direction:column;min-width:0}"
    ".item .txt b{font-size:16px;letter-spacing:-.2px;white-space:nowrap;"
    "overflow:hidden;text-overflow:ellipsis}"
    ".item .txt small{color:var(--muted);font-size:12px;font-weight:600}"
    ".item .del{font-size:12px;font-weight:700;color:var(--danger);"
    "background:var(--danger-soft);border-radius:10px;padding:7px 10px}"
    ".nmf{display:flex;align-items:center;gap:6px;margin:-8px 0 12px}"
    ".nmf input{flex:1;min-width:0;border:1px solid var(--line);"
    "border-radius:10px;padding:8px 10px;font-size:13px;background:var(--card);"
    "color:inherit}"
    ".addp{display:flex;gap:8px;flex-wrap:wrap;margin-top:6px}"
    ".addp select,.addp input{flex:1 1 84px;min-width:0;border:1px solid "
    "var(--line);border-radius:10px;padding:9px 10px;font-size:13px;"
    "background:var(--card);color:inherit}"
    ".addp .btn{flex:0 0 auto}"
    ".err{padding:10px 12px;border-radius:10px;background:var(--danger-soft);"
    "color:var(--danger);font-size:13px;font-weight:600;margin-bottom:10px}"
    ".ap{display:flex;align-items:center;gap:10px;padding:13px 0;"
    "border-bottom:1px solid var(--line);font-size:14px;font-weight:600}"
    ".ap:last-child{border-bottom:0}.ap .rssi{margin-left:auto;"
    "color:var(--muted);font-size:12px;font-weight:600}"
    ".sub{color:var(--muted);font-size:13px;margin-top:6px}"
    ".empty{padding:26px 0;text-align:center;color:var(--muted);font-size:14px}"
    ".bottom{position:fixed;left:0;right:0;bottom:0;z-index:20;display:flex;"
    "justify-content:space-around;background:var(--navbg);"
    "backdrop-filter:blur(18px);-webkit-backdrop-filter:blur(18px);"
    "border-top:1px solid var(--line);"
    "padding:8px 8px calc(8px + env(safe-area-inset-bottom))}"
    ".nav{display:flex;flex-direction:column;align-items:center;gap:3px;"
    "min-width:56px;padding:6px 8px;border-radius:16px;color:var(--nav-muted);"
    "font-size:10px;font-weight:700;text-decoration:none}"
    ".nav svg{width:24px;height:24px;fill:none;stroke:currentColor;"
    "stroke-width:1.9;stroke-linecap:round;stroke-linejoin:round}"
    ".nav.on{background:var(--accent-soft);color:var(--accent)}"
    ".modal{position:fixed;inset:0;z-index:40;display:none}"
    ".modal.open{display:block}"
    ".modal .backdrop{position:absolute;inset:0;background:var(--backdrop);"
    "opacity:0;transition:opacity .22s ease}"
    ".modal.open .backdrop{opacity:1}"
    ".sheet{position:absolute;left:0;right:0;bottom:0;max-height:88vh;"
    "overflow:auto;background:var(--card);border-radius:28px 28px 0 0;"
    "padding:10px 20px calc(26px + env(safe-area-inset-bottom));"
    "transform:translateY(100%);transition:transform .26s ease;"
    "-webkit-overflow-scrolling:touch}"
    ".modal.open .sheet{transform:translateY(0)}"
    ".handle{width:36px;height:4px;border-radius:99px;background:var(--handle);"
    "margin:6px auto 14px}.sheet-head{display:flex;align-items:center;"
    "justify-content:space-between;margin-bottom:8px}"
    ".sheet-head h2{font-size:21px;margin:0;letter-spacing:-.5px}"
    ".iconbtn{width:36px;height:36px;border:0;border-radius:50%;"
    "background:var(--iconbg);color:var(--icontext);font-size:21px;line-height:1;"
    "cursor:pointer;font-family:inherit}"
    ".netlist{margin-top:2px}"
    "@media(min-width:600px){.sheet{left:50%;right:auto;width:520px;"
    "transform:translate(-50%,100%)}.modal.open .sheet{transform:translate(-50%,0)}}"
    "@media(max-width:420px){.freq{font-size:40px}.round{width:70px;height:70px}"
    ".card{padding:18px;border-radius:24px}.brand{font-size:23px}}";

static const char WEB_ROOT_MAIN[] =
    "<div class='top'><div class='brand'>Radio</div>"
    "<span class='pill' id='wifi'>Offline</span></div>"
    "<main class='wrap'>"
    "<section class='card hero'><div class='freq' id='freq'>--</div>"
    "<div class='chips'><span class='chip' id='band'>--</span>"
    "<span class='chip gray' id='mode'>--</span>"
    "<span class='chip gray' id='stereo' style='display:none'>Stereo</span></div>"
    "<div class='station' id='station'></div></section>"
    "<section class='card'><div class='grid3'>"
    "<div class='metric'><div class='v' id='sig'>--</div><div class='k'>RSSI</div></div>"
    "<div class='metric'><div class='v' id='snr'>--</div><div class='k'>SNR</div></div>"
    "<div class='metric'><div class='v' id='batt'>--</div><div class='k'>BATTERY</div></div>"
    "</div></section>"
    "<section class='card'><div class='sec'>TUNING</div>"
    "<div class='tuner'>"
    "<button class='round' onclick='cmd(\"tune=down\")' aria-label='Tune down'>&minus;</button>"
    "<button class='round' onclick='cmd(\"tune=up\")' aria-label='Tune up'>+</button>"
    "</div>"
    "<form class='field' onsubmit='return goFreq(event)'>"
    "<input id='freqin' placeholder='87.5 MHz or 1200 kHz' inputmode='decimal'>"
    "<button class='btn primary'>Go</button></form></section>"
    "<section class='card'><div class='sec'>BAND</div>"
    "<div class='btns' id='bands'></div>"
    "<div class='sec' style='margin-top:18px'>MODE</div>"
    "<div class='btns' id='modes'></div></section>"
    "<details class='card fold'><summary><span class='sec'>RADIO SETTINGS</span>"
    "<span class='chev'></span></summary><div class='foldbody'>"
    "<div class='setrow'><span class='k'>Step</span>"
    "<select id='rstep' onchange='radioSet(\"step\",this.value)'></select></div>"
    "<div class='setrow'><span class='k'>Bandwidth</span>"
    "<select id='rbw' onchange='radioSet(\"bw\",this.value)'></select></div>"
    "<div class='setrow' id='rstereoRow'><span class='k'>Stereo</span>"
    "<select id='rstereo' onchange='radioSet(\"stereo\",this.value)'>"
    "<option value='0'>AUTO</option><option value='1'>MONO</option>"
    "</select></div>"
    "<div class='setrow' id='rrdsRow'><span class='k'>RDS</span>"
    "<select id='rrds' onchange='radioSet(\"rds\",this.value)'>"
    "<option value='0'>ON</option><option value='1'>OFF</option>"
    "</select></div>"
    "<div class='setrow' id='rdeemphRow'><span class='k'>De-emphasis</span>"
    "<select id='rdeemph' onchange='radioSet(\"deemph\",this.value)'>"
    "<option value='0'>50us</option><option value='1'>75us</option>"
    "</select></div>"
    "<div class='setrow'><span class='k'>AGC</span>"
    "<select id='ragc' onchange='radioSet(\"agc\",this.value)'></select></div>"
    "<div class='setrow'><span class='k'>Squelch</span>"
    "<span class='v' id='rsqv'>OFF</span></div>"
    "<input class='rset' id='rsq' type='range' min='0' max='100' value='0'"
    " oninput='$(\"rsqv\").textContent=this.value==0?\"OFF\":this.value'"
    " onchange='radioSet(\"squelch\",this.value)'>"
    "<div id='ravcWrap'><div class='setrow'><span class='k'>AVC gain</span>"
    "<span class='v' id='ravcv'>0 dB</span></div>"
    "<input class='rset' id='ravc' type='range' min='0' max='90' value='0'"
    " oninput='$(\"ravcv\").textContent=this.value+\" dB\"'"
    " onchange='radioSet(\"avc\",this.value)'></div>"
    "<div id='rsmWrap'><div class='setrow'><span class='k'>Soft mute</span>"
    "<span class='v' id='rsmv'>0 dB</span></div>"
    "<input class='rset' id='rsm' type='range' min='0' max='63' value='0'"
    " oninput='$(\"rsmv\").textContent=this.value+\" dB\"'"
    " onchange='radioSet(\"softmute\",this.value)'></div>"
    "<div id='rbfoWrap' style='display:none'><div class='setrow'>"
    "<span class='k'>BFO</span><span class='v' id='rbfov'>0 Hz</span></div>"
    "<input class='rset' id='rbfo' type='range' min='-1000' max='1000' value='0'"
    " oninput='$(\"rbfov\").textContent=this.value+\" Hz\"'"
    " onchange='radioSet(\"bfo\",this.value)'></div>"
    "<div class='btns' style='margin-top:14px'>"
    "<button class='btn soft' onclick='radioSet(\"ats\",0)'>Run ATS</button>"
    "<a class='btn soft' href='/presets'>Favorites</a></div>"
    "<a class='btn soft' style='width:100%;margin-top:8px'"
    " href='/api/screenshot' download='miniradio.png'>Download screenshot</a>"
    "</div></details>"
    "<section class='card'><div class='rowline'><span class='k'>UI</span>"
    "<a class='btn primary' href='/ui/'>UI Editor</a></div>"
    "<div class='rowline' style='border:0;padding-top:6px'><span class='k'>Docs</span>"
    "<a class='btn soft' href='/docs'>UI Editor Docs</a></div></section>"
    "<section class='card'><div class='rowline' style='border:0;padding-top:0'>"
    "<span class='k'>Volume</span><span class='v' id='vol'>--</span></div>"
    "<input id='volrange' type='range' min='0' max='63' value='32'"
    " oninput='$(\"vol\").textContent=this.value'"
    " onchange='cmd(\"volume=\"+this.value)'></section>"
    "<section class='card'><div class='rowline'><span class='k'>Preset</span>"
    "<span class='v' id='preset'>--</span></div>"
    "<a class='btn primary' style='width:100%;margin-top:4px'"
    " href='/api/cmd?save=1&back=/'>Save current</a></section>"
    "</main>";

static const char WEB_ROOT_JS[] =
    "const $=id=>document.getElementById(id);"
    "let bandsBuilt=false,dragging=false,rdrag=false;"
    "function cmd(q){fetch('/api/cmd?'+q,{cache:'no-store'}).then(tick);}"
    "function goFreq(e){e.preventDefault();const v=$('freqin').value.trim();"
    "if(v)cmd('freq='+encodeURIComponent(v));return false;}"
    "function buildBands(s){if(bandsBuilt)return;bandsBuilt=true;"
    "const b=$('bands');s.bands.forEach((n,i)=>{const x=document.createElement('button');"
    "x.className='chipbtn';x.textContent=n;x.onclick=()=>cmd('band='+i);"
    "b.appendChild(x);});}"
    "function buildModes(s){const key=s.band+'|'+s.mode;const m=$('modes');"
    "if(m.dataset.k===key)return;m.dataset.k=key;"
    "const list=(s.band==='FM')?['FM']:['AM','LSB','USB'];m.innerHTML='';"
    "list.forEach(n=>{const x=document.createElement('button');"
    "x.className='chipbtn'+(s.mode===n?' on':'');x.textContent=n;"
    "x.onclick=()=>cmd('mode='+n);m.appendChild(x);});}"
    "function buildAgc(s){const el=$('ragc');const max=s.agc_max|0;const k=String(max);"
    "if(el.dataset.k!==k){el.innerHTML='';"
    "const a=document.createElement('option');a.value=0;a.textContent='AUTO';el.appendChild(a);"
    "const b=document.createElement('option');b.value=1;b.textContent='OFF';el.appendChild(b);"
    "for(let i=1;i<=max;i++){const o=document.createElement('option');o.value=i+1;o.textContent=i;el.appendChild(o);}"
    "el.dataset.k=k;}"
    "if(document.activeElement!==el)el.value=s.agc_sel;}"
    "function fillSel(el,arr,v){const k=arr.join('|');"
    "if(el.dataset.k!==k){el.innerHTML='';arr.forEach((n,i)=>{"
    "const o=document.createElement('option');o.value=i;o.textContent=n;"
    "el.appendChild(o);});el.dataset.k=k;}"
    "if(document.activeElement!==el)el.value=v;}"
    "function radioSet(k,v){cmd('radio='+k+'&v='+encodeURIComponent(v));}"
    "async function tick(){try{"
    "const r=await fetch('/api/status',{cache:'no-store'});"
        "const s=await r.json();"
    "$('freq').textContent=s.freq;$('band').textContent=s.band;"
    "$('mode').textContent=s.mode;$('stereo').style.display=s.stereo?'':'none';"
    "$('station').textContent=s.station||(s.preset>=0?('Preset P'+(s.preset+1)):'');"
    "$('sig').textContent=s.rssi;$('snr').textContent=s.snr;"
    "$('batt').textContent=s.battery?s.battery+'%':'--';"
    "$('batt').title=s.mv?(s.mv/1000).toFixed(2)+' V':'';"
    "$('preset').textContent=s.preset>=0?('P'+(s.preset+1)):'None';"
    "$('wifi').textContent=s.wifi;$('wifi').className='pill';"
    "$('vol').textContent=s.volume;"
    "if(!dragging)$('volrange').value=s.volume;"
    "buildBands(s);buildModes(s);buildAgc(s);"
    "if(bandsBuilt){[...$('bands').children].forEach((x,i)=>"
    "x.className='chipbtn'+(i===s.band_idx?' on':''));}"
    "const fm=s.mode==='FM';"
    "$('rstereoRow').style.display=fm?'':'none';"
    "$('rrdsRow').style.display=fm?'':'none';"
    "$('rdeemphRow').style.display=fm?'':'none';"
    "$('ravcWrap').style.display=fm?'none':'';"
    "$('rsmWrap').style.display=fm?'none':'';"
    "fillSel($('rstep'),s.steps,s.step);fillSel($('rbw'),s.bws,s.bw);"
    "$('rstereo').value=s.stereo_force?'1':'0';$('rrds').value=s.rds?'0':'1';"
    "$('rdeemph').value=s.deemph75?'1':'0';"
    "if(!rdrag){$('rsq').value=s.squelch_on?s.squelch:0;"
    "$('ravc').value=s.avc;$('rsm').value=s.softmute;"
    "$('rbfo').min=-s.bfo_max;$('rbfo').max=s.bfo_max;$('rbfo').value=s.bfo;}"
    "$('rbfoWrap').style.display=s.ssb?'':'none';"
    "$('rsqv').textContent=s.squelch_on?s.squelch:'OFF';"
    "$('ravcv').textContent=s.avc+' dB';$('rsmv').textContent=s.softmute+' dB';"
    "$('rbfov').textContent=(s.bfo>0?'+':'')+s.bfo+' Hz';"
    "}catch(e){$('wifi').textContent='Offline';$('wifi').className='pill gray';}}"
    "$('volrange').addEventListener('pointerdown',()=>dragging=true);"
    "$('volrange').addEventListener('pointerup',()=>dragging=false);"
    "$('volrange').addEventListener('touchstart',()=>dragging=true);"
    "$('volrange').addEventListener('touchend',()=>dragging=false);"
    "document.querySelectorAll('.rset').forEach(r=>{"
    "r.addEventListener('pointerdown',()=>rdrag=true);"
    "r.addEventListener('pointerup',()=>rdrag=false);"
    "r.addEventListener('touchstart',()=>rdrag=true);"
    "r.addEventListener('touchend',()=>rdrag=false);});"
    "const wifiModal=$('wifiModal');"
    "function openWifi(){wifiModal.classList.add('open');"
    "wifiModal.setAttribute('aria-hidden','false');"
    "document.body.style.overflow='hidden';"
    "const n=document.querySelector('[data-wifi]');if(n)n.classList.add('on');"
    "loadWifi();}"
    "function closeWifi(){wifiModal.classList.remove('open');"
    "wifiModal.setAttribute('aria-hidden','true');"
    "document.body.style.overflow='';"
    "const n=document.querySelector('[data-wifi]');if(n)n.classList.remove('on');}"
    "function wifiCmd(q){fetch('/api/cmd?wifi='+q,{cache:'no-store'})"
    ".then(()=>setTimeout(loadWifi,800)).catch(()=>{});}"
    "async function loadWifi(){try{"
    "const r=await fetch('/api/wifi',{cache:'no-store'});const w=await r.json();"
    "$('wState').textContent=w.state;$('wIp').textContent=w.ip||'--';"
    "$('wSsidName').textContent=w.ssid||'--';"
    "$('wRssi').textContent=w.rssi?w.rssi+' dBm':'--';"
    "const L=$('wList');L.innerHTML='';"
    "if(w.scanning){L.textContent='Scanning...';setTimeout(loadWifi,1500);}"
    "else if(!w.networks||!w.networks.length){"
    "L.textContent='No networks. Tap Scan in STA mode.';}"
    "else{w.networks.forEach(n=>{const l=document.createElement('label');"
    "l.className='ap';const i=document.createElement('input');"
    "i.type='radio';i.name='wnet';"
    "i.onchange=()=>{$('wSsid').value=n.ssid;};"
    "const s=document.createElement('span');s.textContent=n.ssid;"
    "const q=document.createElement('span');q.className='rssi';"
    "q.textContent=n.rssi+' dBm'+(n.secure?' (locked)':'');"
    "l.appendChild(i);l.appendChild(s);l.appendChild(q);L.appendChild(l);});}"
    "}catch(e){$('wState').textContent='Offline';}}"
    "function wifiConnect(e){e.preventDefault();"
    "const ssid=$('wSsid').value.trim();if(!ssid)return false;"
    "const p=$('wPass').value;"
    "fetch('/api/cmd?wifi=sta&ssid='+encodeURIComponent(ssid)+"
    "'&pass='+encodeURIComponent(p),{cache:'no-store'})"
    ".then(()=>{$('wPass').value='';setTimeout(loadWifi,1500);})"
    ".catch(()=>{});return false;}"
    "document.querySelectorAll('[data-wifi]').forEach(a=>"
    "a.addEventListener('click',e=>{e.preventDefault();openWifi();}));"
    "document.addEventListener('keydown',e=>{if(e.key==='Escape')closeWifi();});"
    "if(location.search.indexOf('wifi=1')>=0){setTimeout(openWifi,120);}"
    "tick();setInterval(tick,1000);";

static const char WEB_WIFI_MODAL[] =
    "<div id='wifiModal' class='modal' aria-hidden='true'>"
    "<div class='backdrop' onclick='closeWifi()'></div>"
    "<section class='sheet' role='dialog' aria-modal='true'"
    " aria-labelledby='wifiTitle'><div class='handle'></div>"
    "<div class='sheet-head'><h2 id='wifiTitle'>Wi-Fi</h2>"
    "<button class='iconbtn' type='button' onclick='closeWifi()'"
    " aria-label='Close'>&times;</button></div>"
    "<div class='rowline'><span class='k'>State</span>"
    "<span class='v' id='wState'>--</span></div>"
    "<div class='rowline'><span class='k'>IP address</span>"
    "<span class='v' id='wIp'>--</span></div>"
    "<div class='rowline'><span class='k'>SSID</span>"
    "<span class='v' id='wSsidName'>--</span></div>"
    "<div class='rowline'><span class='k'>Signal</span>"
    "<span class='v' id='wRssi'>--</span></div>"
    "<div class='sec' style='margin-top:18px'>NETWORKS</div>"
    "<div id='wList' class='netlist sub'>Open to load networks.</div>"
    "<div class='btns' style='margin-top:12px'>"
    "<button class='btn soft' type='button' onclick='wifiCmd(\"scan\")'>Scan</button>"
    "</div>"
    "<div class='sec' style='margin-top:20px'>CONNECT</div>"
    "<form onsubmit='return wifiConnect(event)'>"
    "<input id='wSsid' placeholder='SSID'>"
    "<input id='wPass' type='password' placeholder='Password'>"
    "<button class='btn primary' style='width:100%;margin-top:8px'>"
    "Connect</button></form></section></div>";

int web_nav(char *dst, size_t n, int active)
{
    return snprintf(dst, n,
        "<div class='bottom'>"
        "<a class='nav%s' href='/radio'><svg viewBox='0 0 24 24'>"
        "<rect x='3' y='7' width='18' height='13' rx='4'/>"
        "<path d='M7 7l10-4'/><circle cx='8' cy='13' r='2'/>"
        "<path d='M15 12h3M15 16h3'/></svg><span>Radio</span></a>"
        "<a class='nav%s' href='/presets'><svg viewBox='0 0 24 24'>"
        "<path d='M12 3l2.6 5.6 6.1.8-4.5 4.3 1.1 6-5.3-2.9-5.3 2.9"
        " 1.1-6L3.3 9.4l6.1-.8z'/></svg><span>Presets</span></a>"
        "<a class='nav%s' data-wifi href='/?wifi=1'><svg viewBox='0 0 24 24'>"
        "<path d='M3 9a15 15 0 0 1 18 0'/><path d='M6.5 12.5a10 10 0 0 1 11 0'/>"
        "<path d='M10 16a4.5 4.5 0 0 1 4 0'/><circle cx='12' cy='19' r='1'/>"
        "</svg><span>Wi-Fi</span></a>"
        "<a class='nav%s' href='/settings'><svg viewBox='0 0 24 24'>"
        "<path d='M4 7h9M17 7h3M4 17h3M11 17h9'/>"
        "<circle cx='15' cy='7' r='2'/><circle cx='9' cy='17' r='2'/>"
        "</svg><span>Settings</span></a>"
        "<a class='nav%s' href='/info'><svg viewBox='0 0 24 24'>"
        "<circle cx='12' cy='12' r='9'/><path d='M12 11v6M12 7.5v.5'/>"
        "</svg><span>Info</span></a></div>",
        active == 0 ? " on" : "", active == 1 ? " on" : "",
        active == 2 ? " on" : "", active == 3 ? " on" : "",
        active == 4 ? " on" : "");
}

bool web_authorized(httpd_req_t *req);
esp_err_t web_require_auth(httpd_req_t *req);

static esp_err_t serve_flash_file(httpd_req_t *req, const char *rel,
                                  const char *ctype)
{
    char full[176];
    if (!flashfs_path(rel, full, sizeof(full))) {
        return ESP_FAIL;
    }
    FILE *f = fopen(full, "rb");
    if (!f) {
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, ctype);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            break;
        }
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

esp_err_t http_root_handler(httpd_req_t *req)
{
    if (!s_setup_done) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/setup");
        return httpd_resp_send(req, "", 0);
    }
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    /* 업로드한 /flash/web/index.html 이 있으면 기본 페이지 대신 서빙 */
    if (flashfs_ready() && flashfs_size("web/index.html") >= 0) {
        if (serve_flash_file(req, "web/index.html",
                             "text/html; charset=utf-8") == ESP_OK) {
            return ESP_OK;
        }
    }
    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Mini Radio Hub</title><style>%s"
        ".choose{display:block;text-decoration:none;color:inherit}"
        ".choose b{display:block;font-size:18px;margin-bottom:4px}"
        ".choose span{font-size:12px;color:var(--muted)}"
        ".hubfoot{margin:18px auto 0;padding:14px 4px 26px;text-align:center;"
        "font-size:11px;line-height:1.7;color:var(--muted)}"
        ".hubfoot a{color:var(--accent);text-decoration:none}"
        ".hubtag{font-size:12px;color:var(--muted);margin-top:2px}"
        "</style></head><body>"
        "<div class='top'><div><div class='brand'>Mini Radio Hub</div>"
        "<div class='hubtag'>by gnbd</div></div>"
        "<span class='pill gray'>Hub</span></div>"
        "<main class='wrap'>"
        "<section class='card'><a class='choose' href='/radio'>"
        "<b>Web UI</b><span>Radio control, presets and settings</span></a>"
        "<a class='btn primary' style='width:100%%;margin-top:12px'"
        " href='/radio'>Open Web UI</a></section>"
        "<section class='card'><a class='choose' href='/files'>"
        "<b>Files</b><span>Upload, download and delete in /flash</span></a>"
        "<a class='btn' style='width:100%%;margin-top:12px'"
        " href='/files'>Open Files</a></section>"
        "<section class='card'><a class='choose' href='/ui/'>"
        "<b>UI Editor</b><span>Edit the 320x170 screen layout</span></a>"
        "<a class='btn' style='width:100%%;margin-top:12px'"
        " href='/ui/'>Open UI Editor</a></section>"
        "<section class='card'><a class='choose'"
        " href='https://gnbdatsmini.netlify.app/docs' target='_blank'"
        " rel='noopener noreferrer'>"
        "<b>Docs</b><span>Guides, firmware notes and downloads</span></a>"
        "<a class='btn' style='width:100%%;margin-top:12px'"
        " href='https://gnbdatsmini.netlify.app/docs' target='_blank'"
        " rel='noopener noreferrer'>Open Docs</a></section>"
        "<div class='hubfoot'>"
        "Designed &amp; developed by <b>@gnbd</b><br>"
        "<a href='https://gnbdatsmini.netlify.app/docs' target='_blank'"
        " rel='noopener noreferrer'>gnbdatsmini.netlify.app</a><br>"
        "MINI-radio firmware &middot; MIT licensed components preserved"
        "</div>"
        "</main></body></html>", WEB_STYLE);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n < 0 ? 0 : (size_t)n);
}

esp_err_t http_docs_handler(httpd_req_t *req)
{
    if (!s_setup_done) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/setup");
        return httpd_resp_send(req, "", 0);
    }
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    /* 업로드한 /flash/web/index.html 이 있으면 기본 페이지 대신 서빙 */
    if (flashfs_ready() && flashfs_size("web/index.html") >= 0) {
        if (serve_flash_file(req, "web/index.html",
                             "text/html; charset=utf-8") == ESP_OK) {
            return ESP_OK;
        }
    }
    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Docs - Mini Radio Hub</title><style>%s"
        ".doc h3{margin:14px 0 6px;font-size:14px}"
        ".doc p,.doc li{font-size:13px;line-height:1.7;color:#344054}"
        ".doc ul{margin:6px 0 0 18px;padding:0}"
        ".doc code{background:var(--chip);border-radius:5px;padding:1px 5px;"
        "font-size:12px}"
        ".doc .k{display:inline-block;min-width:74px;color:var(--muted);"
        "font-size:12px;font-weight:700}"
        ".banner{background:linear-gradient(135deg,#f79009,#ffa41b);color:#1b1205;border:0}"
        ".banner b{display:block;font-size:15px;margin-bottom:2px}"
        ".banner span{font-size:12px;opacity:.88}"
        "</style></head><body>"
        "<div class='top'><div><div class='brand'>Docs</div>"
        "<div class='hubtag'>GNBD MINI-radio UI Editor v0.1.0 beta</div></div>"
        "<a class='pill gray' href='/'>Hub</a></div>"
        "<main class='wrap doc'>"

        "<section class='card banner'><div><b>UI Editor v0.1.0 beta</b>"
        "<span>Runtime UI editor for the 320x170 screen</span></div></section>"

        "<section class='card' style='border-color:#ffd8a8;background:#fff7ec'>"
        "<div class='sec' style='color:#a15c00'>BETA NOTICE</div>"
        "<p style='font-size:13px;line-height:1.7;color:#4a3a24'>This editor is "
        "<b>beta software</b> and is not feature-complete. Features may be changed or "
        "removed without notice, and bugs or device crashes (reboots, freezes) can occur. "
        "Always keep a <b>download</b> backup of important layouts.</p></section>"

        "<section class='card'><div class='sec'>QUICK START</div>"
        "<ul><li>Hub &rarr; <b>UI Editor</b></li>"
        "<li>Choose the layout tab: <b>FM / AM / SSB</b> (each is separate)</li>"
        "<li>Drag a module from the palette onto the canvas</li>"
        "<li>Press <b>Save to radio</b> &mdash; the radio applies it instantly</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>LAYOUTS</div>"
        "<ul><li>FM / AM / SSB each keep their own widget list and palette</li>"
        "<li>A widget can be limited to specific modes in Properties</li>"
        "<li>Screen: 320 &times; 170 px, default snap 4 px</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>MODULES</div>"
        "<h3>Screen modules</h3>"
        "<ul><li><span class='k'>Header</span>clock, Wi-Fi state, battery voltage,"
        " 4-bar signal icon</li>"
        "<li><span class='k'>Band</span>band / mode / stereo row</li>"
        "<li><span class='k'>Frequency</span>large digits + unit</li>"
        "<li><span class='k'>RSSI / SNR</span>two bars with numbers</li>"
        "<li><span class='k'>Param grid</span>BW / BFO / AGC lines</li>"
        "<li><span class='k'>INFO card</span>RDS in FM, EiBi in AM/SSB</li>"
        "<li><span class='k'>SIG graph</span>RSSI/SNR history</li>"
        "<li><span class='k'>Band map</span>centered dial</li>"
        "<li><span class='k'>Panel</span>MENU/SETTINGS guide, horizontal or vertical</li></ul>"
        "<h3>Primitives</h3>"
        "<ul><li><b>Signal icon</b> &mdash; 4-bar Wi-Fi level, place anywhere,"
        " any size (bars scale with the box), color is editable</li>"
        "<li><b>Text</b>, <b>Bar</b>, <b>Rect</b>, <b>Line</b>, <b>Toast</b></li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>EDITING</div>"
        "<h3>Selection</h3>"
        "<ul><li>Click to select, Shift+click for multi-select</li>"
        "<li>Delete to remove, Ctrl+D duplicate, Ctrl+Z / Ctrl+Shift+Z undo/redo</li>"
        "<li>Arrow keys nudge, Shift+Arrow moves 8 px</li></ul>"
        "<h3>Resize</h3>"
        "<ul><li>Selected widgets show <b>8 blue handles</b> (4 corners + 4 edges)</li>"
        "<li>Drag any handle to resize from that side</li>"
        "<li>Minimum 8 &times; 4 px, stays inside the screen</li></ul>"
        "<h3>Alignment guides</h3>"
        "<ul><li>While moving, edges and centers snap to other widgets and to the"
        " screen center</li>"
        "<li>Red dashed lines show the alignment axis (within 4 px)</li></ul>"
        "<h3>Zoom</h3>"
        "<ul><li>Use the <b>Zoom</b> slider (50&ndash;200%%) next to Snap</li>"
        "<li>Pick the anchor: center or top-left</li>"
        "<li>Ctrl + mouse wheel also zooms</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>COLORS</div>"
        "<ul><li>16 palette slots: background, panel, accent, text and more</li>"
        "<li>Edits apply to the radio immediately after saving</li>"
        "<li><b>Reset colors</b> restores the firmware dark theme</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>SAVE &amp; LOAD</div>"
        "<ul><li><b>Save to radio</b> writes a named layout and activates it</li>"
        "<li><b>UI List</b> loads or deletes saved layouts</li>"
        "<li><b>Download</b> exports a <code>.mrpack</code> project file</li>"
        "<li>Names: letters, digits, <code>_</code>, <code>-</code> (1&ndash;24)</li>"
        "<li>Limits: 128 widgets per layout, 16 KB layout file</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>THEME &amp; MENUS</div>"
        "<ul><li>Custom themes pick up the saved layout palette</li>"
        "<li>MENU/SETTINGS follow the panel position and orientation</li>"
        "<li>Horizontal panels scroll one item at a time at the edges</li></ul>"
        "</section>"

        "<section class='card'><div class='sec'>LICENSE</div>"
        "<p>Editor and firmware code: MIT. Bundled components keep their own"
        " licenses (lovyan_gfx, littlefs, ESP-IDF, display). See the Licenses"
        " page on the radio for the full notices.</p>"
        "<a class='btn' style='width:100%%;margin-top:10px' href='/licenses'>"
        "Open Licenses</a></section>"

        "<div class='hubfoot'>Designed &amp; developed by <b>@gnbd</b><br>"
        "<a href='https://gnbdatsmini.netlify.app/docs' target='_blank'"
        " rel='noopener noreferrer'>gnbdatsmini.netlify.app</a></div>"
        "</main></body></html>", WEB_STYLE);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n < 0 ? 0 : (size_t)n);
}

esp_err_t http_radio_handler(httpd_req_t *req)
{
    if (!s_setup_done) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/setup");
        return httpd_resp_send(req, "", 0);
    }
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char nav[2048];
    web_nav(nav, sizeof(nav), 0);

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>MINI-radio</title><style>%s</style></head><body>"
        "%s%s%s<script>%s</script></body></html>",
        WEB_STYLE, WEB_ROOT_MAIN, nav, WEB_WIFI_MODAL, WEB_ROOT_JS);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

void do_save(void);
void wifi_off(void);
esp_err_t wifi_start_ap(void);
esp_err_t wifi_sta_connect(void);

void url_decode(char *s)
{
    char *o = s;
    while (*s) {
        if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
            char h[3] = { s[1], s[2], 0 };
            *o++ = (char)strtol(h, NULL, 16);
            s += 3;
        } else if (*s == '+') {
            *o++ = ' ';
            s++;
        } else {
            *o++ = *s++;
        }
    }
    *o = '\0';
}

static char s_web_user[16] = "admin";
static char s_web_pass[65];
static bool s_web_auth_on;

static void sha256_hex(const char *s, char *out)
{
    unsigned char d[32];
    mbedtls_sha256((const unsigned char *)s, strlen(s), d, 0);
    for (int i = 0; i < 32; ++i) {
        sprintf(out + i * 2, "%02x", d[i]);
    }
    out[64] = '\0';
}

static void web_auth_init(void)
{
    char u[16];
    char p[65];
    if (storage_load_web_auth(u, sizeof(u), p, sizeof(p)) == ESP_OK) {
        snprintf(s_web_user, sizeof(s_web_user), "%s", u);
        if (strlen(p) == 64) {
            snprintf(s_web_pass, sizeof(s_web_pass), "%s", p);
        } else {
            sha256_hex(p, s_web_pass);
            storage_save_web_auth(s_web_user, s_web_pass);
        }
    } else {
        sha256_hex("12345678", s_web_pass);
        storage_save_web_auth(s_web_user, s_web_pass);
    }
    storage_load_web_auth_on(&s_web_auth_on);
}

static bool basic_auth_ok(httpd_req_t *req)
{
    char hdr[160];
    if (!s_web_pass[0]) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) !=
        ESP_OK) {
        return false;
    }
    if (strncmp(hdr, "Basic ", 6) != 0) {
        return false;
    }
    unsigned char dec[160];
    size_t dlen = sizeof(dec) - 1;
    if (mbedtls_base64_decode(dec, sizeof(dec) - 1, &dlen,
                              (const unsigned char *)(hdr + 6),
                              strlen(hdr + 6)) != 0) {
        return false;
    }
    dec[dlen] = '\0';
    char *colon = strchr((char *)dec, ':');
    if (!colon) {
        return false;
    }
    *colon = '\0';
    if (strcmp((char *)dec, s_web_user) != 0) {
        return false;
    }
    char h[65];
    sha256_hex(colon + 1, h);
    return strcmp(h, s_web_pass) == 0;
}

bool web_authorized(httpd_req_t *req)
{
    return !s_setup_done || !s_web_auth_on || basic_auth_ok(req);
}

esp_err_t web_require_auth(httpd_req_t *req)
{
    httpd_resp_set_status(req, "401 Unauthorized");
    httpd_resp_set_hdr(req, "WWW-Authenticate",
                       "Basic realm=\"miniradio\", charset=\"UTF-8\"");
    if (strncmp(req->uri, "/api/", 5) == 0) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"error\":\"auth\"}");
    }
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, "<h1>401</h1>Authentication required");
}

static void form_get(const char *body, const char *key, char *out, size_t n)
{
    out[0] = '\0';
    size_t kl = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t i = 0;
            while (v[i] && v[i] != '&' && i + 1 < n) {
                out[i] = v[i];
                i++;
            }
            out[i] = '\0';
            url_decode(out);
            return;
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
}

esp_err_t http_webauth_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[64];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char on[8];
        if (httpd_query_key_value(q, "on", on, sizeof(on)) == ESP_OK) {
            s_web_auth_on = (on[0] == '1');
            storage_save_web_auth_on(s_web_auth_on);
            httpd_resp_set_type(req, "application/json");
            return httpd_resp_sendstr(req, "{\"ok\":true}");
        }
    }
    char body[192];
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len > 0) {
        body[len] = '\0';
        char u[32];
        char p[64];
        form_get(body, "u", u, sizeof(u));
        form_get(body, "p", p, sizeof(p));
        if (u[0]) {
            snprintf(s_web_user, sizeof(s_web_user), "%.15s", u);
        }
        if (strlen(p) >= 4) {
            sha256_hex(p, s_web_pass);
        }
        storage_save_web_auth(s_web_user, s_web_pass);
    }
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/settings");
    return httpd_resp_send(req, "OK", 2);
}

esp_err_t http_screenshot_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    void *png = NULL;
    size_t len = 0;
    if (display_capture_png(&png, &len) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "capture failed");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/png");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"miniradio.png\"");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, (const char *)png, len);
    display_capture_free(png);
    return err;
}

static const char SETUP_JS[] =
    "const $=id=>document.getElementById(id);"
    "let wifiOk=0;"
    "function msg(t){$('msg').textContent=t;}"
    "$('utc').value=document.body.dataset.utc;"
    "$('unit').value=document.body.dataset.unit;"
    "$('batt').value=document.body.dataset.batt;"
    "function syncTime(){fetch('/api/cmd?set=time&v='+"
    "Math.floor(Date.now()/1000),{cache:'no-store'})"
    ".then(()=>msg('Browser time set'));}"
    "function scan(){fetch('/api/cmd?wifi=scan',{cache:'no-store'})"
    ".then(()=>setTimeout(loadNets,1200));}"
    "async function loadNets(){try{const r=await fetch('/api/wifi',"
    "{cache:'no-store'});const j=await r.json();const s=$('ssid');"
    "const cur=s.value;s.innerHTML='';(j.networks||[]).forEach(n=>{"
    "const o=document.createElement('option');o.value=n.ssid;"
    "o.textContent=n.ssid+' ('+n.rssi+')';s.appendChild(o);});"
    "if(cur)s.value=cur;$('wstat').textContent=(j.state||'')+"
    "(j.ip?' '+j.ip:'');if(j.scanning)setTimeout(loadNets,1200);}"
    "catch(e){}}"
    "async function connectWifi(){const ssid=$('ssid').value;"
    "const pass=$('pass').value;if(!ssid){msg('Select a network');return;}"
    "wifiOk=1;const b=new URLSearchParams({action:'wifi',ssid:ssid,pass:pass});"
    "const r=await fetch('/api/setup',{method:'POST',body:b});"
    "const j=await r.json();msg(j.ok?'Connecting...':(j.error||'Connect failed'));"
    "setTimeout(loadNets,1500);}"
    "function skipWifi(){wifiOk=0;msg('Wi-Fi skipped - offline mode');}"
    "async function finish(){const b=new URLSearchParams({action:'finish',"
    "wifi:wifiOk,utc:$('utc').value,unit:$('unit').value,batt:$('batt').value});"
    "const r=await fetch('/api/setup',{method:'POST',body:b});"
    "const j=await r.json();if(j.ok){msg('Saved. Rebooting...');"
    "document.querySelectorAll('button,select,input').forEach(x=>x.disabled=true);}"
    "else{msg(j.error||'Error');}}"
    "setTimeout(scan,400);setInterval(loadNets,3000);";

esp_err_t http_setup_handler(httpd_req_t *req)
{
    if (s_setup_done) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/");
        return httpd_resp_send(req, "", 0);
    }
    char utc_opts[1200];
    size_t o = 0;
    utc_opts[0] = '\0';
    for (int h = -12; h <= 14; ++h) {
        int w = snprintf(utc_opts + o, sizeof(utc_opts) - o,
                         "<option value='%d'>UTC%+d</option>", h, h);
        if (w < 0 || (size_t)w >= sizeof(utc_opts) - o) {
            break;
        }
        o += (size_t)w;
    }
    char wifi_esc[80];
    html_escape(wifi_esc, sizeof(wifi_esc),
                s_wifi_ssid[0] ? s_wifi_ssid : "-");
    int utc_h = s_utc_min / 60;
    if (utc_h < -12) utc_h = -12;
    if (utc_h > 14) utc_h = 14;

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><title>Setup - MINI-radio</title>"
        "<style>%s</style></head><body data-utc='%d' data-unit='%d'"
        " data-batt='%d'><div class='top'><div class='brand'>Setup</div>"
        "<span class='pill gray'>GNBD</span></div><main class='wrap'>"
        "<section class='card'><div class='sec'>1  TIME</div>"
        "<div class='setrow'><span class='k'>UTC offset</span>"
        "<select id='utc'>%s</select></div>"
        "<button class='btn soft' style='width:100%%;margin-top:8px'"
        " type='button' onclick='syncTime()'>Use browser time</button>"
        "<div class='hint'>With Wi-Fi, time syncs automatically via NTP."
        " Without Wi-Fi, use browser time.</div></section>"
        "<section class='card'><div class='sec'>2  WI-FI</div>"
        "<div class='hint'>AP: MINI-radio / %s</div>"
        "<div class='setrow'><span class='k'>Network</span>"
        "<select id='ssid'></select></div>"
        "<input id='pass' type='password' maxlength='63'"
        " placeholder='Wi-Fi password'>"
        "<div class='btns' style='margin-top:8px'>"
        "<button class='btn soft' type='button' onclick='scan()'>Scan</button>"
        "<button class='btn primary' type='button' onclick='connectWifi()'>"
        "Connect</button>"
        "<button class='btn soft' type='button' onclick='skipWifi()'>"
        "Skip</button></div>"
        "<div class='hint' id='wstat'>Scanning...</div>"
        "<div class='hint'>Current: %s</div></section>"
        "<section class='card'><div class='sec'>3  DISPLAY</div>"
        "<div class='setrow'><span class='k'>Frequency unit</span>"
        "<select id='unit'><option value='0'>MHz</option>"
        "<option value='1'>kHz</option></select></div>"
        "<div class='setrow'><span class='k'>Battery display</span>"
        "<select id='batt'><option value='0'>ICON</option>"
        "<option value='1'>VOLT</option><option value='2'>PERCENT</option>"
        "<option value='3'>%% + ICON</option>"
        "<option value='4'>V + ICON</option></select></div></section>"
        "<section class='card'><button class='btn primary'"
        " style='width:100%%' type='button' onclick='finish()'>"
        "Finish setup</button><div class='hint' id='msg'></div></section>"
        "</main><script>%s</script></body></html>",
        WEB_STYLE, utc_h, s_unit_mode, s_batt_view, utc_opts, s_ap_pass,
        wifi_esc, SETUP_JS);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

static esp_err_t setup_json(httpd_req_t *req, const char *status,
                            const char *body)
{
    if (status) {
        httpd_resp_set_status(req, status);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, body);
}

esp_err_t http_setup_api_handler(httpd_req_t *req)
{
    if (s_setup_done) {
        return setup_json(req, "403 Forbidden",
                          "{\"ok\":false,\"error\":\"setup done\"}");
    }
    char body[512];
    int len = httpd_req_recv(req, body, sizeof(body) - 1);
    if (len <= 0) {
        return setup_json(req, "400 Bad Request",
                          "{\"ok\":false,\"error\":\"empty\"}");
    }
    body[len] = '\0';
    char action[16];
    form_get(body, "action", action, sizeof(action));
    if (strcmp(action, "wifi") == 0) {
        char ssid[33];
        char pass[65];
        form_get(body, "ssid", ssid, sizeof(ssid));
        form_get(body, "pass", pass, sizeof(pass));
        if (!ssid[0]) {
            return setup_json(req, "400 Bad Request",
                              "{\"ok\":false,\"error\":\"select network\"}");
        }
        snprintf(s_wifi_ssid, sizeof(s_wifi_ssid), "%s", ssid);
        snprintf(s_wifi_pass, sizeof(s_wifi_pass), "%s", pass);
        if (wifi_setup_connect(s_wifi_ssid, s_wifi_pass) != ESP_OK) {
            return setup_json(req, "500 Internal Server Error",
                              "{\"ok\":false,\"error\":\"wifi failed\"}");
        }
        return setup_json(req, NULL, "{\"ok\":true}");
    }
    if (strcmp(action, "finish") == 0) {
        char v[24];
        form_get(body, "utc", v, sizeof(v));
        int utc_h = atoi(v);
        if (utc_h < -12) utc_h = -12;
        if (utc_h > 14) utc_h = 14;
        s_utc_min = (int16_t)(utc_h * 60);
        form_get(body, "unit", v, sizeof(v));
        s_unit_mode = atoi(v) ? 1 : 0;
        s_ui.unit_mode = s_unit_mode;
        form_get(body, "batt", v, sizeof(v));
        int batt = atoi(v);
        if (batt < 0) batt = 0;
        if (batt > 4) batt = 4;
        s_batt_view = (uint8_t)batt;
        s_ui.batt_view = s_batt_view;
        form_get(body, "wifi", v, sizeof(v));
        int want_wifi = atoi(v) != 0;
        if (want_wifi && !s_wifi_ssid[0]) {
            return setup_json(req, "400 Bad Request",
                              "{\"ok\":false,\"error\":\"no wifi\"}");
        }
        web_cmd_t c;
        memset(&c, 0, sizeof(c));
        c.type = WEB_CMD_SETUP_FINISH;
        c.a = want_wifi ? 1 : 0;
        if (!web_cmd_push(&c)) {
            return setup_json(req, "500 Internal Server Error",
                              "{\"ok\":false,\"error\":\"busy\"}");
        }
        return setup_json(req, NULL, "{\"ok\":true}");
    }
    return setup_json(req, "400 Bad Request",
                      "{\"ok\":false,\"error\":\"unknown action\"}");
}

esp_err_t http_licenses_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char nav[2048];
    web_nav(nav, sizeof(nav), -1);
    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><title>Licenses - MINI-radio</title>"
        "<style>%s</style></head><body>"
        "<div class='top'><div class='brand'>Licenses</div>"
        "<span class='pill gray'>Notices</span></div>"
        "<main class='wrap'>"
        "<section class='card'><div class='sec'>MINIRADIO</div>"
        "<div class='sub'>MIT License. Copyright (c) miniradio"
        " Contributors.</div>"
        "<div class='sub'>Radio firmware author: GNBD.</div></section>"
        "<section class='card'><div class='sec'>DISPLAY PORT</div>"
        "<div class='sub'>ESP32-SI4732 Radio / Max Arnold. MIT License."
        " ST7789/GC9307 LovyanGFX backend.</div></section>"
        "<section class='card'><div class='sec'>LOVYANGFX</div>"
        "<div class='sub'>BSD 2-Clause License. Includes TFT_eSPI derived"
        " code under the FreeBSD License. See components/lovyan_gfx/"
        "license.txt.</div></section>"
        "<section class='card'><div class='sec'>LITTLEFS</div>"
        "<div class='sub'>joltwallet LittleFS. MIT License. See"
        " managed_components/joltwallet__littlefs/LICENSE.</div></section>"
        "<section class='card'><div class='sec'>ESP-IDF / MBEDTLS</div>"
        "<div class='sub'>Apache License 2.0.</div></section>"
        "<section class='card'><div class='sec'>SI4732 SSB PATCH</div>"
        "<div class='sub'>Pu2CLR SI4735 Arduino Library SSB patch data."
        " Silicon Laboratories AN332. Copyright respective authors.</div>"
        "</section></main>%s</body></html>",
        WEB_STYLE, nav);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

void fmt_freq_web(uint32_t hz, radio_mode_t mode, char *buf, size_t n)
{
    if (mode == RADIO_MODE_FM) {
        snprintf(buf, n, "%lu.%02lu MHz",
                 (unsigned long)(hz / 1000000),
                 (unsigned long)((hz / 10000) % 100));
    } else if (s_unit_mode == 1) {
        snprintf(buf, n, "%lu kHz", (unsigned long)(hz / 1000));
    } else {
        snprintf(buf, n, "%lu.%03lu MHz",
                 (unsigned long)(hz / 1000000),
                 (unsigned long)((hz / 1000) % 1000));
    }
}

const char *wifi_state_str(void)
{
    if (s_wifi_mode == 3) {
        return s_sta_connected ? "STA" : "AP";
    }
    if (s_wifi_mode == 1) {
        return "AP";
    }
    if (s_wifi_mode == 2) {
        return "STA";
    }
    if (s_ui.wifi_state == 3) {
        return "SCAN";
    }
    return "OFF";
}

const char *wifi_ip_str(void)
{
    if (s_wifi_mode == 3) {
        return s_sta_connected ? s_sta_ip : "192.168.4.1";
    }
    if (s_wifi_mode == 1) {
        return "192.168.4.1";
    }
    if (s_wifi_mode == 2 && s_sta_connected) {
        return s_sta_ip;
    }
    return "";
}

void local_datetime(int *y, int *mo, int *d, int *h, int *mi);
int bw_max(void);

esp_err_t http_status_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char freq[28];
    char bands[320];
    char station[160];
    char ssid[80];
    char steps[320];
    char bws[240];

    fmt_freq_web(s_ui.freq_hz, s_ui.mode, freq, sizeof(freq));
    json_escape(station, sizeof(station), s_ui.station ? s_ui.station : "");
    json_escape(ssid, sizeof(ssid), s_wifi_ssid);

    int slot = mode_slot(s_ui.mode);
    size_t so = 0;
    steps[0] = '\0';
    for (int i = 0; i <= step_count(slot); ++i) {
        char lbl[16];
        if (i == 0) {
            snprintf(lbl, sizeof(lbl), "BAND");
        } else {
            int hz = (int)step_at(slot, i - 1);
            if (hz % 1000 == 0) {
                snprintf(lbl, sizeof(lbl), "%dK", hz / 1000);
            } else {
                snprintf(lbl, sizeof(lbl), "%dH", hz);
            }
        }
        int w = snprintf(steps + so, sizeof(steps) - so, "%s\"%s\"",
                         i ? "," : "", lbl);
        if (w < 0) {
            break;
        }
        so += (size_t)w;
        if (so >= sizeof(steps)) {
            so = sizeof(steps) - 1;
            break;
        }
    }
    steps[so] = '\0';

    static const char *fm[]  = {"AUTO", "40K", "60K", "84K", "110K"};
    static const char *am[]  = {"1K", "1.8K", "2K", "2.5K", "3K", "4K", "6K"};
    static const char *ssb[] = {"500", "1K", "1.2K", "2.2K", "3K", "4K"};
    so = 0;
    bws[0] = '\0';
    for (int i = 0; i <= bw_max(); ++i) {
        const char *lbl = (slot == 0) ? fm[i] : (slot == 1 ? am[i] : ssb[i]);
        int w = snprintf(bws + so, sizeof(bws) - so, "%s\"%s\"",
                         i ? "," : "", lbl);
        if (w < 0) {
            break;
        }
        so += (size_t)w;
        if (so >= sizeof(bws)) {
            so = sizeof(bws) - 1;
            break;
        }
    }
    bws[so] = '\0';

    int yy, mo, dd, hh, mm;
    local_datetime(&yy, &mo, &dd, &hh, &mm);
    int sq = mode_dsp_slot(s_ui.mode);

    size_t bo = 0;
    bands[0] = '\0';
    for (size_t i = 0; i < band_count && bo < sizeof(bands); ++i) {
        char name[32];
        json_escape(name, sizeof(name), band_table[i].name);
        int w = snprintf(bands + bo, sizeof(bands) - bo, "%s\"%s\"",
                         i ? "," : "", name);
        if (w < 0) {
            break;
        }
        bo += (size_t)w;
        if (bo >= sizeof(bands)) {
            bo = sizeof(bands) - 1;
        }
    }
    bands[bo] = '\0';

    int n = snprintf(page, WEB_PAGE_MAX,
        "{\"freq\":\"%s\",\"freq_hz\":%lu,\"band\":\"%s\",\"band_idx\":%d,"
        "\"bands\":[%s],\"mode\":\"%s\",\"stereo\":%s,"
        "\"step\":%d,\"steps\":[%s],\"bw\":%d,\"bws\":[%s],"
        "\"bfo\":%ld,\"bfo_max\":%d,\"ssb\":%s,"
        "\"rds\":%s,\"stereo_force\":%s,\"deemph75\":%s,\"agc\":%s,"
        "\"agc_idx\":%d,\"agc_sel\":%d,\"agc_max\":%u,"
        "\"avc\":%u,\"softmute\":%u,\"squelch_on\":%s,\"squelch\":%u,"
        "\"squelch_type\":\"%s\","
        "\"rssi\":%d,\"snr\":%d,\"volume\":%u,\"vmax\":%u,"
        "\"battery\":%u,\"mv\":%u,\"preset\":%d,"
        "\"wifi\":\"%s\",\"ip\":\"%s\",\"ssid\":\"%s\","
        "\"utc_min\":%d,\"follow\":%s,"
        "\"date\":\"%04d-%02d-%02d\",\"clock\":\"%02d:%02d\","
        "\"seeking\":%s,\"radio\":%s,\"lineflt\":%s,\"nb\":%s,\"nbprobe\":%d,"
        "\"station\":\"%s\"}",
        freq, (unsigned long)s_ui.freq_hz, band_table[s_ui.band_idx].name,
        s_ui.band_idx, bands, mode_str(s_ui.mode),
        (s_ui.mode == RADIO_MODE_FM && s_ui.stereo) ? "true" : "false",
        (step_idx_cur() < 0) ? 0 : (step_idx_cur() + 1), steps,
        bw_index(slot, s_bw[slot]), bws, (long)s_bfo, BFO_MAX_HZ,
        band_is_ssb(s_ui.mode) ? "true" : "false",
        s_rds_on ? "true" : "false",
        s_stereo_force ? "true" : "false",
        s_deemph_75 ? "true" : "false",
        (s_agc_idx < 0) ? "true" : "false",
        (int)s_agc_idx, agc_sel_index(), (unsigned)agc_max_idx(),
        s_avc, s_softmute,
        s_squelch_on ? "true" : "false",
        s_squelch_on ? s_squelch_thr[sq] : 0,
        s_squelch_type[sq] ? "SNR" : "RSSI",
        s_ui.have_rsq ? s_ui.rsq.rssi : 0,
        s_ui.have_rsq ? s_ui.rsq.snr : 0,
        s_ui.volume, (unsigned)AUDIO_VOLUME_MAX,
        s_ui.have_battery ? s_ui.battery.percent : 0,
        s_ui.have_battery ? s_ui.battery.millivolt : 0,
        s_ui.preset_slot, wifi_state_str(), wifi_ip_str(), ssid,
        s_utc_min, s_follow_browser ? "true" : "false",
        yy, mo, dd, hh, mm,
        s_ui.seeking ? "true" : "false", s_ui.radio_ok ? "true" : "false",
        radio_am_line_filter() ? "true" : "false",
        radio_am_nb() ? "true" : "false", radio_nb_probe_result(),
        station);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

esp_err_t http_wifi_api_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    static char nets[2048];
    size_t o = 0;
    nets[0] = '\0';

    if (!s_scan_running) {
        for (uint16_t i = 0; i < s_scan_n; ++i) {
            if (s_scan_buf[i][0] == '\0') {
                continue;
            }
            char e[200];
            json_escape(e, sizeof(e), s_scan_buf[i]);
            size_t need = strlen(e) + 64;
            if (sizeof(nets) - o <= need) {
                break;
            }
            int w = snprintf(nets + o, sizeof(nets) - o,
                             "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secure\":%s}",
                             o ? "," : "", e, s_scan_rssi[i],
                             s_scan_secure[i] ? "true" : "false");
            if (w < 0 || (size_t)w >= sizeof(nets) - o) {
                break;
            }
            o += (size_t)w;
            nets[o] = '\0';
        }
    }

    char ssid_esc[80];
    json_escape(ssid_esc, sizeof(ssid_esc), s_wifi_ssid);

    int n = snprintf(page, WEB_PAGE_MAX,
        "{\"state\":\"%s\",\"ip\":\"%s\",\"ssid\":\"%s\",\"rssi\":%d,"
        "\"scanning\":%s,\"networks\":[%s]}",
        wifi_state_str(), wifi_ip_str(), ssid_esc,
        s_ui.wifi_rssi ? s_ui.wifi_rssi : 0,
        s_scan_running ? "true" : "false", nets);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

/* /api/adc — decode 입력용 ADC 샘플 스냅샷 (기본 GPIO 11, ADC2).
   ?n=개수(16..2048) &gpio=핀번호. Wi-Fi가 ADC2를쓰는 중이면 err 반환. */
esp_err_t http_adc_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[128];
    char val[16];
    int gpio = 11;
    int n = 256;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        if (httpd_query_key_value(q, "gpio", val, sizeof(val)) == ESP_OK) {
            gpio = atoi(val);
        }
        if (httpd_query_key_value(q, "n", val, sizeof(val)) == ESP_OK) {
            n = atoi(val);
        }
    }
    if (n < 16) {
        n = 16;
    }
    if (n > 2048) {
        n = 2048;
    }

    adc_unit_t unit;
    adc_channel_t chan;
    adc_oneshot_unit_handle_t h = NULL;
    const char *err = NULL;
    int got = 0;

    if (adc_oneshot_io_to_channel(gpio, &unit, &chan) != ESP_OK) {
        err = "gpio";
    } else {
        adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = unit };
        if (adc_oneshot_new_unit(&ucfg, &h) != ESP_OK) {
            h = NULL;
            err = "busy";
        } else {
            adc_oneshot_chan_cfg_t ccfg = {
                .atten = ADC_ATTEN_DB_12,
                .bitwidth = ADC_BITWIDTH_DEFAULT,
            };
            if (adc_oneshot_config_channel(h, chan, &ccfg) != ESP_OK) {
                err = "cfg";
            }
        }
    }

    size_t o = (size_t)snprintf(page, WEB_PAGE_MAX,
                                "{\"gpio\":%d,\"fs\":8000,\"n\":%d,\"data\":[",
                                gpio, n);
    if (o >= WEB_PAGE_MAX) {
        o = WEB_PAGE_MAX - 1;
    }

    if (!err) {
        int64_t next = esp_timer_get_time();
        for (int i = 0; i < n; ++i) {
            int raw = 0;
            if (adc_oneshot_read(h, chan, &raw) != ESP_OK) {
                err = "read";
                break;
            }
            int w = snprintf(page + o, WEB_PAGE_MAX - o, "%s%d",
                             i ? "," : "", raw);
            if (w < 0 || (size_t)w >= WEB_PAGE_MAX - o) {
                break;
            }
            o += (size_t)w;
            got = i + 1;
            next += 1000000 / 8000;
            int64_t now = esp_timer_get_time();
            if (next > now) {
                esp_rom_delay_us((uint32_t)(next - now));
            } else {
                next = now;
            }
        }
    }
    if (h) {
        adc_oneshot_del_unit(h);
    }

    if (o < WEB_PAGE_MAX) {
        int w = snprintf(page + o, WEB_PAGE_MAX - o, "],\"got\":%d%s%s%s}",
                         got, err ? ",\"err\":\"" : "",
                         err ? err : "", err ? "\"" : "");
        if (w > 0 && (size_t)w < WEB_PAGE_MAX - o) {
            o += (size_t)w;
        }
    }
    page[o < WEB_PAGE_MAX ? o : WEB_PAGE_MAX - 1] = '\0';

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, (ssize_t)o);
}

/* GET /api/stream — raw PCM s16le 8 kHz mono, chunked. 브라우저 /listen에서 재생. */
esp_err_t http_pcm_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[64];
    int gpio = 11;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[12];
        if (httpd_query_key_value(q, "gpio", v, sizeof(v)) == ESP_OK) {
            gpio = atoi(v);
        }
    }
    adc_unit_t unit;
    adc_channel_t chan;
    if (adc_oneshot_io_to_channel(gpio, &unit, &chan) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad gpio");
    }
    adc_oneshot_unit_handle_t h = NULL;
    adc_oneshot_unit_init_cfg_t uc = { .unit_id = unit };
    if (adc_oneshot_new_unit(&uc, &h) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                   "adc busy");
    }
    adc_oneshot_chan_cfg_t cc = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    adc_oneshot_config_channel(h, chan, &cc);

    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    static int16_t blk[256];
    esp_err_t err = ESP_OK;
    int64_t next = esp_timer_get_time();
    while (1) {
        for (int i = 0; i < 256; ++i) {
            int raw = 0;
            adc_oneshot_read(h, chan, &raw);
            blk[i] = (int16_t)(raw - 2048);
            next += 125;                    /* 8 kHz */
            int64_t now = esp_timer_get_time();
            if (next > now) {
                esp_rom_delay_us((uint32_t)(next - now));
            } else {
                next = now;
            }
        }
        err = httpd_resp_send_chunk(req, (const char *)blk, sizeof(blk));
        if (err != ESP_OK) {
            break;                          /* 클라이언트 끊김 */
        }
    }
    httpd_resp_send_chunk(req, NULL, 0);
    adc_oneshot_del_unit(h);
    return err;
}

/* GET /listen — ADC 라이브 재생 페이지 (ScriptProcessor,8k→ctx rate 선형 보간) */
esp_err_t http_listen_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    static const char html[] =
        "<!doctype html><meta charset=utf-8><meta name=viewport "
        "content='width=device-width,initial-scale=1'><title>listen</title>"
        "<body style='background:#0b0f16;color:#e8edf5;font-family:sans-serif;"
        "text-align:center;padding-top:48px'>"
        "<button id=b style='font-size:22px;padding:16px 36px;background:#16202e;"
        "color:#e8edf5;border:1px solid #2b3a4d;border-radius:12px'>▶ PLAY</button>"
        "<div id=s style='margin-top:18px;color:#8fa3ba'></div>"
        "<script>"
        "let ctx,proc,run=false,rd;"
        "const N=16384,M=N-1,ring=new Float32Array(N);let w=0,r=0,n=0;"
        "const $=id=>document.getElementById(id);"
        "$('b').onclick=async()=>{"
        "if(run){run=false;try{rd.cancel()}catch(e){};"
        "if(proc)proc.disconnect();if(ctx)ctx.close();"
        "$('b').textContent='▶ PLAY';return;}"
        "run=true;$('b').textContent='■ STOP';$('s').textContent='connecting...';"
        "ctx=new AudioContext();"
        "proc=ctx.createScriptProcessor(2048,0,1);let pos=0;"
        "proc.onaudioprocess=e=>{"
        "const o=e.outputBuffer.getChannelData(0);"
        "const st=8000/ctx.sampleRate;"
        "for(let i=0;i<o.length;i++){"
        "if(n<2){o[i]=0;continue;}"
        "const a=ring[r],b=ring[(r+1)&M];"
        "o[i]=a+(b-a)*pos;pos+=st;"
        "while(pos>=1){pos-=1;r=(r+1)&M;n--;}}};"
        "proc.connect(ctx.destination);"
        "try{"
        "const resp=await fetch('/api/stream',{cache:'no-store'});"
        "if(!resp.ok)throw new Error('HTTP '+resp.status);"
        "rd=resp.body.getReader();let carry=null,bytes=0;"
        "while(run){"
        "const {done,value}=await rd.read();if(done)break;"
        "let u=value;"
        "if(carry){const t=new Uint8Array(carry.length+u.length);"
        "t.set(carry);t.set(u,carry.length);u=t;}"
        "const c=u.length>>1;"
        "const dv=new DataView(u.buffer,u.byteOffset,c*2);"
        "for(let i=0;i<c;i++){"
        "if(n>=N){r=(r+1)&M;n--;}"
        "ring[w]=dv.getInt16(i*2,true)/32768;w=(w+1)&M;n++;}"
        "bytes+=c*2;"
        "carry=(u.length&1)?u.subarray(c*2):null;"
        "if(n>2400)$('s').textContent='streaming '+(bytes/1024|0)+' KB';}"
        "if(run)$('s').textContent='stream ended';"
        "}catch(e){$('s').textContent='error: '+e.message;}"
        "};"
        "</script></body>";
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
}

bool web_cmd_push(const web_cmd_t *c)
{
    if (!s_web_q || c->type == WEB_CMD_NONE) {
        return false;
    }
    return xQueueSend(s_web_q, c, 0) == pdTRUE;
}

bool web_back_target(const char *back, char *out, size_t n)
{
    if (strcmp(back, "/") == 0 || strcmp(back, "/radio") == 0 ||
        strcmp(back, "/presets") == 0 ||
        strcmp(back, "/wifi") == 0 || strcmp(back, "/info") == 0) {
        size_t l = strlen(back);
        if (l < n) {
            memcpy(out, back, l + 1);
            return true;
        }
    }
    return false;
}

static bool parse_int(const char *s, int32_t *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end != '\0' || v < -2147483647L || v > 2147483647L) {
        return false;
    }
    *out = (int32_t)v;
    return true;
}

static bool request_is_same_origin(httpd_req_t *req)
{
    char site[32];
    if (httpd_req_get_hdr_value_str(req, "Sec-Fetch-Site", site, sizeof(site)) == ESP_OK) {
        if (strcmp(site, "same-origin") != 0 && strcmp(site, "none") != 0) {
            return false;
        }
    }
    char origin[128];
    if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) == ESP_OK) {
        char host[64];
        const char *h = strstr(origin, "://");
        if (!h || httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK ||
            strcmp(h + 3, host) != 0) {
            return false;
        }
    }
    return true;
}

esp_err_t http_cmd_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[512];
    char val[96];
    char arg[96];
    char back[16] = "";
    char back_url[16] = "";
    web_cmd_t c;
    memset(&c, 0, sizeof(c));

    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad query");
        return ESP_FAIL;
    }
    if (!request_is_same_origin(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "forbidden");
        return ESP_FAIL;
    }

    if (httpd_query_key_value(q, "back", val, sizeof(val)) == ESP_OK) {
        url_decode(val);
        if (web_back_target(val, back_url, sizeof(back_url))) {
            snprintf(back, sizeof(back), "%s", back_url);
        }
    }

    if (httpd_query_key_value(q, "tune", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_TUNE_STEP;
        c.a = (strcmp(val, "up") == 0) ? 1 : -1;
    } else if (httpd_query_key_value(q, "freq", val, sizeof(val)) == ESP_OK) {
        char *end = NULL;
        double f = strtod(val, &end);
        if (end == val || *end != '\0' || f <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad freq");
            return ESP_FAIL;
        }
        bool fm_band = (band_table[s_ui.band_idx].default_mode == RADIO_MODE_FM);
        bool mhz = fm_band || (strchr(val, '.') != NULL);
        double hz = mhz ? f * 1000000.0 : f * 1000.0;
        if (hz > 300000000.0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad freq");
            return ESP_FAIL;
        }
        c.type = WEB_CMD_TUNE_FREQ;
        c.a = (int32_t)hz;
    } else if (httpd_query_key_value(q, "volume", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_VOLUME;
        if (!parse_int(val, &c.a)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad volume");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "band", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_BAND;
        if (!parse_int(val, &c.a)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad band");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "mode", val, sizeof(val)) == ESP_OK) {
        if (strcmp(val, "FM") == 0) {
            c.a = RADIO_MODE_FM;
        } else if (strcmp(val, "LSB") == 0) {
            c.a = RADIO_MODE_LSB;
        } else if (strcmp(val, "USB") == 0) {
            c.a = RADIO_MODE_USB;
        } else {
            c.a = RADIO_MODE_AM;
        }
        c.type = WEB_CMD_MODE;
    } else if (httpd_query_key_value(q, "preset", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_PRESET_TUNE;
        if (!parse_int(val, &c.a)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad preset");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "save", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_PRESET_SAVE;
    } else if (httpd_query_key_value(q, "del", val, sizeof(val)) == ESP_OK) {
        c.type = WEB_CMD_PRESET_DEL;
        if (!parse_int(val, &c.a)) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad preset");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "radio", val, sizeof(val)) == ESP_OK) {
        int item = -1;
        if (strcmp(val, "lineflt") == 0) {
            /* AMPLFLT (AM power-line filter) toggle: v=0/1 */
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) != ESP_OK ||
                !parse_int(arg, &c.a)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad value");
                return ESP_FAIL;
            }
            c.type = WEB_CMD_AM_LINE_FLT;
            c.a = (c.a != 0);
        } else if (strcmp(val, "nb") == 0) {
            /* NB toggle (연구용): v=0/1 */
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) != ESP_OK ||
                !parse_int(arg, &c.a)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad value");
                return ESP_FAIL;
            }
            c.type = WEB_CMD_AM_NB;
            c.a = (c.a != 0);
        } else if (strcmp(val, "nbprobe") == 0) {
            c.type = WEB_CMD_AM_NB_PROBE;
        } else if (strcmp(val, "step") == 0) {
            item = RM_STEP;
        } else if (strcmp(val, "bw") == 0) {
            item = RM_BW;
        } else if (strcmp(val, "bfo") == 0) {
            item = RM_BFO;
        } else if (strcmp(val, "rds") == 0) {
            item = RM_RDS;
        } else if (strcmp(val, "stereo") == 0) {
            item = RM_STEREO;
        } else if (strcmp(val, "deemph") == 0) {
            item = RM_DEEMPH;
        } else if (strcmp(val, "agc") == 0) {
            item = RM_AGC;
        } else if (strcmp(val, "avc") == 0) {
            item = RM_AVC;
        } else if (strcmp(val, "softmute") == 0) {
            item = RM_SOFTMUTE;
        } else if (strcmp(val, "squelch") == 0) {
            item = RM_SQUELCH;
        } else if (strcmp(val, "ats") == 0) {
            item = RM_ATS;
        }
        if (item >= 0) {
            c.type = WEB_CMD_RADIO;
            c.a = item;
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) != ESP_OK ||
                !parse_int(arg, &c.b)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad value");
                return ESP_FAIL;
            }
            if (item == RM_BFO) {
                if (c.b > BFO_MAX_HZ) { c.b = BFO_MAX_HZ; }
                if (c.b < -BFO_MAX_HZ) { c.b = -BFO_MAX_HZ; }
            } else if (item == RM_BW) {
                if (c.b < 0) { c.b = 0; }
                if (c.b > bw_max()) { c.b = bw_max(); }
            } else if (item == RM_STEP) {
                int max = step_count(mode_slot(s_ui.mode));
                if (c.b < 0) { c.b = 0; }
                if (c.b > max) { c.b = max; }
            }
        }
    } else if (httpd_query_key_value(q, "set", val, sizeof(val)) == ESP_OK) {
        if (strcmp(val, "utc") == 0) {
            c.type = WEB_CMD_UTC;
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) != ESP_OK ||
                !parse_int(arg, &c.a)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad value");
                return ESP_FAIL;
            }
        } else if (strcmp(val, "time") == 0) {
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) == ESP_OK) {
                snprintf(c.s1, sizeof(c.s1), "%.*s", (int)sizeof(c.s1) - 1, arg);
                c.type = WEB_CMD_TIME;
            }
        } else if (strcmp(val, "follow") == 0) {
            c.type = WEB_CMD_FOLLOW;
            if (httpd_query_key_value(q, "v", arg, sizeof(arg)) != ESP_OK ||
                !parse_int(arg, &c.a)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad value");
                return ESP_FAIL;
            }
        }
    } else if (httpd_query_key_value(q, "ui", val, sizeof(val)) == ESP_OK) {
        if (strncmp(val, "RM_MOD_", 7) == 0 && val[7] >= 'A' && val[7] <= 'H' &&
            val[8] == '\0') {
            c.type = WEB_CMD_UI_EVENT;
            snprintf(c.s1, sizeof(c.s1), "%.*s", (int)sizeof(c.s1) - 1, val);
        } else {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad ui");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "setui", val, sizeof(val)) == ESP_OK) {
        if (strncmp(val, "ST_MOD_", 7) == 0 && val[7] >= 'A' && val[7] <= 'H' &&
            val[8] == '\0') {
            c.type = WEB_CMD_UI_EVENT;
            snprintf(c.s1, sizeof(c.s1), "%.*s", (int)sizeof(c.s1) - 1, val);
        } else {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad setui");
            return ESP_FAIL;
        }
    } else if (httpd_query_key_value(q, "wifi", val, sizeof(val)) == ESP_OK) {
        if (strcmp(val, "off") == 0) {
            c.type = WEB_CMD_WIFI_OFF;
        } else if (strcmp(val, "ap") == 0) {
            c.type = WEB_CMD_WIFI_AP;
        } else if (strcmp(val, "scan") == 0) {
            c.type = WEB_CMD_WIFI_SCAN;
        } else {
            char ssid[200] = "";
            char pass[256] = "";
            if (httpd_query_key_value(q, "ssid", ssid, sizeof(ssid)) == ESP_OK) {
                url_decode(ssid);
            }
            if (httpd_query_key_value(q, "pass", pass, sizeof(pass)) == ESP_OK) {
                url_decode(pass);
            }
            snprintf(c.s1, sizeof(c.s1), "%s", ssid);
            snprintf(c.s2, sizeof(c.s2), "%s", pass);
            c.type = WEB_CMD_WIFI_STA;
        }
    }

    if (c.type == WEB_CMD_NONE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "unknown cmd");
        return ESP_FAIL;
    }
    if (!web_cmd_push(&c)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
        return ESP_FAIL;
    }
    esp_err_t err;
    if (back[0]) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", back);
        httpd_resp_set_type(req, "text/plain");
        err = httpd_resp_send(req, "OK", 2);
    } else {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        err = httpd_resp_sendstr(req, "{\"ok\":true}");
    }
    return err;
}

esp_err_t http_info_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char nav[2048];
    web_nav(nav, sizeof(nav), 4);

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Info - MINI-radio</title><style>%s</style></head><body>"
        "<div class='top'><div class='brand'>Info</div>"
        "<span class='pill gray'>GNBD firmware</span></div>"
        "<main class='wrap'><section class='card'>"
        "<div class='rowline'><span class='k'>Project</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>Version</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>ESP-IDF</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>Build</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>Uptime</span>"
        "<span class='v'>%lu s</span></div></section>"
        "<section class='card'><div class='sec'>MEMORY</div>"
        "<div class='rowline'><span class='k'>Free heap</span>"
        "<span class='v'>%lu B</span></div>"
        "<div class='rowline'><span class='k'>Minimum free heap</span>"
        "<span class='v'>%lu B</span></div></section>"
        "<section class='card'><a class='btn soft' style='width:100%%'"
        " href='/licenses'>Licenses &amp; notices</a></section>"
        "</main>%s</body></html>",
        WEB_STYLE, app_project_name(), app_version(), app_idf_version(),
        app_build_no(), (unsigned long)(now_ms() / 1000),
        (unsigned long)esp_get_free_heap_size(),
        (unsigned long)esp_get_minimum_free_heap_size(), nav);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

esp_err_t http_presets_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    if (req->method == HTTP_POST) {
        if (!request_is_same_origin(req)) {
            httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "forbidden");
            return ESP_FAIL;
        }
        char body[192];
        int len = httpd_req_recv(req, body, sizeof(body) - 1);
        const char *err = NULL;
        if (len > 0) {
            body[len] = '\0';
            char act[8];
            form_get(body, "add", act, sizeof(act));
            if (act[0] == '1') {
                /* 수동 추가: band + mode + freq */
                char sb[8];
                char sm[8];
                char sf[24];
                form_get(body, "band", sb, sizeof(sb));
                form_get(body, "mode", sm, sizeof(sm));
                form_get(body, "f", sf, sizeof(sf));
                int bi = atoi(sb);
                char *end = NULL;
                double fv = strtod(sf, &end);
                if (bi < 0 || bi >= (int)band_count || end == sf || fv <= 0) {
                    err = "bad";
                } else {
                    const band_desc_t *bd = &band_table[bi];
                    bool mhz = (bd->default_mode == RADIO_MODE_FM) ||
                               (strchr(sf, '.') != NULL);
                    double hz = mhz ? fv * 1000000.0 : fv * 1000.0;
                    uint32_t f = (uint32_t)(hz + 0.5);
                    f = band_clamp_freq(bi, f);
                    f = band_snap_freq(bi, f, bd->step_hz);
                    int mode = (int)bd->default_mode;
                    if (mode != RADIO_MODE_FM) {
                        if (strcmp(sm, "LSB") == 0) {
                            mode = RADIO_MODE_LSB;
                        } else if (strcmp(sm, "USB") == 0) {
                            mode = RADIO_MODE_USB;
                        } else {
                            mode = RADIO_MODE_AM;
                        }
                    }
                    if (preset_index_for_freq(f, bi) >= 0) {
                        err = "dup";
                    } else if (s_presets.count >= STORAGE_PRESET_SLOTS) {
                        err = "full";
                    } else {
                        web_cmd_t nc;
                        memset(&nc, 0, sizeof(nc));
                        nc.type = WEB_CMD_PRESET_ADD;
                        nc.a = (int32_t)f;
                        nc.b = ((int32_t)bi << 8) | (mode & 0xFF);
                        if (!web_cmd_push(&nc)) {
                            err = "busy";
                        }
                    }
                }
            } else {
                char si[8];
                char nm[STORAGE_NAME_LEN];
                form_get(body, "i", si, sizeof(si));
                form_get(body, "n", nm, sizeof(nm));
                int idx = atoi(si);
                if (idx >= 0 && idx < STORAGE_PRESET_SLOTS) {
                    snprintf(s_pnames.name[idx], STORAGE_NAME_LEN, "%s", nm);
                    storage_save_names(&s_pnames);
                    if (s_hmi == HMI_FAV) {
                        fav_side_draw();
                    }
                }
            }
        }
        char loc[40];
        if (err) {
            snprintf(loc, sizeof(loc), "/presets?err=%s", err);
        } else {
            snprintf(loc, sizeof(loc), "/presets");
        }
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", loc);
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "OK", 2);
    }
    char q[128];
    char val[16];
    int edit = -1;
    char err_key[16] = "";
    bool save_dup = false;
    web_cmd_t c;
    memset(&c, 0, sizeof(c));

    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        if (httpd_query_key_value(q, "del", val, sizeof(val)) == ESP_OK) {
            c.type = WEB_CMD_PRESET_DEL;
            if (!parse_int(val, &c.a)) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad preset");
                return ESP_FAIL;
            }
        } else if (httpd_query_key_value(q, "save", val, sizeof(val)) == ESP_OK) {
            if (preset_index_for_freq(s_ui.freq_hz, s_ui.band_idx) >= 0) {
                save_dup = true;   /* 이미 등록된 주파수 */
            } else {
                c.type = WEB_CMD_PRESET_SAVE;
            }
        } else if (httpd_query_key_value(q, "edit", val, sizeof(val)) == ESP_OK) {
            int e = atoi(val);
            edit = (e >= 0 && e < STORAGE_PRESET_SLOTS) ? e : -1;
        }
        if (httpd_query_key_value(q, "err", val, sizeof(val)) == ESP_OK) {
            snprintf(err_key, sizeof(err_key), "%s", val);
        }
    }
    if (save_dup) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/presets?err=dup");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "OK", 2);
    }
    if (c.type != WEB_CMD_NONE) {
        if (!web_cmd_push(&c)) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
            return ESP_FAIL;
        }
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/presets");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "OK", 2);
    }

    char nav[2048];
    web_nav(nav, sizeof(nav), 1);

    char err_html[192] = "";
    if (strcmp(err_key, "dup") == 0) {
        snprintf(err_html, sizeof(err_html),
                 "<div class='err'>Already saved: same band and "
                 "frequency.</div>");
    } else if (strcmp(err_key, "full") == 0) {
        snprintf(err_html, sizeof(err_html),
                 "<div class='err'>Preset list is full (%d).</div>",
                 STORAGE_PRESET_SLOTS);
    } else if (strcmp(err_key, "busy") == 0) {
        snprintf(err_html, sizeof(err_html),
                 "<div class='err'>Device busy. Try again.</div>");
    } else if (err_key[0]) {
        snprintf(err_html, sizeof(err_html),
                 "<div class='err'>Invalid band or frequency.</div>");
    }

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Presets - MINI-radio</title><style>%s</style></head><body>"
        "<div class='top'><div class='brand'>Presets</div>"
        "<span class='pill'>%d / %d</span></div>"
        "<main class='wrap'><section class='card'>"
        "<div class='sec'>ADD PRESET</div>%s"
        "<form class='addp' method='post' action='/presets'>"
        "<input type='hidden' name='add' value='1'>"
        "<select name='band'>",
        WEB_STYLE, s_presets.count, STORAGE_PRESET_SLOTS, err_html);
    if (n < 0) {
        n = 0;
    } else if (n > (int)WEB_PAGE_MAX - 1) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    for (size_t i = 0; i < band_count && n < (int)WEB_PAGE_MAX - 1; ++i) {
        char be[48];
        html_escape(be, sizeof(be), band_table[i].name);
        int w = snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
                         "<option value='%u'>%s</option>", (unsigned)i, be);
        if (w < 0) {
            break;
        }
        n += w;
    }
    if (n > (int)WEB_PAGE_MAX - 1) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    {
        int w = snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
            "</select>"
            "<select name='mode'><option>FM</option><option>AM</option>"
            "<option>LSB</option><option>USB</option></select>"
            "<input name='f' inputmode='decimal' required"
            " placeholder='89.10 (FM MHz) / 1200 (kHz)'>"
            "<button class='btn primary' type='submit'>+ Add</button></form>"
            "<div class='hint'>FM bands use MHz, others use kHz. FM bands "
            "are always saved as FM. Duplicates are rejected.</div>"
            "</section><section class='card'>");
        if (w > 0) {
            n += w;
        }
        if (n < 0) {
            n = 0;
        } else if (n > (int)WEB_PAGE_MAX - 1) {
            n = (int)WEB_PAGE_MAX - 1;
        }
    }

    if (s_presets.count == 0) {
        n += snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
                      "<div class='empty'>No presets saved yet.</div>");
    }

    for (int i = 0; i < s_presets.count && n > 0 && n < (int)WEB_PAGE_MAX;
         ++i) {
        const preset_entry_t *p = &s_presets.slot[i];
        const char *bn = (p->band < band_count) ? band_table[p->band].name : "?";
        char f[28];
        fmt_freq_web(p->freq_hz, (radio_mode_t)p->mode, f, sizeof(f));
        char bn_esc[48];
        html_escape(bn_esc, sizeof(bn_esc), bn);
        char nm_esc[64];
        html_escape(nm_esc, sizeof(nm_esc), s_pnames.name[i]);
        char small[192];
        if (nm_esc[0]) {
            snprintf(small, sizeof(small), "%s &middot; %s &middot; %s",
                     nm_esc, bn_esc, mode_str((radio_mode_t)p->mode));
        } else {
            snprintf(small, sizeof(small), "%s &middot; %s",
                     bn_esc, mode_str((radio_mode_t)p->mode));
        }
        int w = snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
                         "<div class='item'><a class='pick' href='/api/cmd?"
                         "preset=%d&back=/presets'><span class='num'>P%02d</span>"
                         "<span class='txt'><b>%s</b><small>%s</small>"
                         "</span></a><a class='del' href='/presets?edit=%d'>Name</a>"
                         "<a class='del' href='/api/cmd?del=%d"
                         "&back=/presets'>Delete</a></div>",
                         i, i + 1, f, small, i, i);
        if (w < 0) {
            break;
        }
        n += w;
        if (i == edit) {
            /* 이름 편집 중인 행에만 입력 폼을 붙인다 (페이지 크기 절약) */
            w = snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
                         "<form class='nmf' method='post' action='/presets'>"
                         "<input type='hidden' name='i' value='%d'>"
                         "<input name='n' maxlength='15' value='%s'"
                         " placeholder='station name'>"
                         "<button class='del' type='submit'>Set</button></form>",
                         i, nm_esc);
            if (w < 0) {
                break;
            }
            n += w;
        }
    }
    if (n < 0) {
        n = 0;
    }
    if (n > (int)WEB_PAGE_MAX - 1) {
        n = (int)WEB_PAGE_MAX - 1;
    }
    int w = snprintf(page + n, WEB_PAGE_MAX - (size_t)n,
        "</section><div class='btns'>"
        "<a class='btn primary' style='width:100%%'"
        " href='/api/cmd?save=1&back=/presets'>Save current station</a>"
        "</div></main>%s</body></html>", nav);
    if (w > 0) {
        n += w;
        if (n > (int)WEB_PAGE_MAX - 1) {
            n = (int)WEB_PAGE_MAX - 1;
        }
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

esp_err_t http_wifi_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[256];
    char ssid[200] = "";
    char pass[256] = "";
    char mode[8] = "";
    char ssid_esc[200];
    web_cmd_t c;
    memset(&c, 0, sizeof(c));

    if (!request_is_same_origin(req)) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "forbidden");
        return ESP_FAIL;
    }

    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        httpd_query_key_value(q, "mode", mode, sizeof(mode));
        if (httpd_query_key_value(q, "ssid", ssid, sizeof(ssid)) == ESP_OK) {
            url_decode(ssid);
        }
        if (httpd_query_key_value(q, "pass", pass, sizeof(pass)) == ESP_OK) {
            url_decode(pass);
        }
    }

    if (strcmp(mode, "off") == 0) {
        c.type = WEB_CMD_WIFI_OFF;
    } else if (strcmp(mode, "ap") == 0) {
        c.type = WEB_CMD_WIFI_AP;
    } else if (ssid[0]) {
        snprintf(c.s1, sizeof(c.s1), "%s", ssid);
        snprintf(c.s2, sizeof(c.s2), "%s", pass);
        c.type = WEB_CMD_WIFI_STA;
    }
    if (c.type != WEB_CMD_NONE) {
        if (!web_cmd_push(&c)) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "busy");
            return ESP_FAIL;
        }
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/wifi");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "OK", 2);
    }

    html_escape(ssid_esc, sizeof(ssid_esc), s_wifi_ssid);
    const char *refresh = s_scan_running
        ? "<meta http-equiv='refresh' content='3'>" : "";

    static char scan_html[4096];
    size_t so = 0;
    scan_html[0] = '\0';
    if (s_scan_running) {
        snprintf(scan_html, sizeof(scan_html),
                 "<div class='sub'>Scanning...</div>");
    } else if (s_scan_n == 0) {
        snprintf(scan_html, sizeof(scan_html),
                 "<div class='sub'>No networks yet. Tap Scan.</div>");
    } else {
        for (uint16_t i = 0; i < s_scan_n && so < sizeof(scan_html); ++i) {
            if (s_scan_buf[i][0] == '\0') {
                continue;
            }
            char e[200];
            html_escape(e, sizeof(e), s_scan_buf[i]);
            int w = snprintf(scan_html + so, sizeof(scan_html) - so,
                             "<label class='ap'><input type='radio' name='ssid'"
                             " value='%s'><span>%s</span><span class='rssi'>"
                             "%d dBm%s</span></label>",
                             e, e, s_scan_rssi[i],
                             s_scan_secure[i] ? " &#128274;" : "");
            if (w < 0) {
                break;
            }
            so += (size_t)w;
            if (so >= sizeof(scan_html)) {
                so = sizeof(scan_html) - 1;
            }
            scan_html[so] = '\0';
        }
    }

    char nav[2048];
    web_nav(nav, sizeof(nav), 2);

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>%s" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Wi-Fi - MINI-radio</title><style>%s</style></head><body>"
        "<div class='top'><div class='brand'>Wi-Fi</div>"
        "<span class='pill'>%s</span></div><main class='wrap'>"
        "<section class='card'>"
        "<div class='rowline'><span class='k'>State</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>IP address</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>SSID</span>"
        "<span class='v'>%s</span></div>"
        "<div class='rowline'><span class='k'>Signal</span>"
        "<span class='v'>%d dBm</span></div></section>"
        "<section class='card'><div class='sec'>MANUAL CONNECTION</div>"
        "<form action='/api/cmd' method='get'>"
        "<input type='hidden' name='wifi' value='sta'>"
        "<input name='ssid' placeholder='SSID' value='%s'>"
        "<input name='pass' type='password' placeholder='Password'>"
        "<button class='btn primary' style='width:100%%;margin-top:8px'>"
        "Connect</button></form></section>"
        "<section class='card'><div class='sec'>AVAILABLE NETWORKS</div>"
        "<form action='/api/cmd' method='get'>"
        "<input type='hidden' name='wifi' value='sta'>%s"
        "<input name='pass' type='password' placeholder='Password'>"
        "<button class='btn primary' style='width:100%%;margin-top:8px'>"
        "Connect to selected</button></form>"
        "<div class='sub'>Network scan is available in STA mode.</div></section>"
        "<section class='card'><div class='sec'>NETWORK SCAN</div>"
        "<div class='btns'>"
        "<a class='btn soft' href='/api/cmd?wifi=scan&back=/wifi'>Scan</a>"
        "</div></section></main>%s</body></html>",
        refresh, WEB_STYLE, wifi_state_str(), wifi_state_str(), wifi_ip_str(),
        s_wifi_ssid[0] ? ssid_esc : "-",
        s_ui.wifi_rssi ? s_ui.wifi_rssi : 0,
        ssid_esc, scan_html, nav);
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}

esp_err_t http_settings_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char nav[2048];
    web_nav(nav, sizeof(nav), 3);
    char uesc[64];
    html_escape(uesc, sizeof(uesc), s_web_user);
    const char *wa_checked = s_web_auth_on ? "checked" : "";

    int n = snprintf(page, WEB_PAGE_MAX,
        "<!doctype html><html><head><meta charset='utf-8'>" WEB_THEME_HEAD
        "<meta name='viewport' content='width=device-width,initial-scale=1,"
        "viewport-fit=cover'><meta name='theme-color' content='#eef1f7'>"
        "<title>Settings - MINI-radio</title><style>%s</style></head><body>"
        "<div class='top'><div class='brand'>Settings</div>"
        "<span class='pill gray'>Clock</span></div>"
        "<main class='wrap'><section class='card'>"
        "<div class='rowline'><span class='k'>Device time</span>"
        "<span class='v' id='clock'>--</span></div>"
        "<div class='setrow'><span class='k'>UTC offset</span>"
        "<select id='utc' onchange='setUtc()'></select></div>"
        "<div class='sec' style='margin-top:18px'>SET TIME</div>"
        "<input id='time' type='datetime-local'"
        " oninput='timeTouched=true'>"
        "<button class='btn primary' style='width:100%%;margin-top:8px'"
        " onclick='setTime()'>Set time</button>"
        "<div class='setrow' style='margin-top:18px'>"
        "<span class='k'>Follow browser time</span>"
        "<select id='follow' onchange='setFollow()'>"
        "<option value='0'>OFF</option><option value='1'>ON</option>"
        "</select></div>"
        "<div class='btns' style='margin-top:10px'>"
        "<button class='btn soft' onclick='syncNow()'>Sync now</button></div>"
        "<div class='hint'>When ON, the clock syncs with this browser"
        " while this page is open.</div></section>"
        "<section class='card'><div class='sec'>APPEARANCE</div>"
        "<div class='setrow'><span class='k'>Theme</span>"
        "<select id='theme' onchange='setTheme(this.value)'>"
        "<option value='auto'>Auto</option><option value='light'>Light</option>"
        "<option value='dark'>Dark</option></select></div>"
        "<div class='hint'>Auto follows your device setting.</div>"
        "</section><section class='card'><div class='sec'>UI EDITOR</div>"
        "<a class='btn primary' style='width:100%%' href='/ui/'>Open UI Editor</a>"
        "<div class='hint'>Saved layouts are applied immediately and appear as "
        "THEME &gt; CUSTOM UI.</div></section>"
        "<section class='card'><div class='sec'>WEB LOGIN</div>"
        "<div class='setrow'><span class='k'>Require login</span>"
        "<label class='switch'><input type='checkbox' id='wa'"
        " onchange='setWebAuth(this.checked)' %s>"
        "<span class='slider'></span></label></div>"
        "<form method='post' action='/api/webauth'>"
        "<label class='k'>ID</label><input name='u' maxlength='15'"
        " value='%s' required>"
        "<label class='k'>PW</label><input name='p' type='password'"
        " maxlength='31' placeholder='blank = keep current'>"
        "<button class='btn primary' style='width:100%%;margin-top:8px'"
        " type='submit'>Save login</button></form>"
        "<div class='hint'>Browser login (HTTP Basic). "
        "Password blank keeps current. Initial: admin / 12345678</div>"
        "</section></main>%s"
        "<script>%s</script></body></html>",
        WEB_STYLE, wa_checked, uesc, nav,
        "const $=id=>document.getElementById(id);"
        "function setWebAuth(v){fetch('/api/webauth?on='+(v?1:0),"
        "{method:'POST'}).then(()=>location.reload());}"
        "let followOn=false,timeTouched=false;"
        "function setTheme(v){try{if(v==='auto'){"
        "delete document.documentElement.dataset.theme;"
        "localStorage.removeItem('mrTheme');}else{"
        "document.documentElement.dataset.theme=v;"
        "localStorage.setItem('mrTheme',v);}}catch(e){}}"
        "(function(){try{$('theme').value=localStorage.getItem('mrTheme')"
        "||'auto';}catch(e){}})();"
        "(function(){const u=$('utc');for(let h=-12;h<=14;h++){"
        "const o=document.createElement('option');o.value=h*60;"
        "o.textContent='UTC'+(h>=0?'+':'-')+"
        "String(Math.abs(h)).padStart(2,'0')+':00';u.appendChild(o);}})();"
        "function setUtc(){fetch('/api/cmd?set=utc&v='+$('utc').value,"
        "{cache:'no-store'}).then(()=>setTimeout(loadStatus,300));}"
        "function syncNow(){fetch('/api/cmd?set=time&v='+"
        "Math.floor(Date.now()/1000),{cache:'no-store'}).then(()=>setTimeout(loadStatus,300));}"
        "function setFollow(){const v=$('follow').value==='1';followOn=v;"
        "fetch('/api/cmd?set=follow&v='+(v?1:0),{cache:'no-store'});"
        "if(v)syncNow();}"
        "function setTime(){const v=$('time').value;if(!v)return;"
        "const [d,t]=v.split('T');const [y,mo,da]=d.split('-').map(Number);"
        "const [h,mi]=t.split(':').map(Number);const off=parseInt($('utc').value)||0;"
        "const e=Math.floor(Date.UTC(y,mo-1,da,h,mi)/1000)-off*60;"
        "followOn=false;$('follow').value='0';"
        "fetch('/api/cmd?set=follow&v=0',{cache:'no-store'}).then(()=>"
        "fetch('/api/cmd?set=time&v='+e,{cache:'no-store'}))"
        ".then(()=>{timeTouched=false;setTimeout(loadStatus,400);});}"
        "async function loadStatus(){try{const r=await fetch('/api/status',"
        "{cache:'no-store'});const s=await r.json();"
        "$('clock').textContent=s.date+' '+s.clock;"
        "if(document.activeElement!==$('utc'))$('utc').value=s.utc_min;"
        "$('follow').value=s.follow?'1':'0';"
        "if(!timeTouched&&document.activeElement!==$('time'))"
        "$('time').value=s.date+'T'+s.clock;"
        "if(s.follow&&!followOn){followOn=true;syncNow();}"
        "else if(!s.follow)followOn=false;"
        "}catch(e){$('clock').textContent='Offline';}}"
        "loadStatus();setInterval(loadStatus,1000);"
        "setInterval(()=>{if(followOn)syncNow();},60000);");
    if (n < 0) {
        n = 0;
    } else if (n >= (int)WEB_PAGE_MAX) {
        n = (int)WEB_PAGE_MAX - 1;
    }

    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, n);
}


/* ------------------------------------------------------------ /flash 파일 */

static const char *ctype_of(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) {
        return "application/octet-stream";
    }
    if (!strcasecmp(dot, ".html") || !strcasecmp(dot, ".htm")) {
        return "text/html; charset=utf-8";
    }
    if (!strcasecmp(dot, ".css")) {
        return "text/css; charset=utf-8";
    }
    if (!strcasecmp(dot, ".js")) {
        return "application/javascript; charset=utf-8";
    }
    if (!strcasecmp(dot, ".json")) {
        return "application/json";
    }
    if (!strcasecmp(dot, ".png")) {
        return "image/png";
    }
    if (!strcasecmp(dot, ".lua") || !strcasecmp(dot, ".txt") ||
        !strcasecmp(dot, ".md")) {
        return "text/plain; charset=utf-8";
    }
    return "application/octet-stream";
}

/* 웹 파일 관리자에서 감출 파일: wifi.txt 는 SSID/비밀번호가 평문이다. */
static bool web_file_hidden(const char *path)
{
    const char *base = path ? strrchr(path, '/') : NULL;
    base = base ? base + 1 : path;
    return base && strcmp(base, "wifi.txt") == 0;
}

/* ?path= 값을 /flash 기준 상대 경로로 */
static bool files_query_path(httpd_req_t *req, char *out, size_t n)
{
    char q[200];
    char val[160];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) {
        return false;
    }
    if (httpd_query_key_value(q, "path", val, sizeof(val)) != ESP_OK) {
        return false;
    }
    url_decode(val);
    return flashfs_path(val, out, n);
}

static esp_err_t http_files_api_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char full[176];
    if (!files_query_path(req, full, sizeof(full))) {
        snprintf(full, sizeof(full), "/flash");
    }
    if (flashfs_size(full) >= 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"not a folder\"}");
    }
    static flashfs_entry_t list[FLASHFS_MAX_ENTRIES];
    char rel[160];
    snprintf(rel, sizeof(rel), "%s", full[6] ? full + 6 : "");
    if (rel[0] == '\0') {
        snprintf(rel, sizeof(rel), "/");
    }
    int n = flashfs_list(rel, list, FLASHFS_MAX_ENTRIES);
    size_t o = 0;
    bool listed = false;
    o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o,
                          "{\"ok\":true,\"path\":\"%s\",\"files\":[", full);
    for (int i = 0; i < n && o < WEB_PAGE_MAX - 200; ++i) {
        if (web_file_hidden(list[i].name)) {
            continue;
        }
        o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o,
                              "%s{\"name\":\"%s\",\"dir\":%s,\"size\":%u}",
                              listed ? "," : "", list[i].name,
                              list[i].dir ? "true" : "false",
                              (unsigned)list[i].size);
        listed = true;
    }
    o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o, "]}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, o);
}

/* 업로드: 본문을 받는 대로 LittleFS 에 스트리밍한다. */
static esp_err_t http_files_upload_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char full[176];
    if (!files_query_path(req, full, sizeof(full))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    if (req->content_len <= 0 || req->content_len > 256 * 1024) {
        httpd_resp_set_status(req, "413 Payload Too Large");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"size\"}");
    }
    FILE *f = fopen(full, "wb");
    if (!f) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"open\"}");
    }
    char buf[1024];
    int left = req->content_len;
    bool ok = true;
    /* 소켓 타임아웃은 유한하게만 재시도한다: 예전처럼 continue 하면
       httpd 단일 태스크가 이 요청에 붙잡혀 다른 응답이 멈춘다. */
    int timeouts = 0;
    const int max_timeouts = 3;
    const uint32_t deadline = now_ms() + 60000u;
    while (left > 0) {
        int want = left > (int)sizeof(buf) ? (int)sizeof(buf) : left;
        int got = httpd_req_recv(req, buf, want);
        if (got <= 0) {
            if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= max_timeouts &&
                (int32_t)(now_ms() - deadline) < 0) {
                continue;
            }
            ok = false;
            break;
        }
        timeouts = 0;
        if (fwrite(buf, 1, (size_t)got, f) != (size_t)got) {
            ok = false;
            break;
        }
        left -= got;
    }
    fclose(f);
    if (!ok) {
        remove(full);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"write\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t http_files_download_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char full[176];
    if (!files_query_path(req, full, sizeof(full))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "path");
    }
    if (web_file_hidden(full)) {
        /* 평문 SSID/비밀번호가 담긴 wifi.txt 는 목록에도 내려받기에도 내보내지 않는다 */
        httpd_resp_send_404(req);
        return ESP_OK;
    }
    FILE *f = fopen(full, "rb");
    if (!f) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "not found");
    }
    const char *base = strrchr(full, '/');
    base = base ? base + 1 : full;
    httpd_resp_set_type(req, ctype_of(base));
    char disp[220];
    snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", base);
    httpd_resp_set_hdr(req, "Content-Disposition", disp);
    char buf[1024];
    size_t n = 0;
    esp_err_t err = ESP_OK;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        err = httpd_resp_send_chunk(req, buf, n);
        if (err != ESP_OK) {
            break;
        }
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return err;
}

static esp_err_t http_files_delete_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char full[176];
    char rel[160];
    if (!files_query_path(req, full, sizeof(full))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    snprintf(rel, sizeof(rel), "%s", full[6] ? full + 6 : "");
    if (rel[0] == '\0' || !flashfs_remove(rel)) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"remove\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* 새 단일 페이지 웹 UI */
esp_err_t http_home_handler(httpd_req_t *req)
{
    if (!s_setup_done) {
        httpd_resp_set_status(req, "303 See Other");
        httpd_resp_set_hdr(req, "Location", "/setup");
        return httpd_resp_send(req, "", 0);
    }
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    /* 업로드한 /flash/web/index.html 이 있으면 기본 페이지 대신 서빙 */
    if (flashfs_ready() && flashfs_size("web/index.html") >= 0) {
        if (serve_flash_file(req, "web/index.html",
                             "text/html; charset=utf-8") == ESP_OK) {
            return ESP_OK;
        }
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, WEB_UI_HTML, sizeof(WEB_UI_HTML) - 1);
}

/* ------------------------------------------------------ 애드온 API ----- */

/* /flash/addons 에 넣을 수 있는 파일명인지 검사 */
static bool addon_name_ok(const char *name)
{
    size_t n = name ? strlen(name) : 0;
    if (n < 5 || n > 63) {
        return false;
    }
    if (strcasecmp(name + n - 4, ".lua") != 0) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        char c = name[i];
        if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.')) {
            return false;
        }
    }
    return strstr(name, "..") == NULL;
}

/* "x.lua" 또는 "addons/x.lua" → "addons/x.lua" */
static bool addon_rel_from_query(httpd_req_t *req, char *rel, size_t n)
{
    char q[128];
    char file[80] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "file", file, sizeof(file)) != ESP_OK) {
        return false;
    }
    const char *base = strrchr(file, '/');
    base = base ? base + 1 : file;
    if (!addon_name_ok(base)) {
        return false;
    }
    snprintf(rel, n, "addons/%s", base);
    return true;
}

static esp_err_t http_addons_list_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    addon_info_t list[ADDON_MAX];
    int n = addons_scan(list, ADDON_MAX);
    size_t o = 0;
    o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o,
                          "{\"ok\":true,\"running\":%d,\"addons\":[",
                          addons_bg_running());
    for (int i = 0; i < n && o < WEB_PAGE_MAX - 220; ++i) {
        char rel[64];
        snprintf(rel, sizeof(rel), "addons/%s", list[i].file);
        char nm[96];
        json_escape(nm, sizeof(nm), list[i].name);
        o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o,
                              "%s{\"file\":\"%s\",\"name\":\"%s\",\"bg\":%s,"
                              "\"on\":%s,\"trusted\":%s}",
                              i ? "," : "", list[i].file, nm,
                              list[i].type ? "true" : "false",
                              addons_enabled(rel) ? "true" : "false",
                              list[i].trusted ? "true" : "false");
    }
    o += (size_t)snprintf(page + o, WEB_PAGE_MAX - o, "]}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, page, o);
}

static esp_err_t http_addons_upload_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char q[128];
    char name[80] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        httpd_query_key_value(q, "name", name, sizeof(name));
    }
    if (!addon_name_ok(name)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"name .lua\"}");
    }
    if (req->content_len <= 0 || req->content_len > ADDON_SCRIPT_MAX) {
        httpd_resp_set_status(req, "413 Payload Too Large");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"size\"}");
    }
    flashfs_mkdir("addons");
    char rel[96];
    char full[176];
    snprintf(rel, sizeof(rel), "addons/%s", name);
    if (!flashfs_path(rel, full, sizeof(full))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    FILE *f = fopen(full, "wb");
    if (!f) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"open\"}");
    }
    char buf[1024];
    int left = req->content_len;
    bool ok = true;
    int timeouts = 0;
    const int max_timeouts = 3;
    const uint32_t deadline = now_ms() + 60000u;
    while (left > 0) {
        int want = left > (int)sizeof(buf) ? (int)sizeof(buf) : left;
        int got = httpd_req_recv(req, buf, want);
        if (got <= 0) {
            if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= max_timeouts &&
                (int32_t)(now_ms() - deadline) < 0) {
                continue;
            }
            ok = false;
            break;
        }
        timeouts = 0;
        if (fwrite(buf, 1, (size_t)got, f) != (size_t)got) {
            ok = false;
            break;
        }
        left -= got;
    }
    fclose(f);
    if (!ok) {
        remove(full);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"write\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t http_addons_toggle_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char rel[96];
    if (!addon_rel_from_query(req, rel, sizeof(rel))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"file\"}");
    }
    char q[128];
    char vol[8] = "";
    bool on = false;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "on", vol, sizeof(vol)) == ESP_OK) {
        on = vol[0] == '1' || vol[0] == 't';
    }
    addons_set_enabled(rel, on);
    addons_bg_tick(now_ms() + 5000);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t http_addons_delete_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char rel[96];
    if (!addon_rel_from_query(req, rel, sizeof(rel)) || !flashfs_remove(rel)) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"remove\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t http_addons_run_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char rel[96];
    if (!addon_rel_from_query(req, rel, sizeof(rel))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"file\"}");
    }
    bool ok = ui_req_push(UI_REQ_RUN_ADDON, 0, rel);
    httpd_resp_set_type(req, "application/json");
    if (!ok) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"busy\"}");
    }
    return httpd_resp_sendstr(req, "{\"ok\":true,\"queued\":true}");
}

/* ---------------------------------------------- 파일 탐색기 API ----- */

static bool fs_qkey(httpd_req_t *req, const char *key, char *out, size_t n)
{
    char q[512];
    char v[220];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) {
        return false;
    }
    if (httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK) {
        return false;
    }
    url_decode(v);
    snprintf(out, n, "%s", v);
    return out[0] != '\0';
}

static bool fs_copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    if (!in) {
        return false;
    }
    FILE *out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    char buf[1024];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    fclose(in);
    fclose(out);
    if (!ok) {
        remove(dst);
    }
    return ok;
}

static bool fs_copy_rec(const char *src, const char *dst, int depth)
{
    if (depth > 4) {
        return false;
    }
    struct stat st;
    if (stat(src, &st) != 0) {
        return false;
    }
    if (!S_ISDIR(st.st_mode)) {
        return fs_copy_file(src, dst);
    }
    mkdir(dst, 0777);
    DIR *d = opendir(src);
    if (!d) {
        return false;
    }
    struct dirent *e;
    bool ok = true;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) {
            continue;
        }
        char s2[176];
        char d2[176];
        if (snprintf(s2, sizeof(s2), "%s/%s", src, e->d_name) >= (int)sizeof(s2) ||
            snprintf(d2, sizeof(d2), "%s/%s", dst, e->d_name) >= (int)sizeof(d2)) {
            ok = false;
            continue;
        }
        if (!fs_copy_rec(s2, d2, depth + 1)) {
            ok = false;
        }
    }
    closedir(d);
    return ok;
}

/* src/dst 는 /flash 기준. dst 는 대상 폴더. */
static esp_err_t http_files_copy_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char s[220], d[220];
    if (!fs_qkey(req, "src", s, sizeof(s)) || !fs_qkey(req, "dst", d, sizeof(d))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"src/dst\"}");
    }
    char fs[176], fd[176];
    if (!flashfs_path(s, fs, sizeof(fs)) || !flashfs_path(d, fd, sizeof(fd))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    const char *base = strrchr(fs, '/');
    base = base ? base + 1 : fs;
    char target[176];
    if (snprintf(target, sizeof(target), "%s%s%s", fd, fd[0] ? "/" : "", base) >=
        (int)sizeof(target)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"long\"}");
    }
    size_t fl = strlen(fs);
    if (strncmp(target, fs, fl) == 0 && target[fl] == '/') {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"self\"}");
    }
    bool ok = fs_copy_rec(fs, target, 0);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" :
                                    "{\"ok\":false,\"error\":\"copy\"}");
}

static esp_err_t http_files_move_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char s[220], d[220];
    if (!fs_qkey(req, "src", s, sizeof(s)) || !fs_qkey(req, "dst", d, sizeof(d))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"src/dst\"}");
    }
    char fs[176], fd[176];
    if (!flashfs_path(s, fs, sizeof(fs)) || !flashfs_path(d, fd, sizeof(fd))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    const char *base = strrchr(fs, '/');
    base = base ? base + 1 : fs;
    char target[176];
    if (snprintf(target, sizeof(target), "%s%s%s", fd, fd[0] ? "/" : "", base) >=
        (int)sizeof(target)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"long\"}");
    }
    bool ok = flashfs_rename(fs, target);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" :
                                    "{\"ok\":false,\"error\":\"move\"}");
}

static esp_err_t http_files_mkdir_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char p[220];
    if (!fs_qkey(req, "path", p, sizeof(p))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    char fp[176];
    if (!flashfs_path(p, fp, sizeof(fp)) || fp[0] == '\0') {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"path\"}");
    }
    bool ok = flashfs_mkdir(fp);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"ok\":true}" :
                                    "{\"ok\":false,\"error\":\"mkdir\"}");
}

/* /flash/web/ 정적 파일: 업로드한 UI 로 기본 페이지를 대체한다. */
static esp_err_t http_flashweb_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    char rel[160];
    snprintf(rel, sizeof(rel), "web%s", req->uri + 4);
    char full[176];
    if (!flashfs_path(rel, full, sizeof(full))) {
        httpd_resp_send_404(req);
        return ESP_OK;
    }
    if (flashfs_size(rel) < 0) {
        httpd_resp_send_404(req);
        return ESP_OK;
    }
    FILE *f = fopen(full, "rb");
    if (!f) {
        httpd_resp_send_404(req);
        return ESP_OK;
    }
    const char *base = strrchr(full, '/');
    httpd_resp_set_type(req, ctype_of(base ? base + 1 : full));
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char buf[1024];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            break;
        }
    }
    fclose(f);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* /files — 업로드·목록·내려받기·삭제 (LittleFS /flash) */
static esp_err_t http_files_page_handler(httpd_req_t *req)
{
    if (!web_authorized(req)) {
        return web_require_auth(req);
    }
    static const char body[] =
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Files - Mini Radio</title><style>"
        "body{font-family:system-ui,-apple-system,sans-serif;margin:0;"
        "background:#eef1f7;color:#111}"
        ".wrap{max-width:640px;margin:0 auto;padding:16px}"
        "h1{font-size:20px;margin:8px 0 16px}"
        ".card{background:#fff;border-radius:14px;padding:14px;margin-bottom:12px;"
        "box-shadow:0 1px 3px rgba(0,0,0,.08)}"
        "table{width:100%;border-collapse:collapse;font-size:14px}"
        "td{padding:7px 4px;border-bottom:1px solid #eee}"
        "td.s{color:#888;text-align:right;white-space:nowrap}"
        "a.btn,button{border:0;border-radius:9px;padding:7px 12px;font-size:13px;"
        "background:#0a84ff;color:#fff;text-decoration:none;cursor:pointer}"
        "button.del{background:#ff453a}"
        "input[type=file]{font-size:13px}"
        ".msg{font-size:13px;color:#555;margin-top:8px}"
        ".nav{display:flex;gap:8px;margin-bottom:14px;font-size:13px}"
        ".nav a{color:#0a84ff;text-decoration:none}"
        "</style></head><body><div class='wrap'>"
        "<div class='nav'><a href='/'>Hub</a><a href='/radio'>Radio</a>"
        "<a href='/presets'>Presets</a><a href='/settings'>Settings</a>"
        "<a href='/info'>Info</a></div>"
        "<h1>Files <small style='font-size:12px;color:#888'>/flash</small></h1>"
        "<div class='card'><div id='up'>Upload</div>"
        "<input type='file' id='f'><button onclick='up()'>Upload</button>"
        "<div class='msg' id='m'></div></div>"
        "<div class='card'><div id='cur'>/flash</div><table id='t'></table></div>"
        "<script>const P=new URLSearchParams(location.search);"
        "let cur=P.get('path')||'/flash';"
        "async function load(){const r=await fetch('/api/files?path='+"
        "encodeURIComponent(cur));const j=await r.json();"
        "document.getElementById('cur').textContent=j.path;const t="
        "document.getElementById('t');t.innerHTML='';"
        "if(cur!=='/flash'){const tr=document.createElement('tr');"
        "tr.innerHTML='<td><a href=\"?path='+encodeURIComponent(cur.replace("
        "/\\/[^\\/]+$/,''))+'\">..</a></td><td></td><td></td>';t.append(tr);}"
        "(j.files||[]).forEach(f=>{const tr=document.createElement('tr');"
        "const q=encodeURIComponent(j.path.replace(/\\/$/,'')+'/'+f.name);"
        "if(f.dir){tr.innerHTML='<td><a href=\"?path='+q+'\">'+f.name+'/</a></td>'"
        "+'<td class=s></td><td></td>';}else{"
        "tr.innerHTML='<td>'+f.name+'</td><td class=s>'+(f.size)+' B</td>'"
        "+'<td style=\"text-align:right\"><a class=btn href=\"/api/files/download"
        "?path='+q+'\">Get</a> <button class=del onclick=\"del(\\''+q+'\\')\">"
        "Del</button></td>';}t.append(tr);});}"
        "async function up(){const f=document.getElementById('f').files[0];"
        "if(!f)return;const m=document.getElementById('m');m.textContent="
        "'uploading...';const dir=cur.endsWith('/')?cur:cur+'/';"
        "const r=await fetch('/api/files/upload?path='+encodeURIComponent(dir+"
        "f.name),{method:'POST',body:f});m.textContent=r.ok?'done':'failed';"
        "load();}"
        "async function del(q){if(!confirm('Delete?'))return;"
        "await fetch('/api/files?path='+q,{method:'DELETE'});load();}"
        "load();</script></div></body></html>";
    char *out = (char *)malloc(sizeof(body) + 64);
    if (!out) {
        return httpd_resp_send_500(req);
    }
    int n = snprintf(out, sizeof(body) + 64, "%s", body);
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, out, n);
    free(out);
    return err;
}

void http_start(void)
{
    if (s_http) {
        return;
    }
    if (!s_web_q) {
        s_web_q = xQueueCreate(8, sizeof(web_cmd_t));
    }
    web_auth_init();
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.stack_size = 12288;
    cfg.max_uri_handlers = 96;
    if (httpd_start(&s_http, &cfg) != ESP_OK) {
        s_http = NULL;
        return;
    }
    httpd_uri_t root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = http_root_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t app_ui = {
        .uri = "/app",
        .method = HTTP_GET,
        .handler = http_home_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t addons_list = {
        .uri = "/api/addons",
        .method = HTTP_GET,
        .handler = http_addons_list_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t addons_upload = {
        .uri = "/api/addons/upload",
        .method = HTTP_POST,
        .handler = http_addons_upload_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t addons_toggle = {
        .uri = "/api/addons/toggle",
        .method = HTTP_POST,
        .handler = http_addons_toggle_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t addons_delete = {
        .uri = "/api/addons/delete",
        .method = HTTP_POST,
        .handler = http_addons_delete_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t addons_run = {
        .uri = "/api/addons/run",
        .method = HTTP_POST,
        .handler = http_addons_run_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t fs_copy = {
        .uri = "/api/files/copy",
        .method = HTTP_POST,
        .handler = http_files_copy_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t fs_move = {
        .uri = "/api/files/move",
        .method = HTTP_POST,
        .handler = http_files_move_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t fs_mkdir = {
        .uri = "/api/files/mkdir",
        .method = HTTP_POST,
        .handler = http_files_mkdir_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t docs = {
        .uri = "/docs",
        .method = HTTP_GET,
        .handler = http_docs_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t radio = {
        .uri = "/radio",
        .method = HTTP_GET,
        .handler = http_radio_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t status = {
        .uri = "/api/status",
        .method = HTTP_GET,
        .handler = http_status_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t cmd = {
        .uri = "/api/cmd",
        .method = HTTP_GET,
        .handler = http_cmd_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t wifi_api = {
        .uri = "/api/wifi",
        .method = HTTP_GET,
        .handler = http_wifi_api_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t adc_api = {
        .uri = "/api/adc",
        .method = HTTP_GET,
        .handler = http_adc_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t pcm_api = {
        .uri = "/api/stream",
        .method = HTTP_GET,
        .handler = http_pcm_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t listen_page = {
        .uri = "/listen",
        .method = HTTP_GET,
        .handler = http_listen_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t info = {
        .uri = "/info",
        .method = HTTP_GET,
        .handler = http_info_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t presets = {
        .uri = "/presets",
        .method = HTTP_GET,
        .handler = http_presets_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t presets_post = {
        .uri = "/presets",
        .method = HTTP_POST,
        .handler = http_presets_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t wifi = {
        .uri = "/wifi",
        .method = HTTP_GET,
        .handler = http_wifi_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t settings = {
        .uri = "/settings",
        .method = HTTP_GET,
        .handler = http_settings_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t webauth = {
        .uri = "/api/webauth",
        .method = HTTP_POST,
        .handler = http_webauth_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t shot = {
        .uri = "/api/screenshot",
        .method = HTTP_GET,
        .handler = http_screenshot_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t setup = {
        .uri = "/setup",
        .method = HTTP_GET,
        .handler = http_setup_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t setup_api = {
        .uri = "/api/setup",
        .method = HTTP_POST,
        .handler = http_setup_api_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t licenses = {
        .uri = "/licenses",
        .method = HTTP_GET,
        .handler = http_licenses_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t files_page = {
        .uri = "/files",
        .method = HTTP_GET,
        .handler = http_files_page_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t files_api = {
        .uri = "/api/files",
        .method = HTTP_GET,
        .handler = http_files_api_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t files_up = {
        .uri = "/api/files/upload",
        .method = HTTP_POST,
        .handler = http_files_upload_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t files_dl = {
        .uri = "/api/files/download",
        .method = HTTP_GET,
        .handler = http_files_download_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t files_del = {
        .uri = "/api/files",
        .method = HTTP_DELETE,
        .handler = http_files_delete_handler,
        .user_ctx = NULL,
    };
    httpd_uri_t flashweb = {
        .uri = "/web/*",
        .method = HTTP_GET,
        .handler = http_flashweb_handler,
        .user_ctx = NULL,
    };
    httpd_register_uri_handler(s_http, &webauth);
    httpd_register_uri_handler(s_http, &shot);
    httpd_register_uri_handler(s_http, &setup);
    httpd_register_uri_handler(s_http, &setup_api);
    httpd_register_uri_handler(s_http, &licenses);
    httpd_register_uri_handler(s_http, &files_page);
    httpd_register_uri_handler(s_http, &files_api);
    httpd_register_uri_handler(s_http, &files_up);
    httpd_register_uri_handler(s_http, &files_dl);
    httpd_register_uri_handler(s_http, &files_del);
    httpd_register_uri_handler(s_http, &flashweb);
    httpd_register_uri_handler(s_http, &root);
    httpd_register_uri_handler(s_http, &app_ui);
    httpd_register_uri_handler(s_http, &addons_list);
    httpd_register_uri_handler(s_http, &addons_upload);
    httpd_register_uri_handler(s_http, &addons_toggle);
    httpd_register_uri_handler(s_http, &addons_delete);
    httpd_register_uri_handler(s_http, &addons_run);
    httpd_register_uri_handler(s_http, &fs_copy);
    httpd_register_uri_handler(s_http, &fs_move);
    httpd_register_uri_handler(s_http, &fs_mkdir);
    httpd_register_uri_handler(s_http, &docs);
    httpd_register_uri_handler(s_http, &radio);
    httpd_register_uri_handler(s_http, &status);
    httpd_register_uri_handler(s_http, &cmd);
    httpd_register_uri_handler(s_http, &wifi_api);
    httpd_register_uri_handler(s_http, &adc_api);
    httpd_register_uri_handler(s_http, &pcm_api);
    httpd_register_uri_handler(s_http, &listen_page);
    httpd_register_uri_handler(s_http, &info);
    httpd_register_uri_handler(s_http, &presets);
    httpd_register_uri_handler(s_http, &presets_post);
    httpd_register_uri_handler(s_http, &wifi);
    httpd_register_uri_handler(s_http, &settings);
    ui_web_register(s_http);
}

void http_stop(void)
{
    if (s_http) {
        httpd_stop(s_http);
        s_http = NULL;
    }
}

