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
SAN = -O1 -fsanitize=address,undefined -fno-omit-frame-pointer
LIB = build/libbiox.a

# Where "make install" puts files. DESTDIR is only for building packages.
PREFIX ?= /usr/local
prefix = $(PREFIX)
bindir = $(prefix)/bin
includedir = $(prefix)/include
libdir = $(prefix)/lib
INSTALL = install
LDLIBS += -lm
# Only for programs that read gzip, such as bx. build/consumer must link without it.
ZLIB = -lz
SRC = src/base.c src/groups.c src/value.c src/filter.c src/table.c src/schema.c src/numeric.c src/moments.c src/freq.c src/map.c src/slice.c src/io.c src/lines.c src/text.c src/sort.c src/sort_order.c src/sort_rows.c src/sort_runs.c src/sort_temp.c src/gzip.c src/gzip_source.c src/seq.c src/fastq.c src/seq_stats.c
OBJ = $(SRC:src/%.c=build/%.o)
CLI_SRC = src/cli.c src/cli_common.c src/cli_table.c src/cli_report.c src/cli_sort.c src/cli_seq.c
CLI_OBJ = $(CLI_SRC:src/%.c=build/%.o)
# Objects whose allocations tests/alloc.c can fail: the library and the CLI.
ALLOC_OBJ = $(SRC:src/%.c=build/alloc-%.o) $(CLI_SRC:src/%.c=build/alloc-%.o)
# Fortified headers would define read as an inline function. zlib's inflateInit2
# is a macro that calls inflateInit2_ with the version of zlib.h.
RENAME = -U_FORTIFY_SOURCE $(foreach f,malloc calloc realloc free newlocale freelocale read fwrite close inflateInit2_,-D$(f)=test_$(f))

# tests/sort_small.c sorts under limits of a few KiB, so that little data makes
# many runs. It also counts and fails every allocation and temporary file call.
SMALL_SRC = $(filter-out src/gzip%,$(SRC))
SMALL_LIMITS = -DSORT_MEMORY_MIN=4096 -DSORT_RUNS_MAX=4 -DSORT_BUFFER_MAX=256
SMALL = $(SMALL_LIMITS) -U_FORTIFY_SOURCE $(foreach f,malloc calloc realloc free newlocale freelocale mkostemp unlink pread pwrite close,-D$(f)=test_$(f))

.PHONY: all clean install uninstall check-paths test sanitize bench bench-freq fuzz
all: bx $(LIB)

build:
	mkdir -p $@

build/%.o: src/%.c include/biox.h | build
	$(COMPILE) -c $< -o $@

$(LIB): $(OBJ)
	$(AR) rcs $@ $^

build/freq.o build/numeric.o build/lines.o: src/selection.h
build/moments.o build/groups.o build/numeric.o build/schema.o build/filter.o: src/decimal.h
build/sort.o build/sort_order.o build/sort_rows.o build/sort_runs.o build/sort_temp.o: src/sort.h src/decimal.h

build/cli.o build/cli_table.o build/cli_sort.o build/filter.o: src/selector.h
build/seq.o build/fastq.o build/seq_stats.o: src/seq.h
build/cli.o build/cli_common.o build/cli_seq.o: src/cli_common.h
build/cli.o build/cli_seq.o: src/cli_seq.h
build/cli.o build/cli_report.o: src/cli_report.h
build/cli.o build/cli_table.o: src/cli_table.h
build/cli.o build/cli_sort.o: src/cli_sort.h

bx: $(CLI_OBJ) $(LIB)
	$(CC) $(CFLAGS) $(FPFLAGS) $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

