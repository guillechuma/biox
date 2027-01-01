"""Check bx sort against the model of tests/sort_model.py, and how it fails.

Usage: python3 tests/cli_sort.py PATH_TO_BX PATH_TO_CLI_FENV. Usage errors are in
tests/cli_usage.py, failed allocations and a failed close in tests/alloc.c.
"""
import errno
import gzip
import os
import random
import re
import signal
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

if not __debug__:
    sys.exit("cli_sort.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")
sys.dont_write_bytecode = True

from sort_model import content, join, number, order, text  # noqa: E402

bx, fenv = [str(Path(arg).resolve()) for arg in sys.argv[1:3]]
TIMEOUT = 60  # only bounds hangs
OPTIONS = {(False, False): "--text", (True, False): "--number",
           (False, True): "--text-desc", (True, True): "--number-desc"}
WAYS = ["file", "stdin", "-", "gzip file", "gzip stdin"]


def run(args, data=b"", program=bx, shell=None, **options):
    """shell is what sh does first, such as closing a descriptor."""
    command = [program, "sort", *args]
    if shell:
        command = ["/bin/sh", "-c", shell, "sh", *command]
    if "stdin" not in options:
        options["input"] = data
    p = subprocess.run(command, stderr=subprocess.PIPE, timeout=TIMEOUT,
                       **{"stdout": subprocess.PIPE, **options})
    return p.returncode, p.stdout, p.stderr


def fails(args, code, message, data=b"", **options):
    actual = run(args, data, **options)
    expected = code, b"", b"bx: %s\n" % message.encode()
    assert actual == expected, (args, actual, expected)


def environment(**changes):
    env = {k: v for k, v in os.environ.items() if k != "TMPDIR"}
    return {**env, **changes}


def sort_ways(args, data, way, folder):
    if "file" in way:
        path = Path(folder, "gz" if "gzip" in way else "plain")
        path.write_bytes(gzip.compress(data) if "gzip" in way else data)
        args, data = [*args, str(path)], b""
    elif "gzip" in way:
        data = gzip.compress(data)
    elif way == "-":
        args = [*args, "-"]
    return run([*args, "--gzip"] if "gzip" in way else args, data)


def random_case(rng, rows):
    """Return options without --memory, the input and the model's output."""
    width = rng.randint(1, 4)
    numeric = [rng.random() < 0.5 for _ in range(width)]
    delimiter = rng.choice([b"\t", b",", b"|"])
    missing = rng.choice([b"NA", b"NA", b"-", b""])
    crlf = rng.random() < 0.3
    lines = []
    for _ in range(rows):
        fields = [number(rng, missing) if n else text(rng, missing, 40) for n in numeric]
        lines.append(delimiter.join(fields) + (b"\r\n" if crlf and rng.random() < 0.9 else b"\n"))
    if lines and rng.random() < 0.5 and content(lines[-1]):
        lines[-1] = content(lines[-1])
    keys = [(rng.randrange(width), rng.random() < 0.5) for _ in range(rng.randint(1, 4))]
    keys = [(column, numeric[column] and rng.random() < 0.8, down) for column, down in keys]

    header = rng.random() < 0.5
    top = [delimiter.join(b"c%d" % i for i in range(width)) + b"\n"] if header else []
    options = []
    for column, as_number, down in keys:
        named = header and rng.random() < 0.5
        options.append([OPTIONS[as_number, down], f"c{column}" if named else str(column + 1)])
    others = [["--header"]] if header else []
    if delimiter != b"\t" or rng.random() < 0.2:
        others.append([rng.choice(["-d", "--delimiter"]), delimiter.decode()])
    if missing != b"NA" or rng.random() < 0.2:
        others.append(["--missing", missing.decode()])
    for other in others:  # only the order of the keys matters
        options.insert(rng.randint(0, len(options)), other)
    return sum(options, []), b"".join(top + lines), join(top + order(lines, keys, delimiter, missing))


