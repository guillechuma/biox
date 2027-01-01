"""Compare bx_fastq, bx_seq_write and bx_seq_stats with an independent model on
random, damaged and cut files. Written from ADR 018, not from the C code: it
splits a whole file at LF and works on complete lines.

Usage: python3 tests/fastq_model.py PATH_TO_FASTQ [SEED [COUNT]]
       python3 tests/fastq_model.py --seeds DIRECTORY
tests/cli_fastq.py uses the same model."""

import os
import random
import struct
import subprocess
import sys
import tempfile
from collections import Counter
from decimal import Decimal, getcontext

if not __debug__:
    sys.exit("fastq_model.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")

getcontext().prec = 60
ERROR = [float(Decimal(10) ** (Decimal(-score) / 10)) for score in range(94)]
CODES = "RYSWKMBDHVN"
ALPHABETS = {
    "any": "ABCDEFGHIJKLMNOPQRSTUVWXYZ*-.",
    "dna": "ACGT" + CODES,
    "rna": "ACGU" + CODES,
    "protein": "ABCDEFGHIJKLMNOPQRSTUVWXYZ*",
}
NUMBER = {"any": 0, "dna": 1, "rna": 2, "protein": 3}  # enum bx_alphabet
LETTERS = {name: set((letters + letters.lower()).encode()) for name, letters in ALPHABETS.items()}
QUALITY = set(range(33, 127))
CAUSES = ["NONE", "START", "NAME", "TITLE", "LETTER", "PLUS", "PLUS_NAME", "QUALITY", "LENGTH", "END"]


def split_title(title):
    ends = [title.index(c) for c in (b" ", b"\t") if c in title]
    return (title[:min(ends)], title[min(ends) + 1:]) if ends else (title, b"")


def line_contents(data):
    lines = data.split(b"\n")
    last = lines.pop()
    lines = [line[:-1] if line.endswith(b"\r") else line for line in lines]
    return lines + [last] if last else lines


def parse(data, alphabet):
    """Return the whole reads, then (cause, record, line, byte) of what follows.
    The cause is NONE at a proper end of the file."""
    reads, lines = [], line_contents(data)

    def stop(cause, offset, byte=0):
        return reads, (cause, len(reads) + 1, 4 * len(reads) + offset, byte)

    while 4 * len(reads) < len(lines):
        four = lines[4 * len(reads):4 * len(reads) + 4]
        title = four[0]
        if title[:1] != b"@":
            return stop("START", 1)
        if b"\r" in title:
            return stop("TITLE", 1)
        name, description = split_title(title[1:])
        if name == b"":
            return stop("NAME", 1)
        if len(four) < 2:
            return stop("END", 1)
        sequence = four[1]
        wrong = [c for c in sequence if c not in LETTERS[alphabet]]
        if wrong:
            return stop("LETTER", 2, wrong[0])
        if len(four) < 3:
            return stop("END", 2)
        plus = four[2]
        if plus[:1] != b"+":
            return stop("PLUS", 3)
        if b"\r" in plus:
            return stop("TITLE", 3)
        if plus != b"+" and split_title(plus[1:])[0] != name:
            return stop("PLUS_NAME", 3)
        if len(four) < 4:
            return stop("END", 3)
        quality = four[3]
        wrong = [c for c in quality if c not in QUALITY]
        if wrong:
            return stop("QUALITY", 4, wrong[0])
        if len(quality) != len(sequence):
            return stop("LENGTH", 4)
        reads.append((name, description, sequence, quality))
    return reads, ("NONE", len(reads), 4 * len(reads), 0)


def summarize(reads):
    """The values of bx_seq_summary, None if undefined. Reads may lack quality."""
    lengths = [len(read[2]) for read in reads]
    letters = Counter(b"".join(read[2] for read in reads).upper())
    total = sum(lengths)
    gc, at = letters[ord("G")] + letters[ord("C")], sum(letters[ord(c)] for c in "ATU")
    n50 = None
    for length in sorted(set(lengths)):  # the last to pass is the largest
        if 2 * sum(n for n in lengths if n >= length) >= total:
            n50 = length
    scores = Counter(b"".join(read[3] or b"" for read in reads))
    scores = {byte - 33: count for byte, count in scores.items()}
    scored = sum(scores.values())
    error = 0.0
    for score in sorted(scores, reverse=True):
        error += scores[score] * ERROR[score]

    def share(part, whole):
        return part / whole if whole else None

    return dict(
        records=len(reads), letters=total, shortest=min(lengths, default=None),
        longest=max(lengths, default=None), mean_length=share(total, len(reads)), n50=n50,
        gc=share(gc, gc + at), other_letters=total - gc - at,
        lowest_score=min(scores, default=None), highest_score=max(scores, default=None),
        q20=share(sum(n for s, n in scores.items() if s >= 20), scored),
        q30=share(sum(n for s, n in scores.items() if s >= 30), scored),
        mean_error=share(error, scored))


