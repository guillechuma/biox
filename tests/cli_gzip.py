"""Check bx --gzip: the same results as for the uncompressed input, or an error.

Usage: python3 tests/cli_gzip.py PATH_TO_BX. Python's gzip and zlib modules
build all input. tests/gzip_cases.py covers the format in more detail.
A sanitized launch can take a second, so options and inputs are not all crossed.
"""
import gzip
import json
import os
import struct
import subprocess
import sys
import tempfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

if not __debug__:
    sys.exit("cli_gzip.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")

bx = str(Path(sys.argv[1]).resolve())
TIMEOUT = 60  # only bounds hangs

REPORTS = [
    ["inspect"], ["freq", "--header", "-c", "kind"], ["stats", "--header", "-c", "3"],
    ["stats", "--header", "-c", "n", "--group-by", "kind"], ["schema", "--header"], ["validate"],
]
STREAMS = [
    ["head", "-n", "1000000"], ["filter", "--header", "--where", "n >= 4"], ["select", "-c", "n,kind"],
]
OTHERS = [  # further paths through the same commands
    ["freq"], ["freq", "-c", "2"], ["stats", "--header", "-c", "n", "--sample"], ["schema"],
    ["validate", "--header"], ["filter", "--where", "2 != 'a'"], ["select", "-c", "3,1"],
]
JSON = [args + ["--json"] for args in REPORTS]


def block(plain):
    """One BGZF block, or the marker that ends BGZF input."""
    z = zlib.compressobj(6, zlib.DEFLATED, -15)
    body = z.compress(plain) + z.flush()
    return (b"\x1f\x8b\x08\x04\0\0\0\0\0\xff\6\0BC\2\0" + struct.pack("<H", len(body) + 25) +
            body + struct.pack("<II", zlib.crc32(plain), len(plain)))


def blocks(plain):
    return b"".join(block(plain[i:i + 65280]) for i in range(0, len(plain), 65280))


def members(plain):
    """Boundaries fall inside lines, and some members are empty."""
    step = len(plain) // 3 + 1
    return gzip.compress(b"") + b"".join(gzip.compress(plain[i:i + step]) + gzip.compress(b"")
                                         for i in range(0, len(plain), step))


ENCODINGS = {"gzip": gzip.compress, "members": members, "bgzf": lambda plain: blocks(plain) + block(b"")}

SMALL = b"id\tkind\tn\nr1\ta\t4\r\nr2\tb\tNA\nr3\ta\t-1.5\nr4\t\t7"
LARGE = b"id\tkind\tn\n" + b"".join(b"row%d\tk%d\t%d\n" % (i, i * i % 7, i * 7919 % 1009)
                                  for i in range(12000))
INPUTS = {
    "small": SMALL,
    "large": LARGE,
    "empty": b"",
    "header": b"id\tkind\tn\n",
    "long": b"id\tkind\tn\n" + b"x" * 300000 + b"\ta\t5\nr2\tb\t6",
    # The diagnostics name rows, so they must match too.
    "bad number": LARGE + b"last\ta\tfour\nr\tb\t5\n",
    "bad width": LARGE + b"last\ta\nr\tb\t5\n",
    "bad header": b"id\tid\tn\nr1\ta\t4\n",
}


def run(args, data=b"", cwd=None, **options):
    if "stdin" not in options:
        options["input"] = data
    p = subprocess.run([bx, *args], stderr=subprocess.PIPE, cwd=cwd, timeout=TIMEOUT,
                       **{"stdout": subprocess.PIPE, **options})
    return p.returncode, p.stdout, p.stderr


def failure(message, name, as_json):
    if as_json:
        return b'{"schema_version":1,"error":{"code":3,"message":"%s"}}\n' % message
    return b"bx: %s: %s\n" % (name, message)


def short(result):
    return tuple(part[:300] if isinstance(part, bytes) else part for part in result)


def same(args, name, plain, root):
    """The files share a name, so even diagnostics must be identical."""
    code, out, err = expected = run([*args, "x"], cwd=root / "plain" / name)
    piped = code, out, err.replace(b"bx: x:", b"bx: stdin:")
    for encoding, encode in ENCODINGS.items():
        if encoding != "members" or name == "small":
            actual = run([*args, "--gzip", "x"], cwd=root / encoding / name)
            assert actual == expected, (args, name, encoding, short(actual), short(expected))
        if encoding == "members" or name == "small":
            stdin = ["-"] if args in STREAMS else []
            actual = run([*args, "--gzip", *stdin], encode(plain))
            assert actual == piped, (args, name, encoding, short(actual), short(piped))


