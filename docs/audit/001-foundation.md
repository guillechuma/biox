# Independent foundation audit — biox 0.1.0

**Revision:** `c92a6bb7293eeb11a648606599f844abd6af957a` · **Decision:** proceed to scoped hardening, not stabilization or a broad feature expansion.

## Executive assessment

Keep the library and its streaming design. The strongest evidence is not the separation of files: a standalone consumer works, copied keys survive relocation, and a grouped scan survived failures at 46 allocation calls. The main correctness gap is **composition**. A successful projection can collapse distinct keys when reread. A failed filter can feed a plausible, successful summary to a shell pipeline. And an embedding process can change numeric range handling without changing the input. The first is a data-preservation defect, the second is a usage hazard, the third requires an explicit floating-point contract.

Resolve projection semantics first, then harden numeric assumptions, diagnostics and consumer tests. Start Linux verification alongside that work. No evidence here justifies a storage rewrite, a new runtime dependency or acceleration work. This is not a release certification or a claim that the absence of a sanitizer finding proves memory safety.

## Scope and reproducibility

`git status --short` initially empty; `git rev-parse HEAD` as above. Reviewed all 55 paths from `git ls-files`: ignore rules, three local skills, contributor guide, build, README, benchmarks, documentation including the audit prompt, research protocol and ADRs 001–010, evaluation notes, public header, all sources/private headers and tests. No skill evaluation sessions. No baseline edits. All builds and probes used a temporary directory outside the checkout (`D=$(mktemp -d); git archive HEAD | tar -xf - -C "$D"; cd "$D"`), not the existing binaries. Only this report added to the checkout.

Apple M1 arm64, macOS 27.0.1 (26A434), Darwin 27.0.0, Apple Clang 21.0.0 (2100.5.3.3; both `cc` and `gcc`), GNU Make 3.81, Python 3.10.6. `xcrun --show-sdk-version` failed looking for the CommandLineTools SDK; `otool -l bx` reports SDK and minimum OS 27.0. Not a test of older runtimes. `-Iinclude -O2 -g -std=c17 -Wall -Wextra -Wpedantic -Wconversion -Wshadow`, system libc and `-lm`; no fast-math. Sanitizer targets override to `-O1`, `-UNDEBUG`, address + undefined, frame pointers for sanitize; fuzz adds libFuzzer. No installs.

| Command | Observed result |
|---|---|
| `make test` | Fresh build, C and Python suites passed, no warnings observed. |
| `make sanitize` | Both suites passed; no ASan/UBSan diagnostics observed. Not a leak certification. |
| `make fuzz` | Apple linker missing `libclang_rt.fuzzer_osx.a`; toolchain failure, not a failing input. |
| `make fuzz CC="$(brew --prefix llvm@22)/bin/clang"` | Homebrew 22.1.8 compiled the whole target directly; 10,000 runs passed, seed 620552990, final `lim: 17`, 210 corpus entries. Very short inputs. |
| `make bench bench-freq` | Both passed, including ordered count comparisons. Measurements below. |
| `cc -std=c17 -Iinclude example.c build/libbiox.a -lm -o example` | Verbatim README Embed section; stdin `b''`, `b'\0\xff\n'`, `b'a\nb'` → 0, 1, 2 lines, matching `./bx inspect --json`. |

Additional C probes used the same consumer command with the probe filename substituted unless noted. Cases below give inputs and call sequences; disposable probes are not new project tests. No Linux, real GCC, older Apple SDK, Tier 2, downstream bindings, concurrent jobs, private datasets or cold-cache experiments. No comparison to an earlier revision.

## Architecture and public surface

Arrows indicate use, not a proposed reorganization:

```text
CLI main ─┬─ cli_table (argv lists, scan coordination, diagnostics)
          ├─ cli_report (text, UTF-8/hex, JSON)
          └─ public operations via biox.h ← standalone C client
               inspect/head → reader or stdio
               freq / numeric_read → selected_next → lines + field
               freq → owned map + ranked views
               schema / groups / filter → table → lines → reader → FILE
                                            └→ split + header map
               filter → predicates → value / integer and decimal parsers
               schema → candidate masks + scalar parsers
               groups → map + numeric field helper → moments
               lines / map / split → buffers, slices, vectors
```

