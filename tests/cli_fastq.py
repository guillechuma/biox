"""Check bx fastq stats against the model of tests/fastq_model.py, and how it fails.

Usage: python3 tests/cli_fastq.py PATH_TO_BX PATH_TO_CLI_FENV. tests/fastq.c covers
every cause in the library, tests/cli_usage.py most usage errors, and tests/alloc.c
failed allocations, reads and a failed close.
"""
import errno
import gzip
import json
import math
import os
import random
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

if not __debug__:
    sys.exit("cli_fastq.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")
sys.dont_write_bytecode = True

from fastq_model import parse, random_file, summarize  # noqa: E402

bx, fenv = [str(Path(arg).resolve()) for arg in sys.argv[1:3]]
TIMEOUT = 60  # only bounds hangs
WRAPPED = "; FASTQ with wrapped lines is not supported"
RNA = "; use --alphabet rna for RNA"
ONE = b"@a\nA\n+\nI\n"


def run(args, data=b"", program=bx, shell=None, **options):
    """shell is a redirection that sh applies first."""
    command = [program, "fastq", "stats", *args]
    if shell:
        command = ["/bin/sh", "-c", f'exec "$@" {shell}', "sh", *command]
    if "stdin" not in options:
        options["input"] = data
    p = subprocess.run(command, stderr=subprocess.PIPE, timeout=TIMEOUT,
                       **{"stdout": subprocess.PIPE, **options})
    return p.returncode, p.stdout, p.stderr


def report(reads, as_json):
    values = summarize(reads)
    error = values["mean_error"]
    values["mean_quality"] = None if error is None else -10 * math.log10(error)

    def show(name, value):
        if value is None:
            return "null" if as_json else "NA"
        if name == "mean_quality":
            return "%.2f" % abs(value)  # only an error of 1 gives a negative sign
        return str(value) if isinstance(value, int) else ("%.17g" if as_json else "%.15g") % value

    shown = [(name, show(name, value)) for name, value in values.items()]
    if as_json:
        return ('{"schema_version":1,' + ",".join(f'"{n}":{v}' for n, v in shown) + "}\n").encode()
    return "".join(f"{n:<15}{v}\n" for n, v in shown).encode()


def failure(code, message, record=None, line=None, as_json=False, source="stdin"):
    if as_json:
        where = f',"record":{record},"line":{line}' if record else ""
        return ('{"schema_version":1,"error":{"code":%d,"message":"%s"%s}}\n' % (code, message, where)).encode()
    where = f"record {record}, line {line}: " if record else ""
    return f"bx: {source}: {where}{message}\n".encode()


def check_ways(data, alphabet, expected):
    """File, pipe and gzip give the same bytes, as text and JSON."""
    options = [] if alphabet == "dna" else ["--alphabet", alphabet]
    half = len(data) // 2
    packed = gzip.compress(data[:half]) + gzip.compress(data[half:])
    with tempfile.TemporaryDirectory() as d:
        Path(d, "plain").write_bytes(data)
        Path(d, "packed").write_bytes(packed)
        for as_json in [False, True]:
            args = options + ["--json"] * as_json
            out = report(expected, as_json)
            for actual in [run([*args, "plain"], cwd=d), run(args, data), run([*args, "--gzip", "packed"], cwd=d),
                           run([*args, "--gzip", "-"], packed)]:
                assert actual == (0, out, b""), (args, data[:200], actual, out)
            if as_json:
                json.loads(out)


def check_reports(pool):
    rng = random.Random(11)
    files = [(b"", "dna"), (b"@r\n\n+\n\n", "dna"), (b"@r\nNN\n+\n!!\n", "dna"), (b"@r\nACGT\n+\n~~~~", "dna"),
             (b"@r\r\nacgun\r\n+\r\nI5!+@\r\n", "rna")]
    for _ in range(12):
        alphabet = rng.choice(["dna", "rna"])
        files.append((random_file(rng, alphabet, 200), alphabet))
    # Longer than every buffer: many reads, and one read that spans several.
    reads = [(b"read%d" % i, b"x", bytes(rng.choices(b"ACGTN", k=rng.randint(0, 150)))) for i in range(4000)]
    reads.append((b"long", b"", bytes(rng.choices(b"ACGTacgt", k=300000))))
    files.append((b"".join(b"@%s %s\n%s\n+\n%s\n" % (*read, bytes(rng.choices(range(33, 127), k=len(read[2]))))
                           for read in reads), "dna"))
    jobs = []
    for data, alphabet in files:
        expected, (cause, *_) = parse(data, alphabet)
        assert cause == "NONE"
        jobs.append(pool.submit(check_ways, data, alphabet, expected))
    return jobs


