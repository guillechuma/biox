"""Check that help, discovery and behavior agree on commands and options.

Usage: python3 tests/cli_usage.py PATH_TO_BX. Independent of tests/cli.py.
The tables below are written by hand: deriving them from bx would hide drift.
"""
import difflib
import errno
import gzip
import json
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

if not __debug__:
    sys.exit("cli_usage.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")

bx = str(Path(sys.argv[1]).resolve())

TEXT, BYTES = ["text", "json"], ["bytes"]
COMMANDS = {  # name: (options with their aliases, output formats)
    "inspect": ("--json --gzip", TEXT),
    "freq": ("-c --column -d --delimiter --header --json --gzip", TEXT),
    "stats": ("-c --column -d --delimiter --header --group-by --missing --sample --json --gzip", TEXT),
    "filter": ("--where -d --delimiter --header --missing --gzip", BYTES),
    "select": ("-c --columns -d --delimiter --header --gzip", BYTES),
    "sort": ("--text --number --text-desc --number-desc --memory --temp-dir "
             "-d --delimiter --header --missing --gzip", BYTES),
    "schema": ("-d --delimiter --header --missing --json --gzip", TEXT),
    "validate": ("-d --delimiter --header --json --gzip", TEXT),
    "head": ("-n --gzip", BYTES),
    "fastq stats": ("--alphabet --json --gzip", TEXT),
}
REPORTS = ["inspect", "freq", "stats", "schema", "validate", "fastq stats"]
SPELLINGS = sorted({option for options, _ in COMMANDS.values() for option in options.split()})

# The syntax column of bx --help, and the notes on an option's scope or need.
HELP = """\
bx inspect [--json] [--] [FILE]
bx head [-n N] [--] [FILE]
bx freq [OPTIONS] [--] [FILE]
bx stats [OPTIONS] [--] [FILE]
--group-by N|NAME
--sample
--missing TOKEN
-c, --column N|NAME
bx filter [OPTIONS] [--] [FILE]
--where EXPR
Operators: == != < <= > >=
bx select [OPTIONS] [--] [FILE]
-c, --columns LIST
bx sort [OPTIONS] [--] [FILE]
--text N|NAME
--number N|NAME
--text-desc N|NAME
--number-desc N|NAME
At least one key is required.
--memory SIZE
--temp-dir DIR
bx schema [OPTIONS] [--] [FILE]
bx validate [OPTIONS] [--] [FILE]
Table options:
-d, --delimiter BYTE
--header
--json
bx fastq stats [--json] [--] [FILE]
--alphabet dna|rna
Any command above:
--gzip
bx commands --json
bx --version
""".splitlines()
NOTES = {"--sample": "stats only", "--missing TOKEN": "Stats/schema/filter/sort",
         "--json": "not select/filter/sort", "--where EXPR": "Required",
         "-c, --columns LIST": "Required", "--memory SIZE": "Default 256M, at least 1M",
         "--temp-dir DIR": "default $TMPDIR or /tmp", "--alphabet dna|rna": "default dna"}

# Between them, a command's rows use every spelling. Each option affects the
# output, except that select --header needs the empty input further down.
# A row with --gzip gets the table compressed.
TABLE = b"k|v\na|1\na|3\nb|.\n"
GROUPS = (b"k\tcount\tmissing\tmin\tmax\tsum\tmean\tvariance\tstddev\n"
          b"a\t2\t0\t1\t3\t4\t2\t2\t1.4142135623731\nb\t0\t1\tNA\tNA\t0\tNA\tNA\tNA\n")