- **ADRs 001–005, P01/P03/P05/P06:** library code does not call the CLI, exit, print diagnostics or require mutable globals. Explicit stream writes are appropriate. Scalar comparison, inference and moment updates are usable apart from file scanning. Validation by iteration and projection by resolved indices are reasonable library equivalents; no need to export an argv parser. `decimal.h` isolates declarations, not all locale lifecycle code. Four scans manage locales, with useful lazy creation in inference/filter; no demonstrated need for a public parser context.
- `bx_` naming, state-first mutation and trailing outputs are generally consistent. Distinguish `bx_stats` (byte counts) from `bx_moments`/`bx_summary` (CLI stats). `SIZE_MAX` as whole-line sentinel, `bx_column_ref` as index/name and CLI one-based positions need careful conversion. The most useful shared abstraction is selector classification (F04), not another generic value system. `bx_table` exposes raw data, storage, diagnostics and iteration state together. Cheap stack initialization and direct access come at the cost of easy shallow copies and reliance on read-only conventions.
- **Data model:** candidate intersection (`src/schema.c:19–75,139–150`) is order independent; padded integer IDs stay text, signed and unsigned compatibility is not a widening ladder, and a decimal can coexist only with sufficiently small integer tokens. This is inference, not filter conversion. Literal-directed comparisons can intentionally match `001` to `1`; grouping keeps both byte keys. `UNKNOWN` means different things for a scalar and a column. Preserve missing vs absent, skipped vs indexed headers, and physical lines vs future logical records. Repeated projections can deliberately produce duplicate header names; revalidating with `--header` then fails by design. Do not silently deduplicate.
- **C review:** geometric growth guards multiplication/addition and commits after successful allocation (`src/base.c:31–110`, `src/map.c:45–111`, `src/groups.c:19–35`). Map offsets and deferred key views avoid moving-pointer bugs. Rows bound subordinate counts via the checked physical line counter. Empty keys avoid null arithmetic; zero-length comparisons avoid `memcmp` on null. Buffer self-append, keys aliasing map storage on mutation and shallow copies of live owners are excluded, not tested capabilities. Arena padding uses address arithmetic and subtraction before adding (`src/base.c:130–141`); alignment does not make declared byte arrays arbitrary typed storage. Flat addresses, 8-bit bytes, conventional pointer representations and binary64 are reasonable Tier 1 assumptions, not universal ISO C guarantees. No demonstrated invalid access or unchecked reachable size wrap in reviewed normal uses.

### Compatibility (ADR 007)

| Surface | Current assessment and review boundary |
|---|---|
| C source | G01 passes for the example. Single header, `extern "C"`, public structs, tagged union and `FILE *` suit direct C use. C++ and other FFIs untested; use the same runtime for streams and library free functions for owners. Keep representative old consumers for replay, including failed scans. |
| C binary | Undecided. Layouts, enums, by-value parameters and exposed storage couple compiled clients to this build. A static link is not an ABI guarantee. Revisit opaque boundaries only with a real binary consumer. |
| CLI | Eight commands match discovery by inspection. Preserve defaults, stdout bytes, stderr and status separately. F01 and any changes to option/error precedence need explicit compatibility review. |
| Machine | Version 1 reports, nulls, ordered arrays and mutually exclusive UTF-8/hex labels are useful. JSON integer tokens are exact; a double-only consumer may not preserve large counts. Test diagnostics and discovery too; version bumps alone do not migrate consumers. |

This is experimental 0.x: approve breaks, document migration, update examples/tests/tooling and remove superseded paths together. No permanent shims or 1.x freeze now. Record significant decisions separately upon approval.

## Findings, by priority

Critical means credible widespread catastrophic loss or unsafe execution requiring a halt; High means silent material corruption on supported operations; Medium means narrower wrong results or a realistic integration/release risk; Low means limited edge cases or friction. Optional is for unproven opportunities. No Critical finding. Effort S = local change and tests, M = cross-surface work or several fixtures, L = multi-environment or algorithm investigation; not calendar estimates. Recommendations are not approvals.

### F01 · High · confirmed defect — projection can merge distinct byte keys

`src/table.c:92–109`, `src/lines.c:80–87`, `include/biox.h:168–171`, `docs/glossary.md:44–45,75–76`, `README.md:43–49` · P02/P07, G03/G06.

```sh
printf 'a\r\tx\na\tx\n' | ./bx freq -c 1 --json
printf 'a\r\tx\na\tx\n' | ./bx select -c 1 | ./bx freq --json
```

