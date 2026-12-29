"""Warm-cache end-to-end throughput, including process startup."""
import statistics
import subprocess
import tempfile
import time

with tempfile.TemporaryFile() as f:
    block = (b"x" * 79 + b"\n") * 13107
    for _ in range(64):
        f.write(block)
    mib = f.tell() / 2**20
    for command in (["./bx", "inspect"], ["./build/lines-bench"]):
        samples = []
        for _ in range(8):
            f.seek(0)
            start = time.perf_counter()
            result = subprocess.check_output(command, stdin=f)
            samples.append(time.perf_counter() - start)
        if command[0] == "./build/lines-bench":
            assert result.split() == [str(64 * 13107).encode(), str(len(block) * 64).encode()]
        print(f"{' '.join(command)}: {mib / statistics.median(samples[1:]):.0f} MiB/s "
              "(median of 7 warm runs, 64 MiB, 80-byte lines)")
