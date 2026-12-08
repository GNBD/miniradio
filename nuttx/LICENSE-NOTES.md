# 라이선스 메모

- `apps/miniradio/src/**`, `boards/xtensa/esp32s3/ats-mini/**`, `tools/**`
  — MIT (저장소 루트 LICENSE와 동일). Copyright (c) 2026 GNBD.
- `apps/miniradio/src/drv/ats_ssb_patch.c`
  — PU2CLR SI4735 Arduino Library(MIT)의 `src/patch_init.h`에서 온 SSB 패치
  데이터. 패치 원본은 Silicon Labs AN332. 파일 머리말 참고.
- `apps/miniradio/src/ui/mr_fonts.c`
  — Liberation Sans 글리프를 4bpp 비트맵으로 구운 것. Liberation 글꼴은
  SIL Open Font License 1.1이며, 비트맵 임베드도 같은 조건을 따른다.
- `apps/miniradio/lua/**`
  — Lua 5.4.7 원본 소스(`lua/lua` 저장소 v5.4.7)에서 다음 파일만 그대로 넣었다:
  `lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc lgc llex
  lmathlib lmem lobject lopcodes lparser lstate lstring lstrlib ltable ltablib
  ltm lundump lutf8lib lvm lzio` 와 헤더. **수정하지 않았다.**
  Lua is licensed under the terms of the MIT license (Copyright © 1994–2024
  Lua.org, PUC-Rio). `lua.c`·`luac.c`·`onelua.c`·`ltests.c`·`linit.c`·
  `liolib.c`·`loslib.c`·`loadlib.c`·`ldblib.c` 는 빌드하지 않는다
  (애드온에 OS·파일 시스템 라이브러리를 열지 않기 위해서).
- `nuttx/`, `nuttx-apps/`는 저장소에 포함하지 않고 빌드 스크립트가 받는다
  (Apache-2.0).
