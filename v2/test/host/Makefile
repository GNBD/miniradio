# SPDX-License-Identifier: MIT
# Host build of the decoder chain and its loopback tests.
#
#   make -C v2/test/host
#   ./v2/test/host/run
CC      ?= cc
CFLAGS  ?= -O2 -g -std=c11 -Wall -Wextra -Wno-unused-parameter
CPPFLAGS = -D_GNU_SOURCE -DDSP_ENABLE_ENCODE -I../../main/dsp -I../../main/dsp/ft8lib \
           -I../../main/dsp/kissfft
LDLIBS   = -lm

DSP   = ../../main/dsp
FT8SRC = $(wildcard $(DSP)/ft8lib/*.c)
KISSSRC = $(wildcard $(DSP)/kissfft/*.c)
SRC    = $(wildcard $(DSP)/*.c) $(FT8SRC) $(KISSSRC) wav.c test_decoders.c
OBJ    = $(notdir $(SRC:.c=.o))

run: $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LDLIBS)

%.o: $(DSP)/%.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

%.o: $(DSP)/ft8lib/%.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

%.o: $(DSP)/kissfft/%.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) $(CPPFLAGS) -c $< -o $@

out:
	mkdir -p out

.PHONY: clean
clean:
	rm -f *.o run out/*.wav
