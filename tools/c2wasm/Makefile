CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra
TARGET   = c2wasm

BUILDNUM_FILE = buildnum.txt
BUILDNUM = $(shell cat $(BUILDNUM_FILE) 2>/dev/null || echo 0)
NEXT_BUILDNUM = $(shell echo $$(($(BUILDNUM) + 1)))

SRCS = main.c lexer.c preproc.c type.c type_ops.c expr.c stmt.c assemble.c buf.c imports.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

# Every build takes the next build number (as the firmware's does). Only
# main.c uses it, and it is recompiled each time, so the number the binary
# prints is the one in buildnum.txt. (The phony prerequisite used to be on
# the link: the file advanced on every make while the objects kept the
# number they were compiled with.)
$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) -lm
	@echo $(NEXT_BUILDNUM) > $(BUILDNUM_FILE)

main.o: main.c c2wasm.h c2wasm_platform.h .buildnum
	$(CC) $(CFLAGS) -DBUILD_NUMBER=$(NEXT_BUILDNUM) -c -o $@ $<

%.o: %.c c2wasm.h c2wasm_platform.h
	$(CC) $(CFLAGS) -c -o $@ $<

# The compiler as the firmware builds it (C2WASM_EMBEDDED: one translation
# unit, the device's table sizes and limits), as a desktop program, with
# the sanitizers on. See test/emb/emb_driver.c.
EMB_CFLAGS ?= -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-function
c2wasm-emb: test/emb/emb_driver.c $(SRCS) c2wasm_all.c c2wasm_platform.c c2wasm.h c2wasm_platform.h
	$(CC) $(EMB_CFLAGS) -I. -I../../firmware/src/wasm -o $@ test/emb/emb_driver.c -lm

.buildnum:
.PHONY: all clean test test-runtime test-host test-sim test-emb diff verify .buildnum

test: $(TARGET)
	@test/run_tests.sh

# The firmware configuration: every test program must compile to the same
# module as the standalone build (or stop at a stated device limit), and
# each device limit is tested at and just past its value.
test-emb: $(TARGET) c2wasm-emb
	@test/run_emb.sh

# Execution-based tests: run every test program and compare what it prints
# with its `// EXPECTED:` block, under node with JavaScript imports that
# reproduce the firmware's (printf formatter, allocator, files, math).
test-runtime: $(TARGET)
	@command -v node >/dev/null 2>&1 || { echo "node required for test-runtime"; exit 1; }
	@node test/run_runtime.js

# The same tests on the REAL host code: tools/fwhost is the firmware's own
# wasm3 fork, run sequence and imports, compiled for this machine with
# sanitizers, in both memory configurations (plain RAM = Heltec board, PSRAM
# split = ConeZ board). Needs node and a C++ compiler.
test-host: $(TARGET)
	@command -v node >/dev/null 2>&1 || { echo "node required for test-host"; exit 1; }
	@$(MAKE) --no-print-directory -C ../fwhost
	@node test/run_runtime.js --host ../fwhost/fwhost-dram
	@node test/run_runtime.js --host ../fwhost/fwhost-psram

# ...and on the simulator's host code (its headless runner, built with the
# simulator: make -C ../../simulator/conez/build conez-wasm-run).
SIM_RUN ?= ../../simulator/conez/build/conez-wasm-run
test-sim: $(TARGET)
	@command -v node >/dev/null 2>&1 || { echo "node required for test-sim"; exit 1; }
	@test -x $(SIM_RUN) || { echo "$(SIM_RUN) not built -- build the simulator first (see documentation/simulator.txt)"; exit 1; }
	@node test/run_runtime.js --host $(SIM_RUN)

# Differential oracle: compile each test with c2wasm AND clang, run both
# under the identical stub harness, diff. clang is an independent C
# implementation, so AGREE = real correctness corroboration and DIFFER =
# a real c2wasm codegen bug. The only check in the suite that isn't
# self-referential. Requires clang + node.
diff: $(TARGET)
	@command -v node >/dev/null 2>&1 || { echo "node required for diff"; exit 1; }
	@command -v clang >/dev/null 2>&1 || { echo "clang required for diff"; exit 1; }
	@node test/run_differential.js

# Every module against its snapshot in test/baseline (test/make_baseline.sh
# writes them): the test programs and the examples in ../wasm/examples.
# predefined_macros contains __DATE__ and __TIME__ and cannot match.
verify: $(TARGET)
	@fail=0; \
	for f in test/*.c ../wasm/examples/*.c; do \
		[ -f "$$f" ] || continue; \
		base=$$(basename "$$f" .c); \
		case "$$base" in reject_*) continue;; esac; \
		case "$$base" in predefined_macros) continue;; esac; \
		if echo "$$f" | grep -q "examples/"; then \
			out="/tmp/cw_verify_ex_$$base.wasm"; bl="test/baseline/ex_$$base.wasm"; \
		else \
			out="/tmp/cw_verify_$$base.wasm"; bl="test/baseline/$$base.wasm"; \
		fi; \
		./c2wasm "$$f" -o "$$out" >/dev/null 2>&1; \
		if cmp -s "$$out" "$$bl"; then \
			echo "  OK  $$base"; \
		else \
			echo "  FAIL $$base"; fail=1; \
		fi; \
		rm -f "$$out"; \
	done; \
	if [ $$fail -eq 1 ]; then echo "VERIFY FAILED"; exit 1; fi; \
	echo "All baselines match."

clean:
	rm -f $(TARGET) c2wasm-emb $(OBJS)
