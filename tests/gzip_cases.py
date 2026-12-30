"""Build gzip and BGZF cases with Python's own gzip and zlib modules, then
decode them with tests/gzip.c. Python's decoder checks every complete case.
With --seeds DIR, write small cases as fuzzing seeds instead."""
import gzip
import itertools
import random
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

if not __debug__:
    sys.exit("gzip_cases.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")

FHCRC, FEXTRA, FNAME, FCOMMENT = 2, 4, 8, 16
cases = []


def add(kind, name, data, plain=b""):
    if kind == "E":
        assert gzip.decompress(data) == plain, name
    cases.append((kind, name, data, plain))


def deflate(plain, level=6):
    z = zlib.compressobj(level, zlib.DEFLATED, -15)
    return z.compress(plain) + z.flush()


def trailer(plain):
    return struct.pack("<II", zlib.crc32(plain), len(plain) & 0xffffffff)


def member(plain, flags=0, extra=b"", name=b"", comment=b"", level=6, body=None):
    head = b"\x1f\x8b\x08" + bytes([flags]) + b"\x01\x02\x03\x04\x00\xff"
    if flags & FEXTRA:
        head += struct.pack("<H", len(extra)) + extra
    if flags & FNAME:
        head += name + b"\0"
    if flags & FCOMMENT:
        head += comment + b"\0"
    if flags & FHCRC:
        head += struct.pack("<H", zlib.crc32(head) & 0xffff)
    return head + (deflate(plain, level) if body is None else body) + trailer(plain)


def subfield(tag, value):
    return tag + struct.pack("<H", len(value)) + value


def block(plain, error=0, before=b"", after=b"", flags=0):
    """One BGZF block. error is added to its recorded size."""
    make = lambda size: member(plain, FEXTRA | flags,
                               before + subfield(b"BC", struct.pack("<H", size)) + after)
    return make(len(make(0)) - 1 + error)


marker = block(b"")
# The marker that the SAM specification gives, byte for byte except MTIME.
assert marker[10:] == bytes.fromhex("0600424302001b0003000000000000000000")

text = b"id\tvalue\n" + b"".join(b"%d\tname%d\r\n" % (i, i * i) for i in range(12)) + b"no newline"
random.seed(7)
table = b"".join(b"%x\t%d\n" % (random.getrandbits(64), i % 5) for i in range(9000))

# Complete input.
one = gzip.compress(text)
add("E", "one member", one, text)
add("E", "empty member", gzip.compress(b""))
add("E", "stored", member(text, level=0), text)
add("E", "table with matches across reads", gzip.compress(table + table[:40000]), table + table[:40000])
add("E", "long run", gzip.compress(b"x" * 300000 + b"\n"), b"x" * 300000 + b"\n")
add("E", "stored blocks", member(table, level=0), table)
add("E", "one-byte members", b"".join(gzip.compress(bytes([c])) for c in text), text)
add("E", "empty members between", gzip.compress(b"").join(
    [b"", member(text[:9]), member(text[9:20]), member(text[20:]), b""]), text)
for flags in itertools.product([0, 1], [0, FHCRC], [0, FEXTRA], [0, FNAME], [0, FCOMMENT]):
    add("E", f"flags {sum(flags)}", 2 * member(
        text, sum(flags), subfield(b"xy", b"") + subfield(b"BC", b"abc") + subfield(b"zz", b"\0" * 300),
        b"file name", b"\xff comment"), 2 * text)
add("E", "empty extra field", member(text, FEXTRA), text)
add("E", "largest extra field", member(text, FEXTRA, subfield(b"zz", b"q" * 65531)), text)
bgzf = block(text[:70]) + block(text[70:]) + marker
add("E", "BGZF", bgzf, text)
add("E", "BGZF marker only", marker)
add("E", "BGZF concatenated", bgzf + bgzf, text + text)
add("E", "BGZF with other fields", block(text, 0, subfield(b"aa", b"1"), subfield(b"bb", b""),
                                       FHCRC) + marker, text)