WORKING = {
    "inspect": [(["--json", "--gzip"], b'{"schema_version":1,"bytes":16,"lines":4,"newlines":4}\n')],
    "head": [(["--gzip", "-n", "1"], b"k|v\n")],
    "freq": [
        (["-c", "k", "-d", "|", "--header", "--json"],
         b'{"schema_version":1,"total":3,"distinct":2,"frequencies":'
         b'[{"value":"a","count":2},{"value":"b","count":1}]}\n'),
        (["--column", "1", "--delimiter", "|", "--header", "--gzip"],
         b"value\tcount\tpercent\na\t2\t66.67%\nb\t1\t33.33%\n")],
    "stats": [
        (["-c", "v", "-d", "|", "--gzip", "--header", "--group-by", "k", "--missing", ".", "--sample"], GROUPS),
        (["--column", "2", "--delimiter", "|", "--header", "--missing", ".", "--json"],
         b'{"schema_version":1,"sample":false,"count":2,"missing":1,"min":1,"max":3,'
         b'"sum":4,"mean":2,"variance":1,"stddev":1}\n')],
    "filter": [
        (["--where", "v > 1", "-d", "|", "--header", "--missing", "."], b"k|v\na|3\n"),
        (["--where", "2 == null", "--gzip", "--delimiter", "|", "--missing", "."], b"b|.\n")],
    "select": [
        (["-c", "v,1", "-d", "|", "--header"], b"v|k\n1|a\n3|a\n.|b\n"),
        (["--columns", "2", "--delimiter", "|", "--gzip"], b"v\n1\n3\n.\n")],
    "sort": [
        (["--text-desc", "k", "--number", "v", "-d", "|", "--header", "--missing", ".", "--gzip"],
         b"k|v\nb|.\na|1\na|3\n"),
        (["--number-desc", "2", "--delimiter", "|", "--header", "--missing", ".", "--text", "k",
          "--memory", "1M", "--temp-dir", "missing"], b"k|v\na|3\na|1\nb|.\n")],
    "schema": [
        (["-d", "|", "--gzip", "--header", "--missing", "."],
         b"column\ttype\tmissing\nk\ttext\t0\nv\ti64\t1\n"),
        (["--delimiter", "|", "--header", "--json"],
         b'{"schema_version":1,"rows":3,"columns":['
         b'{"name":"k","index":1,"type":"text","missing":0},'
         b'{"name":"v","index":2,"type":"text","missing":0}]}\n')],
    "validate": [
        (["-d", "|", "--header"], b"Valid table: 3 rows, 2 columns\n"),
        (["--delimiter", "|", "--json", "--gzip"],
         b'{"schema_version":1,"valid":true,"rows":4,"columns":2,"header":false}\n')],
    "fastq stats": [
        (["--alphabet", "rna", "--gzip", "--json"],
         b'{"schema_version":1,"records":2,"letters":5,"shortest":1,"longest":4,"mean_length":2.5,'
         b'"n50":4,"gc":0.5,"other_letters":1,"lowest_score":0,"highest_score":40,"q20":0.80000000000000004,'
         b'"q30":0.80000000000000004,"mean_error":0.20007999999999998,"mean_quality":6.99}\n')],
}

# The input of each command, if it is not TABLE or, below, COLUMN.
READS = b"@r\nACNU\n+\nIIII\n@s\nG\n+\n!\n"
INPUTS = {"fastq stats": READS}

# Text results for files named --json, --gzip and -f. Only the named file has any data.
COLUMN = b"7\n9\n7\n"
NAMED = {
    "inspect": ([], b"Bytes     6\nLines     3\nNewlines  3\n"),
    "head": ([], COLUMN),
    "freq": ([], b"value\tcount\tpercent\n7\t2\t66.67%\n9\t1\t33.33%\n"),
    "stats": (["--group-by", "1", "-c", "1"],
              b"group\tcount\tmissing\tmin\tmax\tsum\tmean\tvariance\tstddev\n"
              b"7\t2\t0\t7\t7\t14\t7\t0\t0\n9\t1\t0\t9\t9\t9\t9\t0\t0\n"),
    "filter": (["--where", "1 > 7"], b"9\n"),
    "select": (["-c", "1"], COLUMN),
    "sort": (["--number", "1"], b"7\n7\n9\n"),
    "schema": ([], b"column\ttype\tmissing\n1\ti64\t0\n"),
    "validate": ([], b"Valid table: 3 rows, 1 columns\n"),
}
# The same files are no FASTQ, which shows that bx read the named one.
NOT_FASTQ = "record 1, line 1: expected a record starting with @ (FASTQ) or > (FASTA)"

