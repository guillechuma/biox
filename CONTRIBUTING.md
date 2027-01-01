# Contributing to biox

Start with the [working rules](AGENTS.md), [roadmap and decisions](docs/roadmap.md)
and [coding conventions](docs/conventions.md).

Report security problems [privately](https://github.com/guillechuma/biox/security/advisories/new), not in a public issue.

## Test and measure

```sh
make test       # C unit, allocation failure, sort, gzip, FASTQ, accuracy, consumer and CLI tests (Python 3, Bash)
make sanitize   # the same tests with ASan and UBSan
make bench      # Python 3, warm-cache inspect and line iteration throughput
make bench-freq # verify and time bx, cut/sort/uniq and awk on synthetic tables
make install    # see the README; make test tries it in temporary directories
make fuzz       # 10,000 libFuzzer runs each for plain input, gzip, sorting and FASTQ, with seeds
make clean
```

`make bench-freq` compares ordered key/count pairs, then times three warm runs per command (median, including startup and formatting). The pipelines sort to match bx ordering but do not print percentages. Peak RSS is measured for bx only, with macOS or GNU `/usr/bin/time`.

Apple Clang may lack libFuzzer. With Homebrew LLVM 22 installed, use `make fuzz CC="$(brew --prefix llvm@22)/bin/clang"`.

GitHub runs `make test` and `make sanitize` on every pull request. Run `make fuzz` yourself
after changing parsers or memory handling.

## Weigh decisions

The [principles](docs/principles.md), [goals](docs/goals.md) and
[research protocol](docs/research/README.md) are usable without an agent.
For bare Pi, start in the repository root. Review the project resources
before granting trust; restart or use `/reload` after skill edits. Examples:

```text
/skill:design-principles Should bx_map offer borrowed keys?
/skill:project-goals What would establish a portable build baseline?
/skill:empirical-research How should we compare buffered and mapped input?
```

See [decision evaluations](evals/README.md) for read-only exercises.
