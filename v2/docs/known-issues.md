# 알려진 문제 / 안정화 체크리스트

상태: `[x]` 완료, `[ ]` 남음. 심각도 높음부터.

## 높음 (안정성 직결)
- [ ] **내부 RAM 병목** — WiFi+BEL 동시 구동 시 내부 RAM ~13KB, 최대 연속 블록 ~7.7KB.
      애드온/웹/디코더 태스크가 간헐 실패할 수 있음. PSRAM(8MB)은 여유.
      대책: 소비처별 예산표, 웹/디코더 스택/버퍼 재점검.
- [ ] **UI 빠른 갱신 깨짐** — RSSI/SNR/볼륨/밝기 빠른 변경 시 해당 부위 깨짐.
      조치: display_flush 의 픽셀단위 부분전송 최적화 제거(dirty 영역 전체 전송).
      확인 필요: 실기에서 잔상 사라졌는지.
- [ ] **디코더 실기 미검증** — 9모드 host 테스트만 존재. 실제 신호 수신/오디오 입력 검증 필요.
- [ ] **recovery 파티션 overflow** — 앱(0x22ae30) > recovery(0x1a0000). 복구 이미지에 안 들어감.

## 중간
- [ ] **데이터 경로 잘림** — web.c SSID[33]/pass[65] 로의 복사, flashfs 경로 등.
- [ ] **coredump 분석 절차** — `idf.py coredump-info -p COM7` 사용법/스크립트.
- [ ] **host 회귀 테스트** — PC 컴파일러 없음. gcc/zig 설치 후 `test/host` 실행.
- [ ] **태스크 스택 예산** — trace facility 로 low-stack 경고 관찰 후 조정.

## 낮음
- [ ] 대형 파일 분할(web.c 2963줄 등), 전역 상태 정리.
- [ ] 경고 80개 정리(대부분 표시용 truncation).
- [ ] 앱 버전/빌드번호 자동 갱신 + OTA 파일명 규칙(AGENTS.md).

## 완료
- [x] fit_text 무한루프(다국어 메뉴 멈춤/재부팅)
- [x] UTF-8 바이트 절단(한글 깨짐)
- [x] 그리기 소유권 경합(화면 깨짐)
- [x] UI_DX_ICON OOB/순서 불일치
- [x] 애니메이션 중 입력 깨짐
- [x] Wi-Fi 스캔/연결(BLE 내부 RAM 선점 → PSRAM 이동)
- [x] 언어팩 로더(out(k,v) 버그, 러시아어)
- [x] 애드온 E_MEM: task(스택 재시도)
- [x] 애드온 실행 즉시 재부팅(PSRAM 태스크 스택 → 내부 RAM 12 KB/10 KB, 스크립트 재읽기 제거)
- [x] 애드온 진입 전 BLE/Wi-Fi 정리 대기(50 ms)
- [x] Wi-Fi RX 버퍼 회귀 → 웹 UI 응답 시간 초과(AP/STA). sdkconfig 재생성으로
      2/8/BA 2/OOSEQ 0 이 되돌아간 것이 원인, 6/16/BA 6/OOSEQ 4 로 복구
- [x] httpd 스택 8 KB + recv/send 10 s, httpd_start 실패 로그 추가
- [x] 상단 `SAVE` 표시 복구(do_save() 직후 save_active = true + 상단 갱신)
- [x] 하단 `SM` 알약이 FM 에서 s_fm_softmute 를 쓰도록 수정
- [x] 크래시 오류 화면 + coredump + WDT panic
- [x] 힙/스택 계측(health 확장, low-stack 경고)
- [x] .bak 파일 제거
