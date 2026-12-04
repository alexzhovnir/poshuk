# flaOS on a Mac.  First time: ./fetch.sh
#   make        build      make run    open the window      make test   tests
LVGL := ../third_party/lvgl
EMU  := ../poisk-emu
NES  := ../third_party/retro-go/retro-core/components/nofrendo
ID   := ../third_party/retro-go/prboom-go/components/prboom
B    := build
CC   ?= cc
CFLAGS := -O2 -g -std=gnu11 -I. -Isrc -I$(LVGL) -I$(LVGL)/include -DLV_CONF_INCLUDE_SIMPLE -DRETRO_GO -idirafter $(NES) -idirafter $(EMU)/core -idirafter $(EMU)/host
WARN   := -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers
SDL_C  := -DFLA_SDL $(shell sdl2-config --cflags)
SSH_C  := $(shell pkg-config --exists libssh && echo -DHAVE_LIBSSH && pkg-config --cflags libssh)
NET_L  := -lcurl $(shell pkg-config --exists libssh && pkg-config --libs libssh)
CFLAGS += $(SSH_C)
SAN    := -fsanitize=undefined -fno-sanitize-recover=undefined
# AddressSanitizer hangs on macOS 26

LV  := $(shell find $(LVGL)/src -name '*.c') $(wildcard $(NES)/*.c $(NES)/*/*.c)
DOS := $(wildcard $(EMU)/core/*.c) $(addprefix $(EMU)/host/,hostcommon.c svc_host.c)
APP := $(filter-out src/board_%.c,$(wildcard src/*.c)) $(wildcard gen/*.c)
obj  = $(patsubst %.c,$(B)/$(1)/%.o,$(subst ../,,$(2)))

all: $(B)/flaos $(B)/doom
run: $(B)/flaos $(B)/doom card
	@mkdir -p $(B)/card/books && cp -n books/*.txt $(B)/card/books/ 2>/dev/null || true
	@mkdir -p $(B)/card/doom && cp -n $(ID)/data/doom1.wad $(B)/card/doom/Doom.wad 2>/dev/null || true
	$(B)/flaos

# Doom is a program of its own
$(B)/doom: $(patsubst $(ID)/%.c,$(B)/id/%.o,$(filter-out %/d_server.c %/m_menu.c %/d_client.c %/p_mobj.c,$(wildcard $(ID)/*.c))) $(patsubst doom/%.c,$(B)/id/fla-%.o,$(wildcard doom/*.c))
	@$(CC) $^ -lm -o $@
ID_C := -O2 -g -std=gnu11 -w -DHAVE_CONFIG_H -I$(ID) -include doom/pre.h
$(B)/id/%.o: $(ID)/%.c doom/pre.h
	@mkdir -p $(@D); $(CC) $(ID_C) -c $< -o $@
$(B)/id/fla-%.o: doom/%.c doom/pre.h doom/link.h src/duel.c src/duel.h src/board_lan.c
	@mkdir -p $(@D); $(CC) $(ID_C) -c $< -o $@

$(B)/flaos: $(call obj,mac,$(LV) $(DOS) $(APP) src/board_mac.c src/board_demo.c src/board_lan.c)
	@$(CC) $^ $(shell sdl2-config --libs) $(NET_L) -lm -o $@
$(B)/flaos-test: $(call obj,test,$(LV) $(DOS) $(APP) tests/board_test.c src/board_demo.c tests/lan_test.c)
	@$(CC) $(SAN) $^ $(NET_L) -lm -o $@
$(B)/test/tests/lan_test.o: src/board_lan.c
$(B)/test-shell: Makefile tests/test_shell.c src/shell.c src/shell.h
	$(CC) $(CFLAGS) $(WARN) $(SAN) tests/test_shell.c src/shell.c -o $@

$(B)/mac/third_party/%.o: ../third_party/%.c lv_conf.h
	@mkdir -p $(@D); $(CC) $(CFLAGS) $(SDL_C) -w -c $< -o $@
$(B)/test/third_party/%.o: ../third_party/%.c lv_conf.h
	@mkdir -p $(@D); $(CC) $(CFLAGS) -w -c $< -o $@
$(B)/mac/poisk-emu/%.o: $(EMU)/%.c $(wildcard $(EMU)/*/*.h) Makefile
	@mkdir -p $(@D); $(CC) $(CFLAGS) -w -c $< -o $@
$(B)/test/poisk-emu/%.o: $(EMU)/%.c $(wildcard $(EMU)/*/*.h) Makefile
	@mkdir -p $(@D); $(CC) $(CFLAGS) -w -c $< -o $@
$(B)/mac/%.o: %.c $(wildcard src/*.h) lv_conf.h Makefile
	@mkdir -p $(@D); $(CC) $(CFLAGS) $(WARN) $(SDL_C) -c $< -o $@
$(B)/test/%.o: %.c $(wildcard src/*.h) lv_conf.h Makefile
	@mkdir -p $(@D); $(CC) $(CFLAGS) $(WARN) $(SAN) -c $< -o $@

$(B)/test-notes: Makefile tests/test_notes.c src/store.c src/text.c src/store.h src/text.h
	@$(CC) $(CFLAGS) $(WARN) $(SAN) $(filter %.c,$^) -o $@

$(B)/test-eval: Makefile tests/test_eval.c src/eval.c src/eval.h
	@$(CC) $(CFLAGS) $(WARN) $(SAN) $(filter %.c,$^) -lm -o $@

$(B)/test-book: Makefile tests/test_book.c src/book.c src/text.c src/book.h
	@$(CC) $(CFLAGS) $(WARN) $(SAN) $(filter %.c,$^) -o $@

$(B)/test-term: Makefile tests/test_term.c src/term.c src/term.h
	@$(CC) $(CFLAGS) $(WARN) $(SAN) $(filter %.c,$^) -o $@

test: $(B)/doom $(B)/test-term $(B)/test-book $(B)/flaos-test $(B)/test-shell $(B)/test-notes $(B)/test-eval
	$(B)/test-term
	$(B)/test-eval
	$(B)/test-book
	$(B)/test-shell
	$(B)/test-notes
	sh tests/screens.sh

# Puts DOS on the card of the Mac, keeps the files that are already there
OLD  ?= ../../../poisk-1
DATA := $(OLD)/archive/refs/koshovyi_Poisk1/Data
P    := $(B)/card/poisk
card:
	@mkdir -p $(P)
	@[ -f $(P)/bios.bin ] || cp $(DATA)/poisk1_1991.BIN $(P)/bios.bin || true
	@[ -f $(P)/hdc.bin ] || cp "$(DATA)/hdd/HDD BIOS Version 1.7 Kovalenko 1992.BIN" $(P)/hdc.bin || true
# NC.INI remembers drive B:, which does not exist
	@[ -f $(P)/hdd.img ] || { cp $(OLD)/fw/poisk-emu/build/hdd_dos.img $(P)/hdd.img && \
	  MTOOLS_SKIP_CHECK=1 mdel -i $(P)/hdd.img@@8704 ::NC.INI && \
	  tools/dosdisk.sh $(P)/hdd.img $(OLD) >/dev/null; } || true

clean:
	rm -rf $(B)/mac $(B)/test $(B)/flaos*

.PHONY: all run card test clean