def check_model(number_of):
    rng = random.Random(number_of)
    args, data, expected = random_case(rng, rng.choice([0, 1, 2, 3, 13, 60, 300]))
    with tempfile.TemporaryDirectory() as d:
        for way in rng.sample(WAYS, 2):
            memory = rng.choice([[], ["--memory", "1M"], ["--memory", "3000K"]])
            actual = sort_ways([*args, *memory], data, way, d)
            assert actual == (0, expected, b""), (number_of, way, args, memory, actual[0], actual[2])


def check_memory(number_of):
    """The same output whether or not the rows fit."""
    args, data, expected = random_case(random.Random(number_of), 14000)
    with tempfile.TemporaryDirectory() as d:
        for memory, way in [("1M", "stdin"), ("1500000", "gzip file"), ("256M", "file")]:
            actual = sort_ways([*args, "--memory", memory, "--temp-dir", d], data, way, d)
            assert actual == (0, expected, b""), (number_of, args, memory, actual[0], actual[2])
        assert set(os.listdir(d)) == {"gz", "plain"}


def check_passes():
    """Each key takes 16 bytes per row, so many keys need little input. At 1 MiB
    this makes about 110 runs, and one merge takes about 8 of them."""
    rng = random.Random(3)
    lines = [b"%d\t%d\n" % (rng.randrange(30), i) for i in range(1000)]
    expected = b"".join(order(lines, [(0, False, True)], b"\t", b"NA"))
    for memory in ["1M", "4M", "256M"]:
        with tempfile.TemporaryDirectory() as d:
            actual = run(["--memory", memory, "--temp-dir", d, *["--text-desc", "1"] * 6000],
                         b"".join(lines))
            assert actual == (0, expected, b""), (memory, actual[0], actual[2])
            assert not os.listdir(d)


def check_examples():
    """Choices that the random tables might not show clearly."""
    for args, data, expected in [
            # Missing last in both directions, for text too, unless told otherwise.
            (["--text", "1"], b"NA\nb\n\na\n", b"a\nb\nNA\n\n"),
            (["--text-desc", "1"], b"NA\nb\n\na\n", b"b\na\nNA\n\n"),
            (["--text", "1", "--missing", ""], b"NA\nb\n\na\n", b"NA\na\nb\n\n"),
            (["--number-desc", "1", "--missing", "."], b".\n2\n10\n", b"10\n2\n.\n"),
            # Equal numbers keep their order; integers are exact.
            (["--number", "1"], b"01\n1.0\n1\n0\n", b"0\n01\n1.0\n1\n"),
            (["--number", "1"], b"9007199254740993\n9007199254740992\n", b"9007199254740992\n9007199254740993\n"),
            (["--text", "1"], b"b\0\nb\nB\n\xff\n", b"B\nb\nb\0\n\xff\n"),
            # The order of the options, not of their kinds, ranks the keys.
            (["--number", "2", "--text", "1"], b"b\t1\na\t2\na\t1\n", b"a\t1\nb\t1\na\t2\n"),
            (["--text", "1", "--number", "2"], b"b\t1\na\t2\na\t1\n", b"a\t1\na\t2\nb\t1\n"),
            # A line ending is added only when a row follows, and suits its content.
            (["--text", "1"], b"b\r\na", b"a\nb\r\n"),
            (["--text", "1"], b"b\na\r", b"a\r\r\nb\n"),
            (["--text", "1", "--header"], b"x", b"x"),
            (["--text", "1"], b"", b"")]:
        assert run(args, data) == (0, expected, b""), (args, data, run(args, data))


