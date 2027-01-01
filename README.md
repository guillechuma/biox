# biox

biox is a C17 library for analyzing large tables as a stream, and `bx` is the small
command line tool built on it. Bioinformatics is the long-term focus. Today it reads plain
tables, FASTQ and raw bytes, also compressed with gzip or BGZF.

- **Predictable memory:** data is read as a stream, and `bx sort` keeps to a limit you set.
- **Strict:** a bad number, an uneven row or damaged input is an error, never a silent guess.
- **Easy to script:** output is deterministic, reports come as JSON, and exit codes are documented.

**Status: early version (0.x).** The C interface, command options and JSON output may still change between versions.

## Install

biox builds from source on Linux (glibc, x86-64 or ARM64) and on macOS 15 or later with
Apple silicon. First install a C compiler, Make and zlib:

| System | Command |
| --- | --- |
| Debian, Ubuntu | `sudo apt install git build-essential zlib1g-dev` |
| Fedora | `sudo dnf install git gcc make zlib-devel` |
| Arch | `sudo pacman -S --needed git base-devel zlib` |
| macOS | `xcode-select --install` |

Then build biox and install it in `/usr/local`:

```sh
git clone https://github.com/guillechuma/biox.git
cd biox
make
sudo make install
bx --version
```

**Without `sudo`,** for example on a shared server, install it in your home directory
and make sure that `~/.local/bin` is in your `PATH`:

```sh
make install prefix="$HOME/.local"
```

To remove it, run `make uninstall` with the same `prefix`, and with `sudo` if you used it
to install. You can also skip the installation and run `./bx` from this directory, as below.

## Try it

```sh
printf 'sample\tgroup\tscore\nS1\tcontrol\t4\nS2\ttreated\t9\nS3\ttreated\t7\n' > samples.tsv
./bx filter samples.tsv --header --where 'score >= 5'
./bx sort samples.tsv --header --number-desc score
./bx stats samples.tsv --header -c score --group-by group --json
```

For compressed files, add `--gzip`; `bx` never detects compression by itself.

| Command | What it does |
| --- | --- |
| `inspect` | Count bytes and lines |
| `head` | Copy the first lines |
| `validate` | Check that every row has the same number of columns |
| `select` | Pick and reorder columns |
| `filter` | Keep rows that match a condition |
| `sort` | Sort rows by text or number, within a memory limit |
| `schema` | Suggest a type for each column |
| `freq` | Count how often each value occurs |
| `stats` | Summarize a numeric column, optionally by group |
| `fastq stats` | Check a FASTQ file and summarize its reads |

The [command line guide](docs/cli.md) explains each one, with exit codes and safe pipelines.

## Use it from C

This program counts the lines of its input:

```c
#include "biox.h"
#include <inttypes.h>

int main(void)
{
    uint8_t scratch[8192];
    bx_reader reader = bx_reader_init(stdin, scratch, sizeof scratch);
    bx_stats stats;
    bx_status status = bx_inspect(&reader, &stats);
    if (status != BX_OK) {
        fprintf(stderr, "%s\n", bx_status_string(status));
        return 1;
    }
    printf("%" PRIu64 " lines\n", bx_stats_lines(&stats));
    return 0;
}
```

From this directory, without installing:

```sh
cc -std=c17 -Iinclude example.c build/libbiox.a -lm -o example
```

With biox installed, from anywhere:

```sh
cc -std=c17 example.c $(pkg-config --cflags --libs biox) -o example
```

If `pkg-config` does not find biox, tell it where to look:
`export PKG_CONFIG_PATH=/usr/local/lib/pkgconfig`, or `$HOME/.local/lib/pkgconfig`.

The [library guide](docs/library.md) covers tables, sorting, gzip, counting and statistics.

## More

- [Contributing](CONTRIBUTING.md): tests, benchmarks and conventions
- [Architecture](docs/architecture.md), [glossary](docs/glossary.md) and [roadmap](docs/roadmap.md)

biox is released under the [MIT License](LICENSE).