Observed two keys (`a`, `a\r`) with count 1 each versus **one** `a` with count 2; no errors. The writer copies the field and LF verbatim, but the resulting `a\r\na\n` makes the data CR part of CRLF. A CR delimiter before an empty last projected field can likewise disappear. Byte concatenation alone cannot preserve both the original LF ending and field semantics here.

**Action (M):** decide which contract wins. Prefer preserving fields: when projected content ends in CR and the original ending is LF, emit CRLF as the terminator, documenting this narrow exception like the empty EOF case. Alternatively reject ambiguous output before writing that row; retaining literal endings costs composability. Test write → parse against selected field slices for LF, CRLF, no ending, CR delimiter, repeated indices and headers; verify exact unaffected bytes. Treat as a library and CLI byte-contract decision, not a parser-wide CR change.

### F02 · Medium · confirmed defect — floating-point environment can defeat range checks

`src/numeric.c:50–66`, `src/moments.c:6–14,43–55,77–95`, `include/biox.h:30–36,268–286`, `README.md:212–215` · P01/P02/P09, G05/G07, ADR 006.

C probe: `setlocale(LC_NUMERIC,"fr_FR.UTF-8")` gave a comma radix; `bx_parse_f64` still parsed `1.25` correctly. Under `FE_TONEAREST`, `1e400` and `1e-400` gave `BX_RANGE`, `5e-324` gave `DBL_TRUE_MIN`. After `fesetround(FE_DOWNWARD)`, `1e400` returned **BX_OK, DBL_MAX**. In the separate instrumented build below, adding `DBL_MAX` twice to zeroed moments under downward rounding also succeeded and gave mean `DBL_MAX/2`. Finite saturation evades `isfinite`. This is an embedding case, not observed in the default CLI. No nearest-rounding precondition is stated.

**Action (M):** define supported FP environment and failure policy. Prefer an explicit nearest-rounding requirement with a check at suitable boundaries over silently changing caller state. Check standalone calls as well as scans; per-row checks may cost throughput. Do not reject every `ERANGE`: the accepted subnormal also set it here. Test directed modes and default, restore caller state, verify failed updates leave results unchanged on both libcs.

### F03 · Medium · risk — pipeline success can conceal partial analysis

`README.md:21,101–109`, `src/filter.c:161–202`, `src/cli.c:67–71,287–294,326–330`, `tests/cli.py:219–230` · P05/P08, G03/G06.

```sh
printf 'age\texpression\n31\t4\nbad\t10\n' | ./bx filter --header --where 'age >= 30' | ./bx stats --header -c expression --json
```

Bash `PIPESTATUS` was `0 3 0`; stats returned a valid count 1, mean 4. Checking only `$?` as often done for pipelines misses the failure. Separately, Python `subprocess.run` with `inspect --json` stdout attached to a pipe whose read end was closed yielded `-13` (SIGPIPE), empty stderr. Closing stdout itself (`./bx inspect --json </dev/null >&-`) gave JSON errno 9 and exit 4. Signals are not ordinary exits. Neither case proves a faulty filter or flush check.

**Action (S):** show `pipefail` where supported or collect every child status and defer publication until all succeed. Document signals vs exit codes, including intentional early consumers. Keep streaming rather than staging entire inputs; do not change process signal policy inside the library. Test a late failure, closed consumer and normal I/O error independently.

### F04 · Medium · confirmed defect — selector classification depends on numeric prefix length

`src/slice.c:58–73`, `src/cli.c:165–186`, `src/cli_table.c:20–34`, `src/filter.c:82–93`, `README.md:54–56` · P06/P07, G06.

`printf '18446744073709551616x\n1\n' | ./bx freq --header -c 18446744073709551616x` exits 2, as did stats and select. The header is not decimal. Overflow occurs before the parser reaches `x`; callers infer a name only on `BX_INVALID`. The predicate parser has the same branch by inspection. Positional selection works but is fragile under reordering.

**Action (S):** classify the whole selector as digits or name before range conversion, sharing that rule across the three callers. Keep per-command grammar and integer parser status precedence separate. One extra scan of short argv tokens is preferable to inconsistent names. Test long prefixes with and without suffixes, zero, leading zeros, dash restrictions, group and predicate selectors.

### F05 · Medium · risk — merge differences need not be confined to low result bits

`src/moments.c:5–14,42–57,79–85`, `docs/architecture.md:100–106`, `docs/decisions/006-numerical-stability.md:12–22`, `tests/fuzz.c:38–50` · P02/P11, G05.