add("E", "BGZF table", b"".join(block(table[i:i + 65280]) for i in range(0, len(table), 65280)) + marker, table)
add("E", "plain then BGZF", one + bgzf, text + text)

# A BGZF block holds at most 64 KiB of output. Other members have no limit.
full = (b"0123456789abcde\n" * 4097)[:65536]
long = b"line\n" * 1000000
add("E", "full block", block(full) + marker, full)
add("E", "full blocks", block(full) + block(full) + marker, full + full)
add("E", "large members beside BGZF", member(long) + member(long, FEXTRA, subfield(b"BD", b"\1\0")) + bgzf,
    long + long + text)
# The limit belongs to the block, not to every member of BGZF input.
add("E", "large member after a block", block(text) + member(long[:200000]) + marker, text + long[:200000])
add("C", "block one byte over", block(full + b"\n") + marker, full + b"\n")
add("C", "second block one byte over", block(full) + block(full + b"\n") + marker, full + full + b"\n")
add("C", "block far over", block(long) + marker, long)
add("T", "full block cut before its end", block(full)[:-9], full)

# Wrong endings.
add("T", "no bytes", b"")
add("T", "BGZF without marker", bgzf[:-len(marker)], text)
add("T", "BGZF then plain", bgzf + one, text + text)
add("T", "BGZF then empty plain", bgzf + gzip.compress(b""), text)
add("T", "plain then BGZF without marker", one + block(text), text + text)
for name, data, plain in [("plain", one, text), ("BGZF", bgzf, text)]:
    for tail in [b"\0", b"\0" * 512, b"\n", b"junk", b"\x1f\x8c", one[:2] + b"\0"]:
        add("C", f"{name} then {tail[:4]!r}", data + tail, plain)
    # The start of a header cannot be told from a cut member.
    for n in [1, 3, 10]:
        add("T", f"{name} then {n} header bytes", data + one[:n], plain)

# Cut at every byte. Only plain input cut between members is complete.
small = [b"a\tb\n1\t2\n", b"", b"3\t4\n" * 9, b"tail"]
plain_members = [member(small[0], FHCRC | FEXTRA | FNAME | FCOMMENT, subfield(b"ab", b"xyz"), b"n", b"c"),
                 member(small[1]), member(small[2], level=0), gzip.compress(small[3])]
bgzf_members = [block(small[0]), block(small[2], flags=FHCRC), block(small[3]), marker]
for name, members in [("plain", plain_members), ("BGZF", bgzf_members)]:
    whole = b"".join(members)
    outputs = [gzip.decompress(m) for m in members]
    ends = {sum(map(len, members[:i])): b"".join(outputs[:i]) for i in range(1, len(members) + 1)}
    for n in range(len(whole) + 1):
        complete = n in ends and (name == "plain" or n == len(whole))
        add("E" if complete else "T", f"{name} cut at {n}", whole[:n],
            ends[n] if complete else b"".join(outputs))