UNKNOWN = "unknown option; see bx --help"
MALFORMED = "expected nonempty names or positive positions in --columns"
NO_FILE = f"cannot open input (missing): {os.strerror(errno.ENOENT)}"


def text(message):
    return f"bx: {message}\n".encode()


def usage_json(message):
    return b'{"schema_version":1,"error":{"code":2,"message":"%s"}}\n' % message.encode()


def sort_cases():
    """Every usage error of sort comes before opening the file."""
    def bad(*args, message):
        return ["sort", "missing", *args], b"", 2, text(message)

    yield bad(message="sort requires a key, such as --text COLUMN or --number COLUMN")
    for key in ["--text", "--number", "--text-desc", "--number-desc"]:
        yield bad(key, message="expected a column number or name")
        yield bad(key, "name", message="named columns require --header")
        for column in ["", "-1", "--header"]:
            yield bad(key, column, message="expected a column number or name")
        for column in ["0", "00", str(2**64)]:
            yield bad(key, column, message="column must be a positive integer in range")
    # A later key can be the one at fault, and only digits make a position.
    yield bad("--text", "1", "--number", "0", message="column must be a positive integer in range")
    yield bad("--text", "1", "--number", "1x", message="named columns require --header")

    size = "expected digits and an optional K, M or G after --memory, such as 64M"
    yield bad("--text", "1", "--memory", message=size)
    for memory in ["", "M", "-1M", "+1M", " 1M", "1M ", "1.5M", "0x100000", "1MM", "1MB", "1MiB", "64m",
                   "1T", "1e9", "99999999999999999999x", "--header"]:
        yield bad("--text", "1", "--memory", memory, message=size)
    for memory in [str(2**64), f"{2**54}K", f"{2**44}M", f"{2**34}G", "9" * 40 + "G"]:
        yield bad("--text", "1", "--memory", memory, message="--memory exceeds the supported range")
    for memory in ["0", "0G", "1", "1023K", str(2**20 - 1)]:
        yield bad("--text", "1", "--memory", memory, message="--memory must be at least 1M")
    for memory in [str(2**20), "1024K", "1M", "01M"]:
        yield ["sort", "--text", "1", "--memory", memory], b"b\na", 0, b"a\nb\n"
    # The last of several is used, but all are checked.
    yield ["sort", "--text", "1", "--memory", "8M", "--memory", "1M"], b"b\na", 0, b"a\nb\n"
    yield bad("--text", "1", "--memory", "1", "--memory", "1M", message="--memory must be at least 1M")
    yield bad("--text", "1", "--temp-dir", message="expected a directory after --temp-dir")
    for folder in ["", "--header"]:
        yield bad("--text", "1", "--temp-dir", folder, message="expected a directory after --temp-dir")
    yield bad("--text", "1", "--missing", message="expected a missing-value marker after --missing")
    yield bad("--text", "1", "extra", message="expected at most one file")
    yield ["sort", "--text", "1", "missing"], b"", 4, text(NO_FILE)


