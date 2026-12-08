# prebuilt — 바로 구울 수 있는 이미지

`nuttx.bin` — 이 저장소의 코드로 **실제로 링크까지 끝낸** ESP32-S3 이미지다.

| 항목 | 값 |
|---|---|
| 파일 | `nuttx.bin` (674,632 바이트) |
| SHA-256 | `b54bcbb490a3ce24dba67c0bedd03352607dbae5b0c1596bba74ed6b7feef4b8` |
| 대상 | ESP32-S3 N16R8 (ATS-Mini), 16 MB QIO |
| 부팅 | 플래시 `0x0` 직부팅 (ESP-IDF 부트로더 없음) |
| 커널 | Apache NuttX master (2026-12-08 시점) |
| 툴체인 | `xtensa-esp32s3-elf-gcc 16.2.0` |
| 보드 설정 | `boards/xtensa/esp32s3/ats-mini/configs/radio/defconfig` |

링커 메모리 사용:

```
ROM             674,636 B / 16,777,184 B  (4.0%)
irom0_0_seg     512,892 B / 16,777,184 B  (3.1%)
dram0_0_seg     198,008 B / 294,912 B     (67.1%)
drom0_0_seg     674,600 B / 16,777,184 B  (4.0%)
```

포함 확인된 심볼(발췌): `miniradio_main`, `mr_ui_tick`, `mr_draw_all`,
`mr_lua_app_start`, `mr_addon_launch`, `lua_newstate`, `setjmp`/`longjmp`,
`smart_initialize`(/flash), `mr_fs_mount`, `ats_lcd_flush`, `ats_input_poll`,
`ats_si_rds_status`, `ats_mini_backlight`, `esp32s3_i2cbus_initialize`,
`esp_adc_initialize`, `esp_ledc_init`, `esp_qeinitialize`(엔코더),
`esp32s3_spiflash_alloc_mtdpart`(설정 저장·/flash).

## 굽는 법

> ⚠️ `0x0`에 쓰면 지금의 ESP-IDF 부트로더와 파티션(DBFM 포함)이 사라집니다.
> 16 MB 전체를 먼저 백업하세요.

```bash
python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 read_flash 0 0x1000000 backup-16mb.bin
python3 -m esptool --chip esp32s3 -p /dev/ttyUSB0 write_flash \
        --flash_mode dio --flash_freq 40m --flash_size 16MB 0x0 nuttx.bin
```

## 이 이미지를 만든 방법

`tools/build.sh`와 같은 절차지만, 이 이미지를 만든 환경에는 호스트 C
컴파일러와 GNU make가 없어서 다음과 같이 대체했다.

1. GNU make 4.4.1을 `build.sh`(부트스트랩) + zig cc로 빌드
2. `boards/Kconfig` 패치, 보드/앱 복사 (build.sh와 동일)
3. 설정은 kconfiglib로 defconfig에서 펼쳐 `.config` 생성
   (`tools/build.sh`는 `kconfig-conf`로 같은 일을 한다)
4. `make -j2 HOSTCC=<zig cc>` → `nuttx`, `nuttx.bin`

그래서 **정식 재현 경로는 `tools/build.sh`** 이고, 이 파일은 "코드가 실제로
링크된다"는 증거이자 바로 구워 볼 수 있는 결과물이다. 설정을 손봤다면
직접 빌드한 이미지를 쓰는 편이 좋다.
