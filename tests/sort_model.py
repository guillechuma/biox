"""Compare bx_sort with an independent model on random tables, then run the
failure tests. The model orders numbers as exact fractions of what bx documents
(integers exact, decimals as binary64) and relies on Python's stable sort."""

import functools
import os
import random
import struct
import subprocess
import sys
import tempfile
from fractions import Fraction

SMALLEST = 4096  # SORT_MEMORY_MIN and the constants of longest_row, as built
FIXED = (4 * 32 + 256) // 2 + 1024

INTEGERS = [0, 1, -1, 2**53, 2**53 + 1, 2**53 + 2, -(2**53) - 1, 2**63 - 1, 2**63, 2**64 - 1,
            2**64 - 2, 2**64 - 1024, 2**64 - 1025, -(2**63), -(2**63) + 1]
DECIMALS = [b"9007199254740992.0", b"9007199254740993.0", b"1.8446744073709552e19", b"-0",
            b"0.0", b"-0.0", b"9.223372036854775807e18", b"1e0", b"1.0", b"1e-300",
            b"-1e300", b"4.9e-324", b".5", b"+1.", b"0" * 130 + b"1.5", b"0." + b"0" * 130 + b"1"]
BAD = [(b"abc", "invalid argument"), (b" 1", "invalid argument"), (b"0x10", "invalid argument"),
       (b"nan", "invalid argument"), (b"1e", "invalid argument"), (b"1\0", "invalid argument"),
       (b"1.\0" + b"0", "invalid argument"),
       (b"18446744073709551616", "arithmetic overflow"),
       (b"-9223372036854775809", "arithmetic overflow"),
       (b"1e999", "value outside floating-point range"),
       (b"1e-999", "value outside floating-point range")]


def number(rng, missing):
    kind = rng.random()
    if kind < 0.1:
        return b""
    if kind < 0.15:
        return missing
    if kind < 0.45:
        value = rng.choice(INTEGERS)
        return rng.choice([b"%d", b"%d", b"+%d", b"0%d"] if value >= 0 else [b"%d"]) % value
    if kind < 0.7:
        return b"%d" % rng.randint(-5, 5)
    return rng.choice(DECIMALS) if kind < 0.85 else repr(rng.uniform(-3, 3)).encode()


def text(rng, missing, longest):
    kind = rng.random()
    if kind < 0.1:
        return b""
    if kind < 0.15:
        return missing
    size = rng.randint(1, 3) if kind < 0.7 else rng.randint(1, 12) if kind < 0.95 else \
        rng.randint(1, longest)
    # A shared start makes the eight-byte prefix useless.
    start = b"prefixed" if rng.random() < 0.3 else b""
    return start + bytes(rng.choice(b"ab\x00\xff\r\x01 Z") for _ in range(size))


def content(raw):
    if raw.endswith(b"\n"):
        raw = raw[:-1]
        if raw.endswith(b"\r"):
            raw = raw[:-1]
    return raw


def value(field, numeric):
    if not numeric:
        return field
    decimal = any(c in field for c in b".eE")
    return Fraction(float(field)) if decimal else Fraction(int(field))


def order(rows, keys, delimiter, missing):
    """Later keys break ties; missing comes last in both directions."""
    def parsed(row):
        fields = content(row).split(delimiter)
        return [None if fields[k[0]] in (b"", missing) else value(fields[k[0]], k[1])
                for k in keys]

    def compare(a, b):
        for (_, _, descending), x, y in zip(keys, a[0], b[0]):
            if x is None or y is None:
                if (x is None) != (y is None):
                    return 1 if x is None else -1
            elif x != y:
                return (1 if x > y else -1) * (-1 if descending else 1)
        return 0

    ordered = sorted(((parsed(row), row) for row in rows), key=functools.cmp_to_key(compare))
    return [row for _, row in ordered]


def join(rows):
    """Only a row without an ending that is no longer last gets one."""
    out = []
    for i, row in enumerate(rows):
        if not row.endswith(b"\n") and i + 1 < len(rows):
            row += b"\r\n" if row.endswith(b"\r") else b"\n"
        out.append(row)
    return b"".join(out)


def u64(n):
    return struct.pack("=Q", n)


def data(b):
    return u64(len(b)) + b


