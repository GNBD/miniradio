# 라이선스 메모

- `apps/miniradio/src/**`, `boards/xtensa/esp32s3/ats-mini/**`, `tools/**`
  — MIT (저장소 루트 LICENSE와 동일). Copyright (c) 2026 GNBD.
- `apps/miniradio/src/drv/ats_ssb_patch.c`
  — PU2CLR SI4735 Arduino Library(MIT)의 `src/patch_init.h`에서 온 SSB 패치
  데이터. 패치 원본은 Silicon Labs AN332. 파일 머리말 참고.
- `apps/miniradio/src/ui/mr_fonts.c`
  — Liberation Sans 글리프를 4bpp 비트맵으로 구운 것. Liberation 글꼴은
  SIL Open Font License 1.1이며, 비트맵 임베드도 같은 조건을 따른다.
- `nuttx/`, `nuttx-apps/`는 저장소에 포함하지 않고 빌드 스크립트가 받는다
  (Apache-2.0).