def check_examples():
    """Values worked out by hand, not by the model."""
    data = b"@r\n" + b"ACGTN" * 20 + b"\n+\n" + b"#" * 50 + b"I" * 50 + b"\n"
    values = json.loads(run(["--json"], data)[1])
    assert list(values) == ["schema_version", "records", "letters", "shortest", "longest", "mean_length", "n50",
                            "gc", "other_letters", "lowest_score", "highest_score", "q20", "q30", "mean_error",
                            "mean_quality"]
    assert (values["mean_quality"], values["gc"], values["other_letters"]) == (5.01, 0.5, 20)
    for quality, shown in [(b"!", b"0.00"), (b"~", b"93.00"), (b"I", b"40.00")]:
        out = run([], b"@r\nA\n+\n%s\n" % quality)[1]
        assert out.endswith(b"mean_quality   " + shown + b"\n"), out  # never -0.00


MALFORMED = [  # data after one good read, line, message
    (b"r\nA\n+\nI\n", 5, "expected a record starting with @ (FASTQ) or > (FASTA)"),
    (b"\n", 5, "expected a record starting with @ (FASTQ) or > (FASTA)"),
    (b"@ r\nA\n+\nI\n", 5, "empty sequence name"),
    (b"@r\rA\r+\rI\r", 5, "carriage return in a title or + line"),
    (b"@r\nA\n+r\r.\nI\n", 7, "carriage return in a title or + line"),
    (b"@r\nAUT\n+\nIII\n", 6, "byte outside the sequence alphabet" + RNA),
    (b"@r\nAut\n+\nIII\n", 6, "byte outside the sequence alphabet" + RNA),
    (b"@r\nA-U\n+\nIII\n", 6, "byte outside the sequence alphabet"),
    (b"@r\nAC\nGT\n+\nIIII\n", 7, "expected a line starting with +" + WRAPPED),
    (b"@r\nA\n+s\nI\n", 7, "name after + differs from the title"),
    (b"@r\nAC\n+\nI \n", 8, "quality byte outside ! to ~"),
    (b"@r\nAC\n+\nI\nI\n", 8, "sequence and quality lengths differ" + WRAPPED),
    (b"@r\nAC\n+\n", 7, "file ends inside a record"),
]


def check_malformed(data, line, message, alphabet):
    data = ONE + data
    with tempfile.TemporaryDirectory() as d:
        Path(d, "x").write_bytes(data)
        for as_json in [False, True]:
            args = ["--alphabet", alphabet] + ["--json"] * as_json
            for source, actual in [("x", run([*args, "x"], cwd=d)), ("stdin", run(args, data)),
                                   ("stdin", run([*args, "--gzip"], gzip.compress(data)))]:
                expected = 3, b"", failure(3, message, 2, line, as_json, source)
                assert actual == expected, (args, data, actual, expected)


