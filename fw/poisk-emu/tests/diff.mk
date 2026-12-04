# Differential CPU tester: core/cpu8088.c against tiny386's i386 core.
#   make -f tests/diff.mk          build build/diff-cpu
#   make -f tests/diff.mk run      hand cases + 2M random instructions
#   make -f tests/diff.mk bench    host speed of the 8088 core
CC     ?= cc
OPT    ?= -O2
CFLAGS ?= $(OPT) -g -std=c99 -Wall -Wextra -Wno-unused-parameter -Icore
B := build
T386 := ../third_party/tiny386

$(B)/diff-cpu: $(B)/tests/diff_cpu.o $(B)/tests/diff_ref386.o $(B)/core/cpu8088.o
	$(CC) $^ -o $@

$(B)/tests/diff_cpu.o: tests/diff_cpu.c core/*.h | $(B)/tests
	$(CC) $(CFLAGS) -c $< -o $@
# tiny386 is third-party code: build it as-is, warnings off
$(B)/tests/diff_ref386.o: tests/diff_cpu.c $(T386)/i386.c $(T386)/i386.h | $(B)/tests
	$(CC) $(OPT) -std=gnu99 -w -DDIFF_REF_TU -c $< -o $@
$(B)/core/cpu8088.o: core/cpu8088.c core/*.h | $(B)/core
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/core $(B)/tests:
	mkdir -p $@

run: $(B)/diff-cpu
	$(B)/diff-cpu
bench: $(B)/diff-cpu
	$(B)/diff-cpu --bench

.PHONY: run bench
