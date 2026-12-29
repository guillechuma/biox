"""Compare ordered counts, including process startup and output formatting."""
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time

os.environ["LC_ALL"] = "C"
commands = {
    "bx": ["./bx", "freq", "-c", "3"],
    "cut": ["sh", "-c", "cut -f3 | sort | uniq -c | sort -k1,1nr -k2,2"],
    "awk": ["sh", "-c", r"""awk -F '\t' '{a[$3]++} END {for(k in a) print a[k],k}' | sort -k1,1nr -k2,2"""],
}


def pairs(name, output):
    if name == "bx":
        for row in output.splitlines()[1:]:
            key, n, _ = row.split(b"\t")
            yield int(n), key
    else:
        for row in output.splitlines():
            n, key = row.split()
            yield int(n), key


def peak_rss(f):
    # Avoid attributing the shell's RSS to a multi-process pipeline.
    mac = sys.platform == "darwin"
    f.seek(0)
    result = subprocess.run(["/usr/bin/time", "-l" if mac else "-v", *commands["bx"]],
                            stdin=f, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=True)
    pattern = rb"(\d+)\s+maximum resident" if mac else rb"Maximum resident set size \(kbytes\): (\d+)"
    return int(re.search(pattern, result.stderr).group(1)) / (2**20 if mac else 1024)


for label, distinct, length, extra in [
    ("repeated", 100, 8, 0), ("unique", 100000, 8, 0),
    ("long keys", 1000, 128, 0), ("wide", 100, 8, 97),
]:
    with tempfile.TemporaryFile() as f:
        suffix = b"\tx" * extra + b"\n"
        for i in range(100000):
            key = str((i * 7919) % distinct).zfill(length).encode()
            f.write(b"id\tgroup\t" + key + suffix)
        mib = f.tell() / 2**20
        print(f"{label}: {mib:.2f} MiB, bx peak RSS {peak_rss(f):.2f} MiB")
        for name, command in commands.items():
            f.seek(0)
            output = subprocess.check_output(command, stdin=f)
            counts = list(pairs(name, output))
            if name == "bx":
                reference = counts
                assert len(counts) == distinct and sum(n for n, _ in counts) == 100000
            else:
                assert counts == reference
            samples = []
            for _ in range(3):
                f.seek(0)
                start = time.perf_counter()
                subprocess.run(command, stdin=f, stdout=subprocess.DEVNULL, check=True)
                samples.append(time.perf_counter() - start)
            elapsed = statistics.median(samples)
            print(f"  {name:3} {elapsed*1000:7.1f} ms  {mib/elapsed:7.1f} MiB/s")