def check_damaged_gzip():
    """No record or line, and no report."""
    good = ONE * 9000
    one = gzip.compress(good)
    for data, message in [(one[:-1], "truncated compressed input"), (one[:len(one) // 2], "truncated compressed input"),
                          (b"", "truncated compressed input"), (good, "corrupt compressed input"),
                          (one[:-8] + bytes([one[-8] ^ 1]) + one[-7:], "corrupt compressed input")]:
        for as_json in [False, True]:
            actual = run(["--gzip"] + ["--json"] * as_json, data)
            assert actual == (3, b"", failure(3, message, as_json=as_json)), (message, actual)
    # A bad read can be reported before later damage.
    actual = run(["--gzip"], gzip.compress(b"x\n") + b"junk")
    assert actual[0] == 3 and b"record 1, line 1" in actual[2], actual
    # Without the flag nothing is detected.
    assert b"record 1, line 1" in run([], one)[2]


def check_usage():
    def text(message):
        return f"bx: {message}\n".encode()

    def start(*args):
        p = subprocess.run([bx, "fastq", *args], capture_output=True, stdin=subprocess.DEVNULL, timeout=TIMEOUT)
        return p.returncode, p.stdout, p.stderr

    command = text("expected bx fastq stats; see bx --help")
    for args in [[], ["stat"], ["--json"], ["reads.fq"], ["--", "stats"]]:
        assert start(*args) == (2, b"", command), args
    usage = subprocess.run([bx, "--help"], capture_output=True, timeout=TIMEOUT).stdout
    assert start("--help") == start("stats", "--help") == start("stats", "missing", "--help") == (0, usage, b"")
    # All of these come before opening the file.
    alphabet = "expected dna or rna after --alphabet"
    for args in [["missing", "--alphabet"], *[["--alphabet", name, "missing"] for name in
                 ["", "DNA", "protein", "any", "d", "dnarna", "--json"]], ["--alphabet", "x", "--alphabet", "dna"]]:
        as_json = "--json" in args
        message = failure(2, alphabet, as_json=True) if as_json else text(alphabet)
        assert run(args) == (2, b"", message), args
    assert run(["a", "b", "--json"]) == (2, b"", failure(2, "expected at most one file", as_json=True))
    # The last of several is used.
    assert run(["--alphabet", "dna", "--alphabet", "rna"], b"@r\nU\n+\nI\n")[0] == 0


def check_environment():
    """Unsupported rounding is found before opening the input."""
    message = "round-to-nearest floating-point mode required"
    for args in [["missing"], []]:
        assert run(args, ONE, program=fenv) == (1, b"", f"bx: {message}\n".encode())
    assert run(["--json", "missing"], program=fenv) == (1, b"", failure(1, message, as_json=True))


def check_io():
    """Failures of the system exit 4, and the input file is never written."""
    with tempfile.TemporaryDirectory() as d:
        Path(d, "x").write_bytes(ONE)
        for flags, data in [([], ONE), (["--gzip"], gzip.compress(ONE))]:
            Path(d, "x").write_bytes(data)
            code, out, err = run([*flags, "missing"], cwd=d)
            assert (code, out) == (4, b"") and err.startswith(b"bx: cannot open input (missing): "), err
            # Reading a directory fails after it was opened.
            expected = f"bx: cannot read input (.): {os.strerror(errno.EISDIR)}\n".encode()
            assert run([*flags, "."], cwd=d) == (4, b"", expected)
            code, out, err = run([*flags, "--json", "."], cwd=d)
            assert (code, out, json.loads(err)) == (4, b"", dict(schema_version=1, error=dict(
                code=4, message="cannot read input", errno=errno.EISDIR)))
            code, out, err = run(flags, shell="<&-")
            assert (code, out) == (4, b"") and b"cannot read input (stdin)" in err, err
            code, out, err = run([*flags, "x"], shell=">&-", cwd=d)
            assert (code, out) == (4, b"") and b"cannot write stdout" in err, err
            with open(os.devnull, "rb") as unwritable:
                code, _, err = run([*flags, "x"], cwd=d, stdout=unwritable)
            assert code == 4 and b"cannot write stdout" in err, err
            code, out, err = run([*flags, "x"], shell=">> x", cwd=d)
            assert (code, out) == (4, b"") and b"input and output are the same file (x)" in err, err
            assert Path(d, "x").read_bytes() == data


def main():
    with ThreadPoolExecutor(4) as pool:
        jobs = check_reports(pool)
        jobs += [pool.submit(check_malformed, *row, "dna") for row in MALFORMED]
        # A T in RNA has no hint, and neither has a U that is not the first bad byte.
        jobs.append(pool.submit(check_malformed, b"@r\nAT\n+\nII\n", 6, "byte outside the sequence alphabet", "rna"))
        jobs += [pool.submit(check) for check in [check_examples, check_damaged_gzip, check_usage,
                                                  check_environment, check_io]]
        for job in jobs:
            job.result()
    print("CLI FASTQ tests passed")


main()