def check_input_errors(root):
    """Exact messages. fails() also checks that stdout is empty."""
    for args, data, message in [
            (["--number", "2"], b"a\t1\nb\tx\n", "line 2, column 2: invalid number"),
            (["--number", "2"], b"a\t18446744073709551616\n", "line 1, column 2: arithmetic overflow"),
            (["--number", "1"], b"1e999\n", "line 1, column 1: value outside floating-point range"),
            (["--text", "1"], b"a\tb\nc\n", "line 2: inconsistent row width (expected 2 fields, found 1)"),
            (["--text", "3"], b"a\tb\n", "line 1: missing column at column 3"),
            (["--text", "1", "--header", "--text", "z"], b"a\tb\n", "line 1: unknown column name: z"),
            (["--text", "1", "--header"], b"", "line 1: expected a header row"),
            (["--text", "1", "--header"], b"a\ta\n", "line 1: duplicate column name at column 2"),
            (["--text", "1", "--gzip"], b"plain", "corrupt compressed input"),
            (["--text", "1", "--gzip"], gzip.compress(b"b\na\n")[:-1], "truncated compressed input")]:
        fails(args, 3, "stdin: " + message, data)
    # A bad row at the end of input that did not fit in memory.
    folder = root / "late"
    folder.mkdir()
    fails(["--number", "1", "--memory", "1M", "--temp-dir", str(folder)], 3,
          "stdin: line 40001, column 1: invalid number", b"1\n" * 40000 + b"x\n")
    assert not os.listdir(folder)

    # The longest row is documented in biox.h.
    longest = 2**19 - 50176 - 20
    args = ["--text", "1", "--memory", "1M"]
    advice = "row too long for the memory limit; use a larger --memory"
    row = b"x" * (longest - 1) + b"\n"
    assert run(args, b"y\n" + row) == (0, row + b"y\n", b"")
    fails(args, 1, f"stdin: line 2: {advice}", b"y\nx" + row)
    fails([*args, "--header"], 1, f"stdin: line 1: {advice}", b"x" + row)
    assert run(["--text", "1"], b"y\nx" + row)[0] == 0

    fails(["--text", "1", "missing"], 4,
          f"cannot open input (missing): {os.strerror(errno.ENOENT)}", cwd=root)
    fails(["--text", "1", "."], 4, f"cannot read input (.): {os.strerror(errno.EISDIR)}", cwd=root)
    (root / "-file").write_bytes(b"b\na\n")
    assert run(["--text", "1", "--", "-file"], cwd=root) == (0, b"a\nb\n", b"")

    # Downward rounding is refused before reading, but only numbers need rounding.
    with open(root / "-file", "rb") as stream:
        fails(["--number", "1"], 1, "round-to-nearest floating-point mode required",
              program=fenv, stdin=stream)
        assert os.lseek(stream.fileno(), 0, os.SEEK_CUR) == 0
        assert run(["--text", "1"], program=fenv, stdin=stream) == (0, b"a\nb\n", b"")


SPILLS = b"".join(b"%d\n" % (i * 7919 % 100003) for i in range(40000))
SMALL_FILES = """ulimit -f 16; trap '' XFSZ; exec "$@" """  # a full disk, for regular files


def check_temporary(root):
    missing, usable = str(root / "nowhere"), root / "usable"
    usable.mkdir()
    ordered = b"".join(sorted(SPILLS.splitlines(True), key=int))
    args = ["--number", "1", "--memory", "1M"]

    def refused(folder, error, *more, env):
        shell = SMALL_FILES if error == errno.EFBIG else None
        fails([*args, *more], 4, f"cannot use temporary storage ({folder}): {os.strerror(error)}; "
              "try another --temp-dir", SPILLS, env=env, shell=shell)

    # Which directory is used shows in the message.
    refused(missing, errno.ENOENT, env=environment(TMPDIR=missing))
    refused(missing, errno.ENOENT, "--temp-dir", missing, env=environment(TMPDIR=str(usable)))
    refused("/tmp", errno.EFBIG, env=environment())
    refused("/tmp", errno.EFBIG, env=environment(TMPDIR=""))
    refused(usable, errno.EFBIG, env=environment(TMPDIR=str(usable)))
    (root / "plain").write_bytes(b"")
    refused(root / "plain", errno.ENOTDIR, "--temp-dir", str(root / "plain"), env=environment())
    for env, more in [({"TMPDIR": missing}, ["--temp-dir", str(usable)]), ({"TMPDIR": str(usable)}, []),
                      ({"TMPDIR": ""}, []), ({}, [])]:
        assert run([*args, *more], SPILLS, env=environment(**env)) == (0, ordered, b""), (env, more)
    # A directory that is not needed is not looked at.
    assert run([*args, "--temp-dir", missing], b"2\n1\n") == (0, b"1\n2\n", b"")
    assert not os.listdir(usable)


