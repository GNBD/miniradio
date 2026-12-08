############################################################################
# apps/miniradio/Makefile
#
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 GNBD
############################################################################

include $(APPDIR)/Make.defs

PROGNAME  = miniradio
PRIORITY  = $(CONFIG_MINIRADIO_PRIORITY)
STACKSIZE = $(CONFIG_MINIRADIO_STACKSIZE)
MODULE    = $(CONFIG_MINIRADIO)

MAINSRC = miniradio_main.c

CSRCS  = src/ui/mr_gfx.c
CSRCS += src/ui/mr_theme.c
CSRCS += src/ui/mr_fonts.c
CSRCS += src/ui/mr_ui.c
CSRCS += src/ui/mr_draw.c
CSRCS += src/radio/mr_radio.c
CSRCS += src/radio/mr_store.c
CSRCS += src/radio/mr_control.c
CSRCS += src/fs/mr_fs.c
CSRCS += src/fs/mr_put.c
CSRCS += src/addon/mr_lua.c
CSRCS += src/addon/mr_addon.c
CSRCS += src/drv/ats_si4732.c
CSRCS += src/drv/ats_ssb_patch.c
CSRCS += src/drv/ats_input.c
CSRCS += src/drv/ats_lcd.c

# Lua 5.4.7 (MIT) — apps/miniradio/lua/ 에 소스를 그대로 넣어 둔다.
# lua.c/luac.c/onelua.c/ltests.c/linit.c/liolib.c/loslib.c/loadlib.c/ldblib.c 는
# 쓰지 않는다(라이브러리·os는 애드온에 열지 않는다).

LUA_SRCS  = lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump
LUA_SRCS += lfunc lgc llex lmathlib lmem lobject lopcodes lparser lstate
LUA_SRCS += lstring lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio

CSRCS += $(addprefix lua/,$(addsuffix .c,$(LUA_SRCS)))

APPDIR_MR = $(APPDIR)$(DELIM)miniradio

CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)include
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)ui
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)radio
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)drv
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)fs
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)addon
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)lua

include $(APPDIR)/Application.mk