def damaged():
    """Yield (name, bytes, plain bytes, message). Each error follows some output."""
    truncated, corrupt = b"truncated compressed input", b"corrupt compressed input"
    for size, plain in [("small", SMALL), ("large", LARGE)]:
        one, bgzf = gzip.compress(plain), blocks(plain)
        yield f"{size} cut data", one[:len(one) * 2 // 3], plain, truncated
        yield f"{size} without marker", bgzf, plain, truncated
        yield f"{size} checksum", one[:-8] + bytes([one[-8] ^ 1]) + one[-7:], plain, corrupt
        if plain == LARGE:
            continue
        yield f"{size} cut", one[:-1], plain, truncated
        yield f"{size} next member cut", one + one[:7], plain, truncated
        yield f"{size} trailing zeros", one + b"\0" * 512, plain, corrupt
        yield f"{size} block size", bgzf[:16] + bytes([bgzf[16] ^ 1]) + bgzf[17:] + block(b""), plain, corrupt
    yield "no bytes", b"", b"", truncated
    yield "not gzip", SMALL, b"", corrupt


def fails(args, name, data, plain, message, from_file, root):
    if from_file:
        code, out, err = run([*args, "--gzip", "x"], cwd=root / name)
    else:
        code, out, err = run([*args, "--gzip"], data)
    source = b"x" if from_file else b"stdin"
    assert (code, err) == (3, failure(message, source, "--json" in args)), (args, name, code, err)
    if args in STREAMS:
        assert run(args, plain)[1].startswith(out), (args, name, out[:300])
        # Rows before the damage in a long file have been written.
        assert out or len(plain) < len(LARGE), (args, name)
    else:
        assert not out, (args, name, out[:300])


def check_options(root):
    """--gzip works anywhere before --, more than once, and only when given."""
    one = gzip.compress(SMALL)
    for file in ["x.gz", "-x.gz", "--gzip"]:
        (root / file).write_bytes(one)
    (root / "x").write_bytes(SMALL)
    for args in REPORTS + STREAMS:
        expected = run([*args, "x"], cwd=root)
        name, rest = args[0], args[1:]
        for form in [[name, "--gzip", *rest, "x.gz"], [name, *rest, "x.gz", "--gzip"],
                     [name, "--gzip", *rest, "--gzip", "x.gz", "--gzip"],
                     [name, "--gzip", *rest, "--", "-x.gz"], [name, "--gzip", *rest, "--", "--gzip"]]:
            code, out, err = run(form, cwd=root)
            source = form[-1] if "--" in form else "x.gz"
            err = err.replace(b"bx: %s:" % source.encode(), b"bx: x:")
            assert (code, out, err) == expected, (form, code, out, err)
        missing = run([*args, "missing"], cwd=root)
        assert missing[0] == 4 and run([*args, "--gzip", "missing"], cwd=root) == missing, args
        # A usage error comes before opening the file.
        code, out, err = run([*args, "--gzip", "missing", "--bad"], cwd=root)
        assert code == 2 and not out and b"unknown option" in err, (args, code, err)

    # Without the flag, and after --, nothing is detected or decoded.
    raw = dict(schema_version=1, bytes=len(one), newlines=one.count(b"\n"),
               lines=one.count(b"\n") + (not one.endswith(b"\n")))
    for form in [["x.gz"], ["--", "-x.gz"], ["--", "--gzip"]]:
        code, out, err = run(["inspect", "--json", *form], cwd=root)
        assert (code, json.loads(out), err) == (0, raw, b""), (form, code, out, err)
    assert run(["head", "x.gz"], cwd=root) == (0, one[:len(b"".join(one.splitlines(True)[:10]))], b"")


def check_head(root):
    """head stops at its last line and never checks what follows."""
    one = gzip.compress(LARGE)
    bad = one[:-8] + bytes([one[-8] ^ 1]) + one[-7:]
    lines = LARGE.splitlines(True)
    for n in [0, 1, 2, 10, 9000]:
        for data in [one, bad, bad + b"junk", one[:-1], blocks(LARGE)]:
            code, out, err = run(["head", "--gzip", "-n", str(n)], data)
            assert (code, out, err) == (0, b"".join(lines[:n]), b""), (n, code, err)
    assert run(["head", "--gzip"], one)[1] == b"".join(lines[:10])
    # The last line is complete, but asking for one more reaches the damage.
    code, out, err = run(["head", "--gzip", "-n", str(len(lines) + 1)], bad)
    assert (code, out, err) == (3, LARGE, b"bx: stdin: corrupt compressed input\n"), (code, err)
    # Zero lines reads nothing at all.
    assert run(["head", "--gzip", "-n", "0"], b"not gzip") == (0, b"", b"")
    assert run(["head", "--gzip", "-n", "0", "missing"], cwd=root)[0] == 4


def check_live():
    """The producer has flushed the lines but keeps the pipe open."""
    flushed = zlib.compressobj(6, zlib.DEFLATED, 31)
    synced = flushed.compress(b"one\ntwo\nthr") + flushed.flush(zlib.Z_SYNC_FLUSH)
    for data in [synced, block(b"one\n") + block(b"two\nthr"), gzip.compress(b"one\n") + gzip.compress(b"two\n")]:
        with subprocess.Popen([bx, "head", "--gzip", "-n", "2"], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE) as p:
            p.stdin.write(data)
            p.stdin.flush()
            try:
                assert p.wait(timeout=TIMEOUT) == 0 and p.stdout.read() == b"one\ntwo\n"
            finally:
                p.kill()


def check_row_errors():
    """A bad row can be reported before a checksum error that follows it."""
    numbers = b"1\n2\n"
    assert run(["stats", "--gzip"], gzip.compress(numbers)) == run(["stats"], numbers)
    one = gzip.compress(b"1\nx\n2\n")
    bad = one[:-8] + bytes([one[-8] ^ 1]) + one[-7:]
    expected = (3, b"", b"bx: stdin: line 2, column 1: invalid decimal number\n")
    assert run(["stats"], b"1\nx\n2\n") == run(["stats", "--gzip"], bad) == expected


def check_io(root):
    """System errors match the uncompressed command's, code and errno included."""
    (root / "x").write_bytes(SMALL)
    (root / "x.gz").write_bytes(gzip.compress(SMALL))
    shell = ["/bin/sh", "-c"]
    for args in REPORTS + STREAMS + JSON:
        results = []
        for flags, file in [([], "x"), (["--gzip"], "x.gz")]:
            command = [*args, *flags]
            directory = run([*command, "."], cwd=root)
            assert directory[0] == 4 and not directory[1], (command, directory)
            closed = []
            for redirect in ["<&-", ">&-"]:
                p = subprocess.run([*shell, f'exec "$@" {redirect}', "sh", bx, *command,
                                    *([] if redirect == "<&-" else [file])], cwd=root,
                                   stdin=subprocess.DEVNULL, capture_output=True, timeout=TIMEOUT)
                assert p.returncode == 4 and not p.stdout and p.stderr, (command, redirect, p)
                closed.append(p.stderr)
            assert b"read input" in closed[0] and b"write stdout" in closed[1], (command, closed)
            with open(os.devnull, "rb") as unwritable:
                code, _, err = run(command + [file], cwd=root, stdout=unwritable)
            assert code == 4 and b"write stdout" in err, (command, code, err)
            results.append((directory, closed, err))
        assert results[0] == results[1], (args, results)


def main():
    with tempfile.TemporaryDirectory() as d, ThreadPoolExecutor(4) as pool:
        jobs = []
        same_root, bad_root, options = Path(d, "same"), Path(d, "bad"), Path(d, "options")
        options.mkdir()
        for name, plain in INPUTS.items():
            for encoding, encode in [("plain", bytes), *ENCODINGS.items()]:
                folder = same_root / encoding / name
                folder.mkdir(parents=True)
                (folder / "x").write_bytes(encode(plain))
            more = OTHERS + JSON if name in ["small", "bad number"] else []
            jobs += [pool.submit(same, args, name, plain, same_root) for args in REPORTS + STREAMS + more]
        for i, (name, data, plain, message) in enumerate(damaged()):
            (bad_root / name).mkdir(parents=True)
            (bad_root / name / "x").write_bytes(data)
            # Alternate, so that every command and every kind of damage uses both.
            jobs += [pool.submit(fails, args, name, data, plain, message, (i + j) % 2, bad_root)
                     for j, args in enumerate(REPORTS + STREAMS + JSON)]
        for job in jobs:
            job.result()
        check_options(options)
        check_head(options)
        check_live()
        check_row_errors()
        check_io(options)
    print("CLI gzip tests passed")


main()