# Damage. Any flipped bit is either reported or harmless, never wrong output.
for name, data in [("plain", plain_members[0] + plain_members[2]), ("BGZF", b"".join(bgzf_members))]:
    for i in range(len(data) * 8):
        damaged = bytearray(data)
        damaged[i // 8] ^= 1 << i % 8
        add("A", f"{name} bit {i}", bytes(damaged), gzip.decompress(data))
for data, name in [(one, "plain"), (block(text), "BGZF")]:
    tail = b"" if name == "plain" else marker
    for i in range(8):
        damaged = bytearray(data)
        damaged[-1 - i] ^= 0x40
        add("C", f"{name} {'length' if i < 4 else 'checksum'} byte {i % 4}", bytes(damaged) + tail, text)
for error in [-1, 1, 256, 60000]:
    add("C", f"block size off by {error}", block(text, error) + marker, text)
    add("C", f"marker size off by {error}", block(text) + block(b"", error), text)
add("C", "two block sizes", block(text, 0, subfield(b"BC", b"\1\0")) + marker, text)
for i in range(3):
    add("C", f"magic byte {i}", one[:i] + bytes([one[i] ^ 1]) + one[i + 1:])
for bit in [32, 64, 128]:
    add("C", f"reserved flag {bit}", member(text, bit))
for i in [1, 2]:
    head = bytearray(member(b"", FHCRC, body=b""))[:-8]
    head[-i] ^= 1
    add("C", f"header checksum byte {i}", bytes(head) + deflate(text) + trailer(text))
for extra in [b"a", b"abc", b"ab\1\0", b"ab\0\0c", b"BC\2\0\1"]:
    add("C", f"extra field {extra!r}", member(text, FEXTRA, extra))
for name, body in [("block type", b"\x07"), ("stored length", b"\x01\x01\x00\x00\x00"),
                   ("distance", b"\x03\x02\x00")]:
    add("C", f"deflate {name}", member(b"", body=body + b"\0" * 9))
z = zlib.compressobj(6, zlib.DEFLATED, -15)
add("C", "bad block after output",
    member(table, body=z.compress(table) + z.flush(zlib.Z_SYNC_FLUSH) + b"\x07" + b"\0" * 8), table)
for data in [b"a", b"plain text\n", b"\0", b"BZh9"]:
    add("C", f"not gzip {data[:4]!r}", data)

# A producer that has flushed whole lines but keeps the pipe open.
flushed = zlib.compressobj(6, zlib.DEFLATED, 31)
add("L", "sync-flushed open member", flushed.compress(text[:-10]) + flushed.flush(zlib.Z_SYNC_FLUSH), text[:-10])
flushed = zlib.compressobj(9, zlib.DEFLATED, 31)
run = b"y" * 200000 + b"\n" + b"z\n" * 50000
add("L", "much held output", flushed.compress(run) + flushed.flush(zlib.Z_SYNC_FLUSH), run)
# Unlike a sync flush, a partial one ends in few bits, all of which zlib takes
# at once. It then holds output with no input left to prompt another call.
flushed = zlib.compressobj(9, zlib.DEFLATED, 31)
run = b"y" * 5000 + b"\n"
add("L", "held output without input", flushed.compress(run) + flushed.flush(zlib.Z_PARTIAL_FLUSH), run)
add("L", "complete member", gzip.compress(text[:-10]), text[:-10])
add("L", "complete block", block(text[:-10]), text[:-10])
add("L", "next header started", gzip.compress(text[:-10]) + one[:5], text[:-10])
flushed = zlib.compressobj(9, zlib.DEFLATED, -15)
add("O", "open block over the limit", block(b"")[:18] + flushed.compress(full * 9) +
    flushed.flush(zlib.Z_SYNC_FLUSH), full)
huge = zlib.compressobj(9, zlib.DEFLATED, 31)
add("H", "64 MiB line", b"".join(huge.compress(b"x" * (1 << 20)) for _ in range(64)) + huge.flush())

if sys.argv[1] == "--seeds":
    folder = Path(sys.argv[2])
    folder.mkdir(exist_ok=True)
    paths = []
    for kind, name, data, _ in cases:
        if kind in "EC" and data and len(data) <= 2000 and " cut at " not in name:
            paths.append(folder / f"{len(paths):03d}")
            paths[-1].write_bytes(data)
    (folder / "list").write_text(",".join(map(str, paths)))
    sys.exit()

driver, consumer = sys.argv[1:]
with tempfile.NamedTemporaryFile() as f:
    for kind, name, data, plain in cases:
        f.write(kind.encode())
        for part in (name.encode(), data, plain):
            f.write(struct.pack("<I", len(part)) + part)
    f.flush()
    subprocess.run([driver, f.name], check=True, timeout=600)

for data, expected in [(one, (0, b"14 lines\n", b"")), (bgzf, (0, b"14 lines\n", b"")),
                       (one[:-1], (1, b"", b"truncated compressed input\n")),
                       (one + b"\0", (1, b"", b"corrupt compressed input\n"))]:
    p = subprocess.run([consumer], input=data, capture_output=True, timeout=5)
    assert (p.returncode, p.stdout, p.stderr) == expected, p
print("gzip tests passed")