`printf '1e100\n1e50\n1\n-1e50\n-1e100\n' | ./bx stats --json` gave sum and mean 0. The represented positive and negative pairs cancel exactly; Python `statistics.mean` gave 0.2. For splits 0 through 5, adding each side in order then merging right into left gave sums **0, 1, 0, 0, 0, 0**. One compensation term loses the unit at the second scale. This is severe ill-conditioning, not a violation of an exact-sum promise. Variance was close to the reference `4e199`.

**Action (S documentation/tests; L only if stronger guarantees needed):** qualify the low-bit language and add this case alongside well-conditioned partitions. Compare to exact sums of the input doubles and record absolute error and conditioning, not just relative error near zero. Require a real accuracy need and measured memory/CPU cost before adopting more compensation or an exact mode. A fixed tree gives repeatability, not accuracy.

### F06 · Medium · risk — release matrix and durable failure coverage are incomplete

`Makefile:15–55`, `src/decimal.h:4–17`, `tests/unit.c:177–265,451–495`, `tests/fuzz.c:91–151`, `docs/decisions/008-platform-support.md:7–30` · P09/P10, G02/G07/G08.

No tracked CI matrix or allocation-failure harness. `gcc` here is another Apple Clang driver. The Makefile tracks current private header dependencies but not changed compiler flags; reusing objects across configurations can give misleading passes. The passing fault probe below covers one operation only. Sanitizers do not force allocation failure, and Python `assert` checks disappear under `-O`/`PYTHONOPTIMIZE`.

**Action (M):** run clean isolated `make CC=… test` plus G01 on glibc Linux x86-64 and ARM64 with real GCC and Clang, retain macOS ARM64 Apple Clang, record actual SDK/libc versions and run available sanitizer/fuzzer jobs. Verify provisional floors separately; do not block hardening on Tier 2. Add isolated allocation-failure tests with old results and retries, starting with ranking and schema. Verify test assertions are enabled. Costs runner time and test-only plumbing; no product allocator API needed. Static archive + header suffice now; installation/versioned packaging should follow a tested consumer and agreed distribution scope.

### F07 · Low · confirmed defect — stale selector diagnostics survive iteration

`include/biox.h:145–165`, `src/table.c:27–58,72–90` · P01/P03/P08, G02/G06.

Read `a\t1\nb\n` with scratch 3, limit 32, no header. After first `BX_OK`, resolve index 9 → `BX_NOT_FOUND`; continue `bx_table_next` → `BX_WIDTH` with **error_column still 10**, despite “otherwise zero.” A failed named lookup can similarly leave a borrowed selector in `error_name`. The CLI usually stops, but a client probing optional columns may continue.

**Action (S):** define the diagnostic lifetime and clear selector details on a new nonterminal advance; preserve repeated terminal results. Test recovery from unknown index/name into success, width failure and EOF. Clients retaining old diagnostics must copy them. In the same contract review document unchanged/cleared outputs for `bx_reader_next`, `bx_value_parse`, `bx_moments_summary`, `bx_inspect`, and partial writes/flush responsibility for `bx_head` (`include/biox.h:116,193,286,319–320`); do not impose universal rollback.

### F08 · Low · risk — usage diagnostics and discovery can drift

`src/cli.c:9–31,84–100,125–140,220–225`, `src/cli_table.c:38–47`, `tests/cli.py:34–40,152–158` · P06/P08/P10, G06.

`inspect --bad --json` printed text; `validate --bad --json` printed JSON (both 2). Table reports pre-scan, inspect parses left to right. The README only promises JSON after parsing, so this is not a clear contract violation. `select -c 1, missing-file` gave open failure 4 while the same malformed list on stdin gave 2: list validation follows opening the input. Discovery lists `select -c`, but help shows only `--columns` there and associates `-c` with singular `--column` elsewhere. Discovery has option names, not their required combinations.

**Action (S–M):** document JSON flag placement and usage precedence, validate complete lists before opening streams, and test the full command/alias/output matrix against help, JSON and invocations, including `--` filenames. Changing precedence affects clients; prefer a small fixture over a command framework until drift persists.

## Resource and performance evidence (ADR 009, P04/P12, G04/G09)