def case(rng, number_of):
    width = rng.randint(1, 4)
    numeric = [rng.random() < 0.5 for _ in range(width)]
    delimiter = rng.choice([b"\t", b"\t", b",", b"|"])
    missing = rng.choice([b"NA", b"NA", b".", b""])
    header = rng.random() < 0.5
    crlf = rng.random() < 0.3
    longest = rng.choice([30, 30, 600])
    rows = []
    for _ in range(rng.choice([0, 1, 2, 3, 13, 60, 200, 400, 700])):
        fields = [number(rng, missing) if n else text(rng, missing, longest) for n in numeric]
        if missing == b".":  # a missing token must not be read as a number
            fields = [b"0" if f == b"." and n and rng.random() < 0.5 else f
                      for f, n in zip(fields, numeric)]
        rows.append(delimiter.join(fields) + (b"\r\n" if crlf and rng.random() < 0.9 else b"\n"))
    shape = rng.random()
    if shape < 0.1 and rows:
        rows = [rows[0]] * len(rows)
    if rows and rng.random() < 0.5:
        last = content(rows.pop())
        if not numeric[-1] and rng.random() < 0.3:
            last += b"\r"
        if last:
            rows.append(last)
    # Distinct columns, more important ones not always first.
    keys = [(c, numeric[c], rng.random() < 0.5) for c in rng.sample(range(width),
                                                                     rng.randint(1, width))]
    top = []
    if header:
        top = [delimiter.join(b"c%d" % i for i in range(width)) + b"\n"]
        if rng.random() < 0.1:
            top = [delimiter.join([b"c%d" % i for i in range(width - 1)] +
                                  [b"x" * rng.randint(1, 700)]) + b"\r\n"]
    ordered = order(rows, keys, delimiter, missing)
    if shape > 0.9:  # already sorted, or the reverse
        complete = [r if r.endswith(b"\n") else r + b"x\n" for r in ordered]
        if not numeric[-1]:
            rows = complete if shape > 0.95 else complete[::-1]
            ordered = order(rows, keys, delimiter, missing)

    status, line, column = "success", len(top) + len(rows), 0
    if rows and number_of % 6 == 0:
        at = rng.randrange(len(rows))
        fields = content(rows[at]).split(delimiter)
        targets = [k[0] for k in keys if k[1]]
        if targets and rng.random() < 0.8:
            column = rng.choice(targets)
            fields[column], status = rng.choice(BAD)
            column += 1
        elif len(rows) > 1 and at:
            fields.append(b"x")
            status = "inconsistent row width"
        rows[at] = delimiter.join(fields) + b"\n"
        if status != "success":
            line = len(top) + at + 1
        else:
            ordered = order(rows, keys, delimiter, missing)

    lines = top + rows
    out = [data(b"".join(lines)), data(join(top + ordered)), data(missing), u64(header),
           u64(delimiter[0]), u64(len(keys))]
    for c, n, d in keys:
        named = header and b"x" not in top[0] and rng.random() < 0.5
        out += [u64(2**64 - 1 if named else c), data(b"c%d" % c if named else b""), u64(n), u64(d)]
    # The smallest limit that accepts the longest line, and one that does not.
    size = max(map(len, lines), default=0)
    least = max(SMALLEST, 2 * (size + FIXED + 20 * len(keys)))
    runs = [(m, status, line, column)
            for m in (least, least + rng.randint(1, 3000), 2 * least, 1 << 20)]
    if least > SMALLEST and status == "success":
        first = next(i for i, l in enumerate(lines) if len(l) == size)
        runs.append((least - 2, "configured limit exceeded", first, 0))
    out.append(u64(len(runs)))
    for m, s, l, c in runs:
        out += [u64(m), data(s.encode()), u64(l), u64(c)]
    return b"".join(out)


def write_seeds(directory):
    """Tables near libFuzzer's default size limit, with the three bytes that
    fuzz_sort.c reads first: shape, columns, and types with directions."""
    rng = random.Random(7)
    os.makedirs(directory, exist_ok=True)
    paths = []
    for i, start in enumerate([b"\0\0\1", b"\3\4\2", b"\5\x24\x0b", b"\2\1\0"]):
        table = b"k\tn\tz\n" if start[0] & 1 else b""
        while len(table) < 4000 and i < 3 or len(table) < 1500:
            table += b"%d\t%s\t%d\n" % (rng.randint(-9, 99), rng.choice(DECIMALS[:14]),
                                        rng.choice(INTEGERS))
        paths.append(os.path.join(directory, str(i)))
        with open(paths[-1], "wb") as f:
            f.write(start + table[:-1])
    with open(os.path.join(directory, "list"), "w") as f:
        f.write(",".join(paths))


def main():
    if sys.argv[1] == "--seeds":
        write_seeds(sys.argv[2])
        return
    program = sys.argv[1]
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 7
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 300
    rng = random.Random(seed)
    # A short path: the smallest limits have a buffer of 64 bytes for it.
    with tempfile.TemporaryDirectory(prefix="biox-", dir="/tmp") as root:
        empty = os.path.join(root, "t")
        os.mkdir(empty)
        cases = os.path.join(root, "cases")
        with open(cases, "wb") as f:
            f.write(u64(count))
            for i in range(count):
                f.write(case(rng, i))
        model = subprocess.Popen([program, "model", cases, empty])
        other = os.path.join(root, "f")
        os.mkdir(other)
        faults = subprocess.run([program, "faults", other], check=False)
        if model.wait() or faults.returncode:
            sys.exit("sort: FAILED (seed %d)" % seed)
    print("sort model and failure tests passed")


if __name__ == "__main__":
    main()
