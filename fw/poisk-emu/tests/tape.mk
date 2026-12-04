# Real-time tests against the 1991 ROM: cassette load through the F1 menu
# (synthetic tape + a real WAV), BEL beep pitch, timer tick, autorepeat.
#   make -f tests/tape.mk          build build/test-tape
#   make -f tests/tape.mk run      run it (POISK_TAPE=file.wav to pick a tape)
CC     ?= cc
OPT    ?= -O2
CFLAGS ?= $(OPT) -g -std=c99 -Wall -Wextra -Wno-unused-parameter -Icore -Ihost
B := build

$(B)/test-tape: tests/test_tape.c host/hostcommon.c host/hostcommon.h core/*.h lib
	@mkdir -p $(B)
	$(CC) $(CFLAGS) tests/test_tape.c host/hostcommon.c $(B)/libpoisk.a -o $@

lib:
	$(MAKE) -f Makefile $(B)/libpoisk.a

run: $(B)/test-tape
	$(B)/test-tape

.PHONY: lib run