- **A:** `head` uses stdio character reads; the open-producer test passed. `select`/`filter` use 64 KiB CLI scratch, longest raw line L, peak field count W, header index/bytes and projection length or predicate/parser storage. Block reads and stdout buffering can delay output; not interactive. `bx_split` materializes even a malformed wide row before width rejection. No CLI line cap; library raw line limit bounds accepted length, not capacity. A delimiter-dense row can need roughly 16 bytes per field before geometric slack on this target.
- **B:** inspect fixed scratch and counters; stats fixed moments plus L, optional indexed header and transient decimal storage (heap copy at ≥128 bytes). Validation/inference retain width-dependent state; schema also copies header bytes for independent lifetime. Single-field extraction stops early but row assembly does not. No seek or second data pass required.
- **C:** expected linear scan plus hashing under well-distributed keys. D distinct keys, K key bytes cost O(D + K) beyond row/header storage. Linear probing has no adversarial bound on probe length. Packed bytes and slots grow separately; old and new slots coexist on resize. Frequency adds D ranked views, `qsort` workspace and typically O(D log D) comparisons with potentially long common prefixes. Groups add geometrically grown moments, a second lookup on new keys and two summary passes to avoid partial reports. Replacement scans may coexist with the entire old result. These are inspection costs, not profiled bottlenecks.
- **D:** no global sort/join command; frequency ranking sorts distinct results only. No spill requirement inferred.

Warm regular-file baseline, end to end including launch and formatting. `bench/run.py`: 838,848 lines of 79 `x` + LF, 67,107,840 bytes; independent file and pipe JSON agreed with those counts. First run inspect/lines **3245/3435 MiB/s**. Repeated unchanged scripts via Python `runpy.run_path`, wrapping `statistics.median` to print its input samples in ms. Seven warm inspect samples 21.563, 20.869, 21.792, 21.258, 20.690, 20.926, 21.980 (median 21.258, 3011 MiB/s); lines 19.907, 21.602, 22.065, 20.935, 20.450, 20.380, 20.989 (20.935, 3057 MiB/s). Different work, not a speed ranking.

`bench/freq.py`: 100,000 rows, `LC_ALL=C`, `./bx freq -c 3`, zero-padded `(i*7919)%D`, warm timed stdout to null. Ordered key/count pairs matched cut/sort/uniq/sort and awk/sort, not identical formatting or percentages. RSS bx only, separate `/usr/bin/time -l` run. First and repeat medians:

| D / key bytes / fields | first ms | repeat samples ms | repeat median ms | MiB/s | M rows/s | repeat RSS MiB |
|---|---:|---|---:|---:|---:|---:|
|100 / 8 / 3|7.4|8.338, 8.224, 8.260|8.260|207.8|12.11|1.66|
|100000 / 8 / 3|67.2|71.039, 69.589, 70.283|70.283|24.4|1.42|17.72|
|1000 / 128 / 3|29.1|32.462, 32.357, 32.696|32.462|405.4|3.08|2.03|
|100 / 8 / 100|10.5|10.389, 10.128, 10.367|10.367|1950.2|9.65|1.66|

Wide rows inflate byte throughput while reducing rows/s. Unique keys change output volume as well as map and sort costs. No isolated cause or optimization claim. First-run cut pipeline medians 65.3/92.9/561.4/147.4 ms and awk pipeline 84.5/180.3/470.9/876.4 ms in table order; not alternated, no pipeline RSS. Between-run shifts caution against thresholds based on three consecutive samples.

**Growth cross-check:** same 18-byte `id\tgroup\t%08d\n` generator, regular file, `/usr/bin/time -l ./bx freq -c 3 --json` and `./bx stats -c 3 --group-by 3 --json` under time; Python captured JSON and checked distinct/group count and total observations. Single peak RSS observations, excluding parent, MiB:

| rows | D | freq | groups |
|---:|---:|---:|---:|
|10,000|100|1.64|1.67|
|100,000|100|1.64|1.66|
|1,000,000|100|1.66|1.66|
|100,000|98,304|12.00|21.09|
|100,000|98,305|17.73|29.12|
|100,000|100,000|17.73|29.27|

At fixed 100k rows, endpoint deltas ≈169 and 290 RSS bytes/additional key respectively, **not** per-entry allocations. The step matches crossing 75% of 131,072 slots (`src/map.c:45–70,100–105`); peak includes transient allocations. No unexpected row-count scaling in this sample. Measure near resize boundaries before budgeting, not just at round cardinalities.

Unstripped build artifact sizes: CLI 65,056 bytes (0.062 MiB), archive 145,984 (0.139 MiB). Allocation rate per million rows, CPU seconds/GiB, startup proxy, timed first visible result, cold throughput, stream benchmark RSS, numeric/pipe throughput and filter selectivity **unmeasured**. First report intrinsically needs EOF for reductions. Scaling efficiency not applicable to serial code (ADR 010). G09 is calibration only. For a decision, validate equivalent outputs first, collect alternating baseline/candidate samples and RSS, defer if savings overlap baseline noise or memory trade-offs lack approval.

