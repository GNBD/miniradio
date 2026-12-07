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
CSRCS += src/drv/ats_si4732.c
CSRCS += src/drv/ats_ssb_patch.c
CSRCS += src/drv/ats_input.c
CSRCS += src/drv/ats_lcd.c

APPDIR_MR = $(APPDIR)$(DELIM)miniradio

CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)include
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)ui
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)radio
CFLAGS += ${INCDIR_PREFIX}$(APPDIR_MR)$(DELIM)src$(DELIM)drv

include $(APPDIR)/Application.mk