build/unit: tests/unit.c $(LIB)
	$(COMPILE) -pthread -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/fenv: tests/fenv.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/alloc-%.o: src/%.c include/biox.h $(wildcard src/*.h) | build
	$(COMPILE) $(RENAME) -c $< -o $@

build/alloc-san-%.o: src/%.c include/biox.h $(wildcard src/*.h) | build
	$(COMPILE) $(SAN) $(RENAME) -c $< -o $@

build/alloc-cli.o build/alloc-san-cli.o: RENAME += -Dmain=bx_cli_main

build/alloc: tests/alloc.c $(ALLOC_OBJ)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

build/alloc-san: tests/alloc.c $(ALLOC_OBJ:build/alloc-%=build/alloc-san-%)
	$(COMPILE) $(SAN) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

build/small-%.o: src/%.c include/biox.h $(wildcard src/*.h) | build
	$(COMPILE) $(SMALL) -c $< -o $@

build/small-san-%.o: src/%.c include/biox.h $(wildcard src/*.h) | build
	$(COMPILE) $(SAN) $(SMALL) -c $< -o $@

build/sort-small: tests/sort_small.c $(SMALL_SRC:src/%.c=build/small-%.o)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/sort-small-san: tests/sort_small.c $(SMALL_SRC:src/%.c=build/small-san-%.o)
	$(COMPILE) $(SAN) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/sort: tests/sort.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/consumer: tests/consumer.c $(LIB)
	$(COMPILE) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/fastq: tests/fastq.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/gzip: tests/gzip.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

build/gzip-consumer: tests/gzip_consumer.c $(LIB)
	$(COMPILE) $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

build/accuracy: tests/accuracy.c $(LIB)
	$(COMPILE) -UNDEBUG $(LDFLAGS) $^ $(LDLIBS) -o $@

build/cli-fenv: tests/cli_fenv.c src/cli.c $(filter-out build/cli.o,$(CLI_OBJ)) $(LIB)
	$(COMPILE) -Dmain=bx_cli_main $(LDFLAGS) $^ $(LDLIBS) $(ZLIB) -o $@

test: bx build/unit build/alloc build/fenv build/accuracy build/cli-fenv build/consumer build/gzip build/gzip-consumer build/sort build/sort-small build/fastq
	./build/unit
	./build/alloc
	./build/sort
	python3 tests/sort_model.py ./build/sort-small
	./build/fastq
	python3 tests/fastq_model.py ./build/fastq
	python3 tests/gzip_cases.py ./build/gzip ./build/gzip-consumer
	./build/fenv
	python3 tests/accuracy.py ./build/accuracy
	python3 tests/cli.py ./bx ./build/cli-fenv ./build/consumer
	python3 tests/cli_usage.py ./bx
	python3 tests/cli_gzip.py ./bx
	python3 tests/cli_sort.py ./bx ./build/cli-fenv
	python3 tests/cli_fastq.py ./bx ./build/cli-fenv
	python3 tests/install.py '$(MAKE)' '$(CC)'

sanitize: build/alloc-san build/sort-small-san | build
	$(COMPILE) $(SAN) -pthread -UNDEBUG tests/unit.c $(SRC) $(LDLIBS) $(ZLIB) -o build/unit-san
	./build/unit-san
	./build/alloc-san
	$(COMPILE) $(SAN) -UNDEBUG tests/sort.c $(SRC) $(LDLIBS) $(ZLIB) -o build/sort-san
	./build/sort-san
	python3 tests/sort_model.py ./build/sort-small-san
	$(COMPILE) $(SAN) -UNDEBUG tests/fastq.c $(SRC) $(LDLIBS) $(ZLIB) -o build/fastq-san
	./build/fastq-san
	python3 tests/fastq_model.py ./build/fastq-san
	$(COMPILE) $(SAN) -UNDEBUG tests/gzip.c $(SRC) $(LDLIBS) $(ZLIB) -o build/gzip-san
	$(COMPILE) $(SAN) tests/gzip_consumer.c $(SRC) $(LDLIBS) $(ZLIB) -o build/gzip-consumer-san
	python3 tests/gzip_cases.py ./build/gzip-san ./build/gzip-consumer-san
	$(COMPILE) $(SAN) -UNDEBUG tests/fenv.c $(SRC) $(LDLIBS) $(ZLIB) -o build/fenv-san
	./build/fenv-san
	$(COMPILE) $(SAN) -UNDEBUG tests/accuracy.c $(SRC) $(LDLIBS) $(ZLIB) -o build/accuracy-san
	python3 tests/accuracy.py ./build/accuracy-san
	$(COMPILE) $(SAN) $(CLI_SRC) $(SRC) $(LDLIBS) $(ZLIB) -o build/bx-san
	$(COMPILE) $(SAN) -Dmain=bx_cli_main tests/cli_fenv.c $(CLI_SRC) $(SRC) $(LDLIBS) $(ZLIB) -o build/cli-fenv-san
	$(COMPILE) $(SAN) tests/consumer.c $(SRC) $(LDLIBS) $(ZLIB) -o build/consumer-san
	python3 tests/cli.py ./build/bx-san ./build/cli-fenv-san ./build/consumer-san
	python3 tests/cli_usage.py ./build/bx-san
	python3 tests/cli_gzip.py ./build/bx-san
	python3 tests/cli_sort.py ./build/bx-san ./build/cli-fenv-san
	python3 tests/cli_fastq.py ./build/bx-san ./build/cli-fenv-san

build/lines-bench: bench/lines.c $(LIB)
	$(COMPILE) $(LDFLAGS) $^ $(LDLIBS) -o $@

bench: bx build/lines-bench
	python3 bench/run.py

bench-freq: bx
	python3 bench/freq.py

fuzz: | build
	$(COMPILE) -O1 -fsanitize=fuzzer,address,undefined -UNDEBUG tests/fuzz.c $(SRC) $(LDLIBS) $(ZLIB) -o build/fuzz
	# fuzz_projection selects [0] with tab and [1, 1] with CR, respectively.
	printf 'd\r\tx\n' > build/field-cr
	printf 'a\r\rb\n' > build/delimiter-cr
	# The middle byte selects the delimiter: tab in the seeds below, except
	# that the decimals must fill the whole input to be converted.
	printf '0.%0125d' 5 > build/decimal-127
	printf '0.%0126d' 5 > build/decimal-128
	printf '%01000d\t%0999d\n' 1 2 > build/long-row
	printf 'a\tb\n1\t2345\n' > build/header-rows
	printf 'a\tb\n12\t34\n5\n' > build/header-width
	printf 'a\ta\n1\t2345\n' > build/header-duplicate
	printf 'a\t\n1\t23\n' > build/header-empty
	./build/fuzz -runs=10000 -seed_inputs=build/field-cr,build/delimiter-cr,build/decimal-127,build/decimal-128,build/long-row,build/header-rows,build/header-width,build/header-duplicate,build/header-empty
	$(COMPILE) -O1 -fsanitize=fuzzer,address,undefined -UNDEBUG tests/fuzz_gzip.c $(SRC) $(LDLIBS) $(ZLIB) -o build/fuzz-gzip
	python3 tests/gzip_cases.py --seeds build/gzip-seeds
	./build/fuzz-gzip -runs=10000 -seed_inputs=@build/gzip-seeds/list
	$(COMPILE) -O1 -fsanitize=fuzzer,address,undefined -UNDEBUG $(SMALL_LIMITS) tests/fuzz_sort.c $(SMALL_SRC) $(LDLIBS) -o build/fuzz-sort
	python3 tests/sort_model.py --seeds build/sort-seeds
	./build/fuzz-sort -runs=10000 -seed_inputs=@build/sort-seeds/list
	$(COMPILE) -O1 -fsanitize=fuzzer,address,undefined -UNDEBUG tests/fuzz_fastq.c $(SRC) $(LDLIBS) $(ZLIB) -o build/fuzz-fastq
	python3 tests/fastq_model.py --seeds build/fastq-seeds
	./build/fuzz-fastq -runs=10000 -seed_inputs=@build/fastq-seeds/list

check-paths:
	@for d in '$(prefix)' '$(bindir)' '$(includedir)' '$(libdir)'; do case "$$d" in /*) ;; \
	*) echo "not an absolute path: $$d" >&2; exit 1;; esac; done

install: check-paths all
	$(INSTALL) -d '$(DESTDIR)$(bindir)' '$(DESTDIR)$(includedir)' '$(DESTDIR)$(libdir)/pkgconfig'
	$(INSTALL) -m 755 bx '$(DESTDIR)$(bindir)/bx'
	$(INSTALL) -m 644 include/biox.h '$(DESTDIR)$(includedir)/biox.h'
	$(INSTALL) -m 644 $(LIB) '$(DESTDIR)$(libdir)/libbiox.a'
	@# Static only, so Libs names everything that a program may need to link.
	@version=$$(sed -n 's/^#define BX_VERSION "\(.*\)"$$/\1/p' include/biox.h) && printf '%s\n' \
	    'prefix=$(prefix)' 'includedir=$(includedir)' 'libdir=$(libdir)' '' \
	    'Name: biox' 'Description: Streaming analysis of tabular data' \
	    'URL: https://github.com/guillechuma/biox' "Version: $$version" \
	    'Cflags: -I$${includedir}' 'Libs: -L$${libdir} -lbiox -lz -lm' > '$(DESTDIR)$(libdir)/pkgconfig/biox.pc'
	chmod 644 '$(DESTDIR)$(libdir)/pkgconfig/biox.pc'

# Only the files that install creates, never a directory.
uninstall: check-paths
	rm -f '$(DESTDIR)$(bindir)/bx'
	rm -f '$(DESTDIR)$(includedir)/biox.h'
	rm -f '$(DESTDIR)$(libdir)/libbiox.a'
	rm -f '$(DESTDIR)$(libdir)/pkgconfig/biox.pc'

clean:
	rm -rf build bx