def check_output(root):
    folder, source, sink = root / "output", root / "input", root / "sink"
    folder.mkdir()
    source.write_bytes(SPILLS)
    args = ["--number", "1", "--memory", "1M", "--temp-dir", str(folder)]

    def unwritten(error, data=SPILLS, **options):
        actual = run(args, data, **options)
        message = f"bx: cannot write stdout (stdout): {os.strerror(error)}\n".encode()
        assert (actual[0], actual[2]) == (4, message) and not os.listdir(folder), (options, actual)

    # Without a check, the temporary file would take the place of stdout.
    unwritten(errno.EBADF, shell='exec "$@" >&-')
    unwritten(errno.EBADF, shell=f'exec "$@" "{source}" <&- >&-')
    fails(args, 4, f"cannot read input (stdin): {os.strerror(errno.EBADF)}", shell='exec "$@" <&-')
    # Little output fails only when it is flushed.
    with open(os.devnull, "rb") as unwritable:
        for data in [b"2\n1\n", SPILLS]:
            unwritten(errno.EBADF, data, stdout=unwritable)
    with open(sink, "wb") as limited:
        unwritten(errno.EFBIG, SPILLS[:60000], stdout=limited, shell=SMALL_FILES)
    if os.path.exists("/dev/full"):
        with open("/dev/full", "wb") as full:
            for data in [b"2\n1\n", SPILLS]:
                unwritten(errno.ENOSPC, data, stdout=full)

    for disposition in [signal.SIG_DFL, signal.SIG_IGN]:
        read, write = os.pipe()
        os.close(read)
        try:
            options = dict(stdout=write, restore_signals=False,
                           preexec_fn=lambda: signal.signal(signal.SIGPIPE, disposition))
            if disposition == signal.SIG_IGN:
                unwritten(errno.EPIPE, **options)
            else:
                assert run(args, SPILLS, **options) == (-signal.SIGPIPE, None, b"")
        finally:
            os.close(write)
    assert not os.listdir(folder)


def check_kill(root):
    """Kill a sort whose input is still open, after it has used a file."""
    folder = root / "killed"
    folder.mkdir()
    os.utime(folder, (0, 0))
    with subprocess.Popen([bx, "sort", "--number", "1", "--memory", "1M", "--temp-dir", str(folder)],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        try:
            p.stdin.write(SPILLS)
            p.stdin.flush()
            deadline = time.monotonic() + TIMEOUT
            while not folder.stat().st_mtime or os.listdir(folder):
                assert time.monotonic() < deadline and p.poll() is None, "no temporary file"
                time.sleep(0.01)
        finally:
            p.kill()
        assert p.stdout.read() == b"" and p.wait() == -signal.SIGKILL
    assert not os.listdir(folder)


def check_guide(root):
    """Run the first example in docs/cli.md as it stands."""
    guide = Path(__file__).resolve().parent.parent.joinpath("docs/cli.md").read_text(encoding="utf-8")
    section = guide.split("\n## Sort rows\n")[1].split("\n## ")[0]
    blocks = re.findall(r"^```(\w+)\n(.*?)^```$", section, re.M | re.S)
    assert [language for language, _ in blocks[:2]] == ["sh", "text"], blocks
    (root / "bx").symlink_to(bx)
    p = subprocess.run(["/bin/sh", "-c", blocks[0][1]], cwd=root, capture_output=True, timeout=TIMEOUT)
    assert (p.returncode, p.stdout.decode(), p.stderr) == (0, blocks[1][1], b""), p


def main():
    with tempfile.TemporaryDirectory() as d, ThreadPoolExecutor(4) as pool:
        root = Path(d)
        jobs = [pool.submit(check_memory, i) for i in range(4)]
        jobs += [pool.submit(check, *args) for check, args in [
            (check_passes, []), (check_examples, []), (check_input_errors, [root]),
            (check_temporary, [root]), (check_kill, [root]), (check_guide, [root])]]
        jobs += [pool.submit(check_model, i) for i in range(100)]
        for job in jobs:
            job.result()
        check_output(root)  # alone: it changes signals between fork and exec
    print("CLI sort tests passed")


main()