def cases():
    """Yield (arguments, stdin, exit code, exact stdout or, on failure, stderr)."""
    for name, (options, _) in COMMANDS.items():
        command, data = name.split(), INPUTS.get(name, TABLE)
        for args, output in WORKING[name]:
            yield [*command, *args], gzip.compress(data) if "--gzip" in args else data, 0, output
        # The missing file shows that the option is rejected before opening it.
        for option in SPELLINGS:
            if option not in options.split():
                yield [*command, "missing", option], b"", 2, text(UNKNOWN)
        if name not in NAMED:
            for file in ["--json", "--gzip", "-f"]:
                yield [*command, "--", file], b"", 3, text(f"{file}: {NOT_FASTQ}")
            continue
        args, output = NAMED[name]
        for file in ["--json", "--gzip", "-f"]:
            yield [name, *args, "--", file], b"", 0, output

    # Required options are checked before opening the file, too.
    yield ["filter", "missing"], b"", 2, text("filter requires --where EXPR")
    yield ["select", "missing"], b"", 2, text("select requires --columns LIST")
    yield from sort_cases()

    # --json applies to earlier usage errors too, but not from after --.
    for name in REPORTS:
        command = name.split()
        yield [*command, "--json", "missing", "--bad"], b"", 2, usage_json(UNKNOWN)
        yield [*command, "missing", "--bad", "--json"], b"", 2, usage_json(UNKNOWN)
        yield [*command, "missing", "--bad", "--", "--json"], b"", 2, text(UNKNOWN)
    yield (["inspect", "missing", "extra", "--json"], b"", 2,
           usage_json("expected at most one file"))

    # The whole list is checked before opening, even after a valid or unknown entry.
    for columns in [",", "1,", "nope,,1", "k,0", "1,-2", f"1,{2**64}"]:
        for file in ["-", "table", "missing"]:
            yield ["select", "-d", "|", "-c", columns, file], TABLE, 2, text(MALFORMED)
    # Only the data can show that a well-formed list does not fit it.
    for columns, message in [("nope", "unknown column name: nope"),
                             ("k,nope,1", "unknown column name: nope"),
                             ("1,3", "missing column at column 3")]:
        args = ["select", "-d", "|", "-c", columns]
        yield args, TABLE, 3, text(f"stdin: line 1: {message}")
        yield [*args, "table"], b"", 3, text(f"table: line 1: {message}")
        yield [*args, "missing"], b"", 4, text(NO_FILE)
    yield ["select", "--header", "-c", "1"], b"", 3, text("stdin: line 1: expected a header row")


def run(args, data, cwd):
    p = subprocess.run([bx, *args], input=data, capture_output=True, cwd=cwd, timeout=60)
    return p.returncode, p.stdout, p.stderr


def check(case, cwd):
    args, data, code, output = case
    actual = run(args, data, cwd)
    expected = (code, b"", output) if code else (code, output, b"")
    return None if actual == expected else f"{args}\n  expected {expected}\n  actual   {actual}"


def check_tables():
    """The tables must agree with each other before they can judge bx."""
    assert set(re.findall(r"(?<![\w-])--?[a-z][a-z-]*", "\n".join(HELP))) == {*SPELLINGS, "--version"}
    assert set(WORKING) == set(NAMED) | {"fastq stats"} == set(COMMANDS)
    for name, (options, _) in COMMANDS.items():
        used = {arg for args, _ in WORKING[name] for arg in args if arg.startswith("-")}
        assert used == set(options.split()), (name, used)


def check_help(cwd):
    code, out, err = run(["--help"], b"", cwd)
    assert code == 0 and not err, (code, err)
    lines = [line for line in out.decode().splitlines() if line.startswith("  ")]
    # A syntax that does not fit its column has its description on the next line.
    lines = [line for line in lines if line[:36].strip()]
    syntax = [(line if len(line) < 40 else line[:36]).strip() for line in lines]
    assert syntax == HELP, "\n".join(difflib.unified_diff(HELP, syntax, "expected", "bx --help", lineterm=""))
    for line, option in zip(lines, syntax):
        assert NOTES.get(option, "") in line[36:], line


def check_discovery(cwd):
    code, out, err = run(["commands", "--json"], b"", cwd)
    assert code == 0 and not err, (code, err)
    expected = [dict(name=name, options=options.split(), output=output)
                for name, (options, output) in COMMANDS.items()]
    actual = json.loads(out)
    assert actual == dict(schema_version=1, commands=expected), f"bx commands --json differs: {actual}"


def main():
    check_tables()
    with tempfile.TemporaryDirectory() as d:
        for file, data in [("table", TABLE), ("--json", COLUMN), ("--gzip", COLUMN), ("-f", COLUMN)]:
            Path(d, file).write_bytes(data)
        # A few at a time: sanitized launches are slow, but mostly independent.
        with ThreadPoolExecutor(4) as pool:
            failures = [failure for failure in pool.map(lambda case: check(case, d), cases()) if failure]
        for surface in [check_help, check_discovery]:
            try:
                surface(d)
            except AssertionError as error:
                failures.append(str(error))
    if failures:
        sys.exit("\n".join(failures) + f"\n{len(failures)} CLI usage checks failed")
    print("CLI usage tests passed")


main()
