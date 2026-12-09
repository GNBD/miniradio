# SPDX-License-Identifier: MIT
idf_component_register(SRCS "main.c" "menu.c" "input.c" "pages.c" "time.c" "wifi_ui.c" "lists.c" "keypad.c" "save.c" "webcmd.c" "setup.c" "ui/ui_core.c" "ui/ui_asset.c" "ui/ui_shell.c" "ui/ui_exlu.c" "ui/ui_exlu_app.c" "ui/ui_lua.c" "ui/ui_freq.c" "ui/ui_spectrum.c" "ui/ui_dx.c" "ui/ui_home.c" "ui/ui_list.c" "ui/ui_wifi.c" "ui/ui_misc.c" "app_state.c" "board_util.c" "decode.c" "eibi.c" "radio.c" "weather.c" "wifi.c" "web.c" "ui/ui_custom.c" "menu_data.c" "settings_data.c" "splash.c" "version.c" "mod_runtime.c" "ui/ui_runtime.c" "ui/ui_web.c" "ui/ui_editor_assets.c" "ble.c" "net_bridge.c" "flashfs.c" "console.c" "lang.c" "addons.c" "lua_mr.c" "ui/ui_files.c" "ui/ui_addons.c" "ui/ui_lang.c" "ui/ui_queue.c" "audio_stream.c"
                       "ui/ui_decode.c"
                       "dsp/dsp_util.c" "dsp/mode_text.c" "dsp/mode_psk31.c"                       "dsp/mode_ft8.c" "dsp/mode_js8.c" "dsp/mode_wspr.c"
                       "dsp/mode_olivia.c"
                       "dsp/ft8lib/constants.c" "dsp/ft8lib/crc.c"
                       "dsp/ft8lib/ldpc.c" "dsp/ft8lib/message.c"
                       "dsp/ft8lib/text.c" "dsp/ft8lib/decode.c"
                       "dsp/ft8lib/encode.c"
                       "dsp/kissfft/kiss_fft.c" "dsp/kissfft/kiss_fftr.c"
                       INCLUDE_DIRS "." "ui" "dsp" "dsp/ft8lib" "dsp/kissfft"
                       REQUIRES si4732 band display encoder audio storage
                                battery rds esp_adc
                                esp_driver_i2c esp_driver_gpio esp_system
                                esp_wifi esp_netif esp_event esp_pm
                                esp_http_server app_update
                                esp_http_client esp-tls littlefs mbedtls lua
                                 bt esp_driver_usb_serial_jtag espcoredump
                                 minimp3 esp_driver_i2s)

target_compile_options(__idf_main PRIVATE -Wno-error=format-truncation -Wno-error=format -Wno-error=unused-const-variable)
