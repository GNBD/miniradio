# miniradio v2 — prebuilt

ESP-IDF **v5.5.2**, target **ESP32-S3 (N16R8, 16 MB)**, flash **qio / 80 MHz**.

| 파일 | 크기 | SHA-256 |
|---|---|---|
| `miniradio-v2-merged.bin` | 1,163,984 B | `58b3b6c938b12496004ffe74f0a913cba7ceb8d8ae85a3c84797ba30709eb58b` |
| `miniradio-v2.bin` | 1,098,448 B | `76826e8488b8280cf3beb75d7bf5bd433601a563ed5ed5af3b3a817385ab97f9` |
| `bootloader.bin` | 22,496 B | `4b064e2a5914f2b92c8c2af4f7ebacd72f561329202d415cdfbe5133906dd205` |
| `partition-table.bin` | 3,072 B | `bb12a669eac09125335f2674a8bf7050cfa6a9cef519ec4da01d690c3c1cf651` |

## 주소

| 주소 | 파일 | 설명 |
|---|---|---|
| `0x0` | `miniradio-v2-merged.bin` | bootloader + partition table + otadata + app0 를 합친 통합 이미지 |
| `0x0` | `bootloader.bin` | 부트로더만 |
| `0x8000` | `partition-table.bin` | 파티션 테이블 |
| `0xD000` | `build/ota_data_initial.bin` (저장소에는 없음) | OTA 데이터 초기값 (idf.py build 산출) |
| `0x10000` | `miniradio-v2.bin` | app0 (일상 업데이트용) |

## 굽기

통합 이미지 한 번에:

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash 0x0 miniradio-v2-merged.bin
```

앱만 갱신:

```sh
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash 0x10000 miniradio-v2.bin
```

- 콘솔: USB-C **USB-Serial/JTAG**, 115200.
- 첫 부팅에서 `littlefs`(0x610000, 9088 KB)가 자동 포맷됩니다.
- 설정은 `settings` NVS(0xEF0000)에 저장됩니다.
- eFuse / Secure Boot / Flash Encryption 설정은 포함되어 있지 않습니다.