def fastq(reads):
    return b"".join(b"@%s\n%s\n+\n%s\n" % (name + (b" " + text if text else b""), sequence, quality)
                    for name, text, sequence, quality in reads)


def fasta(reads, width):
    out = []
    for name, text, sequence, _ in reads:
        out.append(b">" + name + (b" " + text if text else b"") + b"\n")
        step = width or max(1, len(sequence))
        out += [sequence[i:i + step] + b"\n" for i in range(0, len(sequence), step)]
    return b"".join(out)


def show_reads(reads):
    return b"".join(b"%d %d %d %d\n" % tuple(map(len, read)) + b"".join(read) + b"\n" for read in reads)


def show_summary(reads):
    """As tests/fastq.c prints it: undefined values are zero."""
    return " ".join("%.17g" % (value or 0) for value in summarize(reads).values()).encode() + b"\n"


# ---- Files

def random_read(rng, alphabet, longest):
    letters = ALPHABETS[alphabet]
    if rng.random() < 0.7 and alphabet != "any":
        letters = letters[:4]
    letters += letters.lower()
    size = rng.choice([0, 1, rng.randint(0, 8), rng.randint(0, longest)])
    sequence = "".join(rng.choices(letters, k=size)).encode()
    low, high = rng.choice([(33, 126), (35, 73), (33, 33), (126, 126), (64, 64)])
    quality = bytes(rng.randint(low, high) for _ in range(size))
    if size and rng.random() < 0.3:  # the first bytes of records are valid here
        quality = rng.choice([b"@", b"+"]) + quality[1:]
    name = bytes(rng.choice(b"ab1/:@+>\x00\x01\xff") for _ in range(rng.choice([1, 2, 5, 30])))
    title = name
    if rng.random() < 0.5:
        title += rng.choice([b" ", b"\t"]) + bytes(rng.choice(b"xy \t@+\x0b\xe9") for _ in range(rng.randint(0, 9)))
    plus = rng.choice([b"", b"", title, name, name + b" other", name + b"\t"])
    return [b"@" + title, sequence, b"+" + plus, quality]


def random_file(rng, alphabet, longest=60):
    reads = [random_read(rng, alphabet, longest) for _ in range(rng.choice([0, 1, 2, 3, 3, 8]))]
    endings = rng.choice([[b"\n"], [b"\r\n"], [b"\n", b"\r\n"]])
    data = b"".join(line + rng.choice(endings) for read in reads for line in read)
    if reads and reads[-1][3] and rng.random() < 0.3:
        data = data[:-2] if data.endswith(b"\r\n") else data[:-1]
    return data


