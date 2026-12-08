# Host-side build of everything that does not need QNX: the unit tests of the pure C
# core, the reference simulation and the library the Python evaluation loads.
# Uses the host compiler, not qcc.
CC      ?= gcc
CFLAGS  ?= -std=c11 -O2 -g -Wall -Wextra -Werror
BUILD   := build
CORE_SRC := $(wildcard ../core/*.c)
CORE_HDR := $(wildcard ../core/*.h)

.PHONY: all test refsim lib clean
all: test refsim lib

test: $(BUILD)/test_core $(BUILD)/test_lockfree
	$(BUILD)/test_core
	$(BUILD)/test_lockfree

refsim: $(BUILD)/refsim

lib: $(BUILD)/libplatoon.so

$(BUILD)/test_core: test_core.c $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ test_core.c $(CORE_SRC) -lm

$(BUILD)/test_lockfree: test_lockfree.c ../qnx/common/lockfree.h | $(BUILD)
	$(CC) $(CFLAGS) -pthread -o $@ test_lockfree.c

$(BUILD)/refsim: ../sim/refsim.c $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ ../sim/refsim.c $(CORE_SRC) -lm

# the core as a shared library: host/platoon loads it with ctypes (safe distance,
# predictor features, MLP output) so the evaluation uses the same code
$(BUILD)/libplatoon.so: $(CORE_SRC) $(CORE_HDR) | $(BUILD)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $(CORE_SRC) -lm

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
