# SPDX-License-Identifier: CC0-1.0
# minimp3 (https://github.com/lieff/minimp3) — public domain MP3 decoder
idf_component_register(SRCS "minimp3.c" INCLUDE_DIRS ".")
target_compile_options(${COMPONENT_LIB} PRIVATE -w)
