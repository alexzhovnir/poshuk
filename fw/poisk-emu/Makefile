# Poisk-1 emulator, host build (macOS / Linux).
#   make            core library, SDL2 frontend, headless runner, tests
#   make test       run all tests
#   make svcrom     reassemble sw/svc/svcrom.asm into core/svcrom.h (needs nasm;
#                   the generated header is committed)
CC      ?= cc
OPT     ?= -O2
CFLAGS  ?= $(OPT) -g -std=c99 -Wall -Wextra -Wno-unused-parameter -Icore
SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS   := $(shell sdl2-config --libs 2>/dev/null)
B := build

CORE_SRC := core/cpu8088.c core/machine.c core/devices.c core/video.c core/cards.c core/keymap.c core/svc.c core/agent.c
CORE_OBJ := $(CORE_SRC:core/%.c=$(B)/core/%.o)

all: $(B)/poisk $(B)/poisk-headless $(B)/test-cpu $(B)/test-devices $(B)/test-svc $(B)/test-mem

$(B)/core/%.o: core/%.c core/*.h | $(B)/core
	$(CC) $(CFLAGS) -c $< -o $@
$(B)/host/%.o: host/%.c core/*.h host/*.h | $(B)/host
	$(CC) $(CFLAGS) $(SDL_CFLAGS) $(SSH_CFLAGS) -c $< -o $@
$(B)/tests/%.o: tests/%.c core/*.h | $(B)/tests
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/libpoisk.a: $(CORE_OBJ)
	ar rcs $@ $^

HOST_OBJ := $(B)/host/hostcommon.o $(B)/host/svc_host.o $(B)/host/ssh_host.o
# SSH (INT E0h 2Ah) needs libssh; without it the emulator builds with no SSH
SSH_CFLAGS := $(shell pkg-config --exists libssh 2>/dev/null && echo -DHAVE_LIBSSH && pkg-config --cflags libssh)
NET_LIBS ?= -lcurl -lpthread $(shell pkg-config --libs libssh 2>/dev/null)

$(B)/poisk: $(B)/host/main_sdl.o $(HOST_OBJ) $(B)/libpoisk.a
	$(CC) $^ $(SDL_LIBS) $(NET_LIBS) -o $@
$(B)/poisk-headless: $(B)/host/main_headless.o $(HOST_OBJ) $(B)/libpoisk.a
	$(CC) $^ $(NET_LIBS) -o $@
$(B)/test-cpu: $(B)/tests/test_cpu.o $(B)/core/cpu8088.o
	$(CC) $^ -o $@
$(B)/test-devices: $(B)/tests/test_devices.o $(B)/libpoisk.a
	$(CC) $^ -o $@
$(B)/test-svc: $(B)/tests/test_svc.o $(B)/libpoisk.a
	$(CC) $^ -o $@
$(B)/test-mem: $(B)/tests/test_mem.o $(B)/libpoisk.a
	$(CC) $^ -o $@

$(B)/core $(B)/host $(B)/tests:
	mkdir -p $@

test: all
	$(B)/test-cpu
	$(B)/test-devices
	$(B)/test-svc
	$(B)/test-mem
	sh tests/run_boot.sh

clean:
	rm -rf $(B)

.PHONY: all test clean

# INT E0h services ROM -> core/svcrom.h (committed; only needed after editing the .asm)
SVCROM_ASM := ../../../poisk-1/sw/svc/svcrom.asm
svcrom: $(SVCROM_ASM) ../../../poisk-1/sw/inc/svc.inc | $(B)
	nasm -f bin -w+all -w-reloc-abs-word -I ../../../poisk-1/sw/inc/ $(SVCROM_ASM) -o $(B)/svcrom.bin
	python3 ../../../poisk-1/sw/tools/romsum.py $(B)/svcrom.bin
	python3 tools/bin2h.py $(B)/svcrom.bin core/svcrom.h svcrom_bin

$(B):
	mkdir -p $@

.PHONY: svcrom