def damage(rng, data):
    """One to three changes to bytes or lines."""
    for _ in range(rng.choice([1, 1, 1, 2, 3])):
        lines = data.split(b"\n")
        at = rng.randrange(len(lines))
        place = rng.randint(0, len(data))
        kind = rng.randrange(9)
        if kind == 0:  # often at the start of a line
            lines[at] = rng.choice([b"\r", b" ", b"+", b"@", b"x"]) + lines[at]
            data = b"\n".join(lines)
        elif kind == 1:
            data = data[:place] + rng.choice([b"\r", b"\n", b" ", b"\t", b"\0", b"\x7f", b"U", b"u", b"T", b"@",
                                              b".", b"1", b"\xff", b"\r\n"]) + data[place:]
        elif kind == 2:
            data = data[:place] + bytes([rng.randrange(256)]) + data[place + 1:]
        elif kind == 3:
            data = data[:place] + data[place + rng.randint(1, 3):]
        elif kind == 4:
            lines.insert(at, b"")
            data = b"\n".join(lines)
        elif kind == 5:
            del lines[at]
            data = b"\n".join(lines)
        elif kind == 6:
            lines[at] = lines[at][:1] + rng.choice([b" ", b"\t", b"\r", b"", b"z"]) + lines[at][1:]
            data = b"\n".join(lines)
        elif kind == 7:
            lines[at] = lines[at][:len(lines[at]) // 2] + b"\n" + lines[at][len(lines[at]) // 2:]
            data = b"\n".join(lines)
        else:
            data = data.replace(b"\n", b"\r") if rng.random() < 0.2 else data[:place]
    return data


# ---- Cases for tests/fastq.c

def u64(n):
    return struct.pack("=Q", n)


def block(b):
    return u64(len(b)) + b


def case(rng, data, alphabet, sizes, causes):
    reads, (cause, record, line, byte) = parse(data, alphabet)
    causes[cause] += 1
    width = rng.choice([0, 1, 2, 7, 60, 2**64 - 1])
    return b"".join([block(data), u64(NUMBER[alphabet]), u64(CAUSES.index(cause)), u64(record), u64(line),
                     u64(byte), block(show_reads(reads)), block(show_summary(reads)), block(fastq(reads)),
                     u64(width), block(fasta(reads, width)),
                     block(show_summary([(*read[:3], None) for read in reads])),
                     u64(len(sizes)), *map(u64, sizes)])


def random_cases(rng, count, causes):
    for i in range(count):
        alphabet = rng.choice(["dna", "dna", "rna", "any", "protein"])
        data = random_file(rng, alphabet, rng.choice([20, 60, 400]))
        if i % 3:
            data = damage(rng, data)
        yield case(rng, data, alphabet, [1, 2, rng.randint(3, 20), rng.randint(21, 300), 65536], causes)


def cut_cases(rng, files, causes):
    """Cut valid files at every byte: an error, or exactly the whole reads before."""
    valid = [b"@r1 d\nACGT\n+\nIIII\n@r2\n\n+\n\n@r3\nAC\n+r3 d\n@+\n", b"@r\n\n+\n\n", b"@r\r\n\r\n+\r\n\r\n",
             b"@r\n\n+\n\n@s\nA\n+\n+"]
    while len(valid) < files:
        data = random_file(rng, "dna", 12)
        if len(data) < 400:
            valid.append(data)
    for data in valid:
        whole, (cause, *_) = parse(data, "dna")
        assert cause == "NONE"
        ends = [0]  # where each read ends, without its last line ending
        for i in range(1, len(whole) + 1):
            lines = data.split(b"\n")[:4 * i]
            ends.append(len(b"\n".join(lines)) - lines[-1].endswith(b"\r"))
        for cut in range(len(data) + 1):
            reads, (cause, *_) = parse(data[:cut], "dna")
            assert reads == whole[:len(reads)], (data, cut)
            if cause == "NONE":  # nothing of a further read is present, or one is whole
                assert ends[len(reads)] <= cut <= ends[len(reads)] + 2, (data, cut)
            yield case(rng, data[:cut], "dna", [1, rng.randint(2, 30), 65536], causes)


def write_seeds(directory):
    rng = random.Random(3)
    os.makedirs(directory, exist_ok=True)
    paths = []
    for i in range(40):
        data = random_file(rng, "dna", 40) if i % 2 else damage(rng, random_file(rng, "rna", 40))
        if data:
            paths.append(os.path.join(directory, str(i)))
            with open(paths[-1], "wb") as f:
                f.write(data)
    with open(os.path.join(directory, "list"), "w") as f:
        f.write(",".join(paths))


def main():
    if sys.argv[1] == "--seeds":
        write_seeds(sys.argv[2])
        return
    program = sys.argv[1]
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 7
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 3000
    rng, damaged, cut = random.Random(seed), Counter(), Counter()
    cases = [*random_cases(rng, count, damaged), *cut_cases(rng, 30, cut)]
    assert count < 1000 or min(damaged[cause] for cause in CAUSES) >= 10, damaged
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "cases")
        with open(path, "wb") as f:
            f.write(u64(len(cases)) + b"".join(cases))
        if subprocess.run([program, "model", path], check=False).returncode:
            sys.exit(f"fastq model: FAILED (seed {seed})")
    print("fastq model: causes " + ", ".join(f"{cause} {damaged[cause]}" for cause in CAUSES))


if __name__ == "__main__":
    main()
