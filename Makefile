CC ?= cc
CFLAGS ?= -O2 -g
WARN = -std=c17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow
# Probe the selected compiler, not its name (cc and gcc can both be Clang).
ifneq ($(shell $(CC) -dM -E -x c /dev/null | grep __clang__),)
FPFLAGS = -ffp-model=strict
else
FPFLAGS = -frounding-math
endif
COMPILE = $(CC) $(CPPFLAGS) -Iinclude $(CFLAGS) $(WARN) $(FPFLAGS)
LIB = build/libbiox.a
LDLIBS += -lm
SRC = src/base.c src/groups.c src/value.c src/filter.c src/table.c src/schema.c src/numeric.c src/moments.c src/freq.c src/map.c src/slice.c src/io.c src/lines.c src/text.c
OBJ = $(SRC:src/%.c=build/%.o)

.PHONY: all clean test sanitize bench bench-freq fuzz
all: bx $(LIB)

build:
	mkdir -p $@

build/%.o: src/%.c include/biox.h | build
	$(COMPILE) -c $< -o $@

$(LIB): $(OBJ)
	$(AR) rcs $@ $^

build/freq.o build/numeric.o build/lines.o: src/selection.h
build/moments.o build/groups.o build/numeric.o build/schema.o build/filter.o: src/decimal.h

build/cli.o build/cli_table.o build/filter.o: src/selector.h
build/cli.o build/cli_report.o: src/cli_report.h
build/cli.o build/cli_table.o: src/cli_table.h

bx: build/cli.o build/cli_table.o build/cli_report.o $(LIB)
	$(CC) $(CFLAGS) $(FPFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/unit: tests/unit.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/fenv: tests/fenv.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/accuracy: tests/accuracy.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/cli-fenv: tests/cli_fenv.c src/cli.c build/cli_table.o build/cli_report.o $(LIB)
	$(COMPILE) -Dmain=bx_cli_main $(LDFLAGS) $^ $(LDLIBS) -o $@

test: bx build/unit build/fenv build/accuracy build/cli-fenv
	./build/unit
	./build/fenv
	python3 tests/accuracy.py ./build/accuracy
	python3 tests/cli.py ./bx ./build/cli-fenv
	python3 tests/cli_usage.py ./bx

sanitize: | build
	$(COMPILE) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -UNDEBUG tests/unit.c $(SRC) $(LDLIBS) -o build/unit-san
	./build/unit-san
	$(COMPILE) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -UNDEBUG tests/fenv.c $(SRC) $(LDLIBS) -o build/fenv-san
	./build/fenv-san
	$(COMPILE) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -UNDEBUG tests/accuracy.c $(SRC) $(LDLIBS) -o build/accuracy-san
	python3 tests/accuracy.py ./build/accuracy-san
	$(COMPILE) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer src/cli.c src/cli_report.c src/cli_table.c $(SRC) $(LDLIBS) -o build/bx-san
	$(COMPILE) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Dmain=bx_cli_main tests/cli_fenv.c src/cli.c src/cli_report.c src/cli_table.c $(SRC) $(LDLIBS) -o build/cli-fenv-san
	python3 tests/cli.py ./build/bx-san ./build/cli-fenv-san
	python3 tests/cli_usage.py ./build/bx-san

build/lines-bench: bench/lines.c $(LIB)
	$(COMPILE) $(LDFLAGS) $^ $(LDLIBS) -o $@

bench: bx build/lines-bench
	python3 bench/run.py

bench-freq: bx
	python3 bench/freq.py

fuzz: | build
	$(COMPILE) -O1 -fsanitize=fuzzer,address,undefined -UNDEBUG tests/fuzz.c $(SRC) $(LDLIBS) -o build/fuzz
	# fuzz_projection selects [0] with tab and [1, 1] with CR, respectively.
	printf 'd\r\tx\n' > build/field-cr
	printf 'a\r\rb\n' > build/delimiter-cr
	./build/fuzz -runs=10000 -seed_inputs=build/field-cr,build/delimiter-cr

clean:
	rm -rf build bx