## Verification depth and decision gates

- **G01 pass scoped** to README consumer. **G02 pass scoped** to tested ownership/replacement paths: unit tests mutate caller keys, grow 4096 entries, inspect schemas/groups after teardown and reuse results after failures. CLI exercises 1500 groups. Not every failure path covered.
- **G03 pass** for raw line/field tests, file vs pipe inspection and early head; **fail** projected field round trip F01. Unit tests vary scratch 1–32 and caps 0–5. Fuzz checks raw reconstruction, split/field agreement and group totals, not projection permutations. Seed long rows, header transitions and 127/128-byte decimals; add parse/project/parse as an independent property.
- **G04 consistent** with scoped bounds and growth above. **G05 pass** for default-mode boundary comparisons, empty/singleton and existing sample fixture. Independent C probe `x[i]=1e15+(i%31)/8.0`, 10,003 values; split at 0,1,31,5001,10002,10003, add left/right then merge and summarize sample. Variance 1.2495218109981896–1.249521810998192 vs Python 1.2495218109981923; stddev 1.1178201156707592–1.1178201156707603 vs 1.1178201156707603, within fixture tolerance. Not a universal error bound; F02/F05. Range-checked casts in `src/value.c:49–82` preserve integer distinctions around 2^53 and signed/unsigned endpoints. Existing fuzz partition oracle uses small byte-derived values and the same algorithm on both sides.
- **G06 mixed:** versioned reports, malformed input, UTF-8 fallback, first-seen ordering, ties, partial transform output and help/discovery examined; F01/F04 fail, F03/F08 qualify. **G07 partial:** local build passes, rest unmeasured per F06. A known Tier 1 regression blocks release; absent coverage is not a known regression. Proposed compiler/OS/libc floors remain unverified as a matrix.
- **G08 proposed, partial pass:** temporary build of `base,map,lines,numeric,moments,table,slice,groups,io` with `cc -Iinclude -std=c17 -O1 -fsanitize=address,undefined -Dmalloc=am -Dcalloc=ac -Drealloc=ar -c …`; linked separate unmodified-allocator probe with same sanitizers and `-lm`. Wrappers count calls and return NULL at ordinal N, otherwise delegate. Header `key\tv\n`, 32 rows `k%03d\t%0130d\n` with both arguments 0…31, scratch 5, limit 512, group/value indices 0/1. Prime result, rewind with fresh iterators per run. Each N=1…46 gave `BX_NOMEM`, same old entries pointer, rows 32 and last sum 31, teardown and successful retry. Not libc-internal allocations, locale failure, every old key, leak detection or other operations. Do not turn proposed exhaustive coverage into a retroactive failure.
- **G09 measured subset** above. **G10 not run**, expressly separate. P10 is useful where assertions exercise actual invariants; G10 is not a product correctness gate. “Fast,” “predictable” and “low bits” alone cannot be pass criteria. G04 needs shape and resize context; G05 needs conditioning; G06 should distinguish signals and ordinary exits. Neither one host nor the advisory skill smoke test establishes portability or engineering quality.

## Incremental plan, pending approval

1. Agree on F01 output semantics and F02 floating-point preconditions. Capture failing library and CLI examples first. Retest raw bytes, range failures, grouped and ungrouped paths, sanitizers and seeded fuzzing before extending transforms.
2. In parallel start F06 clean Tier 1 runs and repeatable failure injection. Address F03 usage guidance without changing streaming. Resolve F04 once across consumers, F07 diagnostic lifetimes, then F08 precedence and discovery fixtures. Review source, bytes, statuses and JSON separately before migration.
3. Add F05 reference cases and qualify accuracy claims before selecting any new summation policy. Profile serial numeric, grouped and pipe workloads only after equivalent results are established. Set budgets with maintainers after repeatable measurements, then revisit distribution and feature priorities.

**Do not change now:** C17, static library first, owned map keys, exact byte matching, conservative inference, indexed vs skipped headers, distinct raw lines and logical records, EOF-delayed reports, or serial default. Do not require mmap, SIMD, automatic workers, generic containers, stable ABI, universal JSON output or a new biological format framework. The evidence supports narrow repairs, not replacement of the foundation.
