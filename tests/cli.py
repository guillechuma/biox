import errno
import gzip
import itertools
import json
import math
import os
import re
import resource
import shlex
import shutil
import signal
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

if not __debug__:
    sys.exit("cli.py: assertions are disabled; unset PYTHONOPTIMIZE and run without -O")

bx = str(Path(sys.argv[1]).resolve())
consumer = str(Path(sys.argv[3]).resolve())


def run(*args, data=b"", code=0, cwd=None):
    p = subprocess.run([bx, *args], input=data, capture_output=True, cwd=cwd, timeout=5)
    assert p.returncode == code, (args, p)
    if code:
        assert not p.stdout and p.stderr
        return p.stderr
    assert not p.stderr
    return p.stdout


# The second executable enters the same CLI under downward rounding.
if len(sys.argv) > 2:
    for data in [b"", b"key\tn\nk\t1.0\n"]:
        with tempfile.TemporaryFile() as stream:
            stream.write(data)
            stream.seek(0)
            p = subprocess.run([sys.argv[2], "stats", "--header", "-c", "n", "--json"],
                               stdin=stream, capture_output=True, timeout=5)
            assert p.returncode == 1 and not p.stdout and stream.tell() == 0, p
            error = json.loads(p.stderr)["error"]
            assert error["code"] == 1 and "round-to-nearest" in error["message"]


for data in [b"", b"\n\n", b"a\x00b\r\nz", b"x" * 65535 + b"\nend", b"x" * 200000]:
    report = json.loads(run("inspect", "--json", "-", data=data))
    n = data.count(b"\n")
    assert report == dict(schema_version=1, bytes=len(data), newlines=n,
                          lines=n + int(bool(data) and not data.endswith(b"\n")))
    # A standalone library client counts the same lines.
    p = subprocess.run([consumer], input=data, capture_output=True, timeout=5)
    assert (p.returncode, p.stdout, p.stderr) == (0, b"%d lines\n" % report["lines"], b""), p
    assert run("head", "-n", "0", data=data) == b""
    assert run("head", "-n", "1", data=data) == (data[:data.index(b"\n")+1] if n else data)
    assert run("head", data=data) == data

for bad in ["-1", "+1", "1.5", "", str(2**64)]:
    run("head", "-n", bad, code=2)
assert b"exceeds" in run("head", "-n", str(2**64), code=2)
assert run("head", "-n", str(2**64-1), data=b"x") == b"x"
run("inspect", "a", "b", code=2)
assert json.loads(run("commands", "--json"))["schema_version"] == 1
with tempfile.TemporaryDirectory() as d:
    Path(d, "-file").write_bytes(b"hello\nworld")
    assert run("head", "-n", "1", "--", "-file", cwd=d) == b"hello\n"
    err = run("inspect", "--json", "missing", code=4, cwd=d)
    error = json.loads(err)["error"]
    assert error["code"] == 4 and error["errno"] and "open" in error["message"]
    assert b"missing" in run("inspect", "missing", code=4, cwd=d)
    err = run("inspect", "--json", ".", code=4, cwd=d)
    assert "read" in json.loads(err)["error"]["message"]

# The producer need not close the pipe before head returns.
with subprocess.Popen([bx, "head", "-n", "1"], stdin=subprocess.PIPE,
                      stdout=subprocess.PIPE) as p:
    p.stdin.write(b"one\n")
    p.stdin.flush()
    try:
        assert p.wait(timeout=3) == 0 and p.stdout.read() == b"one\n"
    finally:
        p.stdin.close()
def freq(data, *args):
    return json.loads(run("freq", *args, "--json", data=data))


rows = b"id\tkind\r\n1\tb\r\n2\tb\n3\ta\n4\t\n5\ta"
expected = dict(schema_version=1, total=5, distinct=3,
                frequencies=[dict(value="a", count=2), dict(value="b", count=2),
                             dict(value="", count=1)])
assert freq(rows, "-c", "2", "--header") == expected
assert freq(rows, "--column", "2", "--header", "-d", r"\t") == expected
assert run("freq", "-c", "2", "--header", data=rows) == (
    b"value\tcount\tpercent\na\t2\t40.00%\nb\t2\t40.00%\n\t1\t20.00%\n")
for sep in [b",", b"|", b" ", b";"]:
    assert freq(rows.replace(b"\t", sep), "--header", "--column", "2",
                "--delimiter", sep.decode()) == expected

assert freq(b"") == freq(b"name\n", "--header") == dict(
    schema_version=1, total=0, distinct=0, frequencies=[])
values = ['a', ' a', 'a ', 'ab', 'A', '', '"\\\t\x00', 'é', '🐈', 'x' * 70000]
assert [e["value"] for e in freq("\n".join(values).encode())["frequencies"]] == sorted(values)
assert freq(b"\xff\n")["frequencies"] == [dict(value_hex="ff", count=1)]
assert freq(b'x,"a,b"\n', "-d", ",", "-c", "2")["frequencies"][0]["value"] == '"a'
assert freq(b"a\tb\n")["frequencies"][0]["value"] == "a\tb"

bad_rows = b"id,name\n1,ok\n2\n"
err = run("freq", "-c", "2", "-d", ",", "--header", "--json", data=bad_rows, code=3)
assert json.loads(err)["error"] == dict(code=3, message="missing column", line=3, column=2)
assert b"line 3: missing column 2" in run("freq", "-d", ",", "-c", "2", data=bad_rows, code=3)
for option, arg in [("-c", "0"), ("-c", "-1"), ("-c", str(2**64)), ("-d", ""),
                    ("-d", "\n"), ("-d", "ab"), ("-d", "é")]:
    err = run("freq", option, arg, "--json", code=2)
    assert json.loads(err)["error"]["code"] == 2
with tempfile.TemporaryDirectory() as d:
    Path(d, "--json").write_bytes(rows)
    assert json.loads(run("freq", "--json", "--header", "-c", "2", "--", "--json", cwd=d)) == expected
def stats(data, *args):
    return json.loads(run("stats", *args, "--json", data=data))


rows = b"id;number\r\na;-1.5\r\nb;NA\nc;\nd;+.5e1\ne;1."
summary = stats(rows, "-d", ";", "--header", "-c", "2")
assert summary["count"] == 3 and summary["missing"] == 2 and not summary["sample"]
assert summary["min"] == -1.5 and summary["max"] == 5 and summary["sum"] == 4.5
assert summary["mean"] == 1.5 and math.isclose(summary["variance"], statistics.pvariance([-1.5, 5, 1]))
assert stats(b"x\n-999\n\n", "--header", "--missing", "-999")["missing"] == 2
for data in [b"", b"NA\n\n"]:
    summary = stats(data)
    assert summary["count"] == summary["sum"] == 0
    assert all(summary[k] is None for k in ("mean", "min", "max", "variance", "stddev"))
assert stats(b"7")["stddev"] == 0
assert stats(b"7", "--sample")["variance"] is None
assert stats(b"1e16\n1\n-1e16")["sum"] == 1
assert stats(b"0" * 1000 + b"2\n")["sum"] == 2
assert stats(b"1e154\n-1e154")["variance"] == 1e308
for data in [b"1e308\n1e308", b"1e200\n0", b"1e-200\n0"]:
    assert json.loads(run("stats", "--json", data=data, code=3))["error"]["code"] == 3
for bad in [b"NaN", b"-inf", b"0x1p2", b" 1", b"2 ", b"1\x002", b"1e", b"1e400", b"1e-400"]:
    err = run("stats", "--header", "-c", "2", "--json", data=b"x\ty\na\t1\nb\t" + bad, code=3)
    assert json.loads(err)["error"]["line"] == 3 and json.loads(err)["error"]["column"] == 2
assert b"missing column" in run("stats", "-c", "2", data=b"1\n", code=3)
values = [1e15 + (i % 31) / 8 for i in range(10003)]
sample = stats("\n".join(map(str, values)).encode(), "--sample")
assert sample["sample"] and math.isclose(sample["variance"], statistics.variance(values), rel_tol=1e-12)
assert math.isclose(sample["stddev"], statistics.stdev(values), rel_tol=1e-12)
data = b"sample\tcondition\texpression\r\nS1\tcontrol\t3\nS2\ttreated\t4"
assert stats(data, "--header", "--column", "expression") == stats(data, "-c", "3", "--header")
assert freq(data, "-c", "condition", "--header") == freq(data, "--header", "-c", "2")
assert run("select", "--columns", "expression,sample", data=data) == b"expression\tsample\r\n3\tS1\n4\tS2"
assert run("select", "-c", "1,expression", data=data) == run("select", "-c", "1,3", data=data)
assert run("select", "-d", "|", "-c", "2,1", data=b"\x00|a\n|b\n") == b"a|\x00\nb|\n"
assert run("select", "-c", "2", data=b"v\t1\nw\t") == b"1\n\n"
keys = b"a\r\tx\na\tx\n"
projected = run("select", "-c", "1", data=keys)
assert projected == b"a\r\r\na\n", projected
assert freq(projected) == freq(keys, "-c", "1") == dict(
    schema_version=1, total=2, distinct=2,
    frequencies=[dict(value="a", count=1), dict(value="a\r", count=1)])
assert run("select", "-d", "\r", "-c", "1,2", data=b"a\r\rb\n") == b"a\r\r\n"
repeated = run("select", "--header", "-c", "1,1", data=b"id\r\tx\n")
assert repeated == b"id\r\tid\r\r\n"
assert b"duplicate" in run("validate", "--header", data=repeated, code=3)
assert run("select", "-c", "kind", "-d", ";", data=b"id;kind\n") == b"kind\n"
assert run("select", "-c", "1", data=b"") == b""
assert run("select", "-c", "z", data=b"key\tz\n" + b"x"*90000 + b"\tend") == b"z\nend"
assert json.loads(run("validate", "--header", "--json", data=data)) == dict(
    schema_version=1, valid=True, rows=2, columns=3, header=True)
assert json.loads(run("validate", "--json", data=b""))["columns"] == 0
assert json.loads(run("validate", "--json", data=b"x\ty\n"))["rows"] == 1
assert json.loads(run("validate", "--json", "--header", data=b"x\ty\n"))["rows"] == 0
for bad, column in [(b"x\tx\n", 2), (b"\tx\n", 1), (b"x\t\n", 2)]:
    error = json.loads(run("validate", "--header", "--json", data=bad, code=3))["error"]
    assert error["column"] == column and error["line"] == 1
for bad, actual in [(b"x\n", 1), (b"x\ty\tz\n", 3)]:
    error = json.loads(run("validate", "--header", "--json", data=b"a\tb\n" + bad, code=3))["error"]
    assert error["line"] == 2 and error["expected"] == 2 and error["actual"] == actual
assert b"expected a header" in run("validate", "--header", code=3)
assert b"unknown column" in run("select", "-c", "unknown", data=data, code=3)
assert b"duplicate" in run("freq", "-c", "x", "--header", data=b"x\tx\n", code=3)
for cmd in ["freq", "stats"]:
    run(cmd, "-c", "sample", data=data, code=2)
    err = run(cmd, "--header", "-c", "condition", "--json", data=b"id\tcondition\n1\n", code=3)
    assert json.loads(err)["error"]["line"] == 2 and json.loads(err)["error"]["column"] == 2
err = run("stats", "-c", "expression", "--header", "--json", data=data+b"\nS3\tx\tbad", code=3)
assert json.loads(err)["error"]["line"] == 4 and json.loads(err)["error"]["column"] == 3
for bad in ["0", "1,", ",2", "-1", "1,,2", str(2**64)]:
    run("select", "--columns", bad, data=data, code=2)
run("select", data=data, code=2)
run("select", "-c", "4", data=data, code=3)
p = subprocess.run([bx, "select", "-c", "2"], input=b"x\ty\nz\n", capture_output=True, timeout=5)
assert p.returncode == 3 and p.stdout == b"y\n" and b"line 2" in p.stderr
assert {"validate", "select"} <= {c["name"] for c in json.loads(run("commands", "--json"))["commands"]}
def schema(data, *args):
    return json.loads(run("schema", *args, "--json", data=data))


header = b"id|flag|age|big|measure|empty|mixed\r\n"
records = [b"01|True|-4|18446744073709551615|2|NA|ok",
           b"02|FALSE|0|1|.5||NA", b"03|NA|1|0|1e2|NA|1"]
report = schema(header + b"\n".join(records), "-d", "|", "--header")
assert report == schema(header + b"\n".join(reversed(records)), "-d", "|", "--header")
assert report["rows"] == 3 and report["schema_version"] == 1
assert [c["type"] for c in report["columns"]] == [
    "text", "bool", "i64", "u64", "f64", "unknown", "text"]
assert [c["missing"] for c in report["columns"]] == [0, 1, 0, 0, 0, 3, 1]
assert report["columns"][0] == dict(name="id", index=1, type="text", missing=0)
assert schema(b"") == dict(schema_version=1, rows=0, columns=[])
assert schema(b"1\n2\n.\n", "--missing", ".")["columns"] == [
    dict(name=None, index=1, type="i64", missing=1)]
assert schema(b"NA\n", "--missing", "")["columns"][0]["type"] == "text"
assert schema(b'"\x00\t\xff\n', "--header")["columns"][0]["name"] == '"\x00'
assert schema(b'"\x00\t\xff\n', "--header")["columns"][1]["name_hex"] == "ff"
assert run("schema", data=b"0\t1\n1\ttrue\n") == b"column\ttype\tmissing\n1\ti64\t0\n2\ttext\t0\n"
for a, b, expected in [(b"-1", b"9223372036854775808", "text"),
                       (b"9007199254740993", b"1.0", "text"),
                       (b"9007199254740992", b"1.5", "f64"),
                       (b"0", b"false", "text")]:
    for values in ((a, b), (b, a)):
        assert schema(b"\n".join(values))["columns"][0]["type"] == expected
assert schema(b"1\n" * 40000 + b"oops")["columns"][0]["type"] == "text"
for bad in [b"", b"id\tid\n", b"id\tx\n1\n", b"\tx\n"]:
    err = run("schema", "--header", "--json", data=bad, code=3)
    assert json.loads(err)["error"]["code"] == 3
assert "schema" in {c["name"] for c in json.loads(run("commands", "--json"))["commands"]}
def filtered(data, where, *args):
    return run("filter", "--where", where, *args, data=data)


header = b"age\tgroup\tactive\r\n"
a = b"30\tcontrol\tTrue\r\n"
b = b"29.75\ttreated\tfalse\n"
c = b"NA\tcontrol\tFALSE\n"
d = b"3.1e1\tcontrol\tTRUE"
data = header + a + b + c + d
assert filtered(data, "age >= 30", "--header") == header + a + d
assert filtered(data, 'group == "control"', "--header") == header + a + c + d
assert filtered(data, "active==false", "--header") == header + b + c
assert filtered(data, "age != 30", "--header") == header + b + d
assert filtered(data, "age == null", "--header") == header + c
assert filtered(data, "1!=null", "--header") == header + a + b + d
assert filtered(data, "age > 100", "--header") == header
assert filtered(b"1|a\n2|b\n3|c", "2 <= 'b'", "-d", "|") == b"1|a\n2|b\n"
assert filtered(b"\n.\nNA\n", "1 == null", "--missing", ".") == b"\n.\n"
assert filtered(b"NA\n", '1=="NA"', "--missing", "") == b"NA\n"
assert filtered(b" 1\n1\n01\n", '1 == "01"') == b"01\n"
assert filtered(b"a\x00b\na\naa\n", "1 > 'a'") == b"a\x00b\naa\n"
assert filtered(b"x" * 80000 + b"\t2\n", "2>1") == b"x" * 80000 + b"\t2\n"
assert filtered(b"9007199254740993\n9007199254740992\n", "1 > 9007199254740992.0") == b"9007199254740993\n"
assert filtered(b"-1\n18446744073709551615\n", "1 < 18446744073709551615") == b"-1\n"
assert filtered(b"", "1 == true") == b""
for invalid in ["", "1", "== 3", "0 > 1", "1 = 2", "1 == abc", "1 > null",
                '1 == "bad', "1 > 1 && 2 < 2", "1 == 18446744073709551616", "1 == 1e999"]:
    run("filter", "--where", invalid, code=2)
run("filter", code=2)
run("filter", "--where", "age < 4", code=2)
run("filter", "--where", "1==1", "--where", "2==2", code=2)
run("filter", "--header", "--where", "missing > 1", data=data, code=3)
run("filter", "--where", "2 == true", data=b"x\tno\n", code=3)
run("filter", "--where", "1 == 1", data=b" 1\n", code=3)
p = subprocess.run([bx, "filter", "--header", "--where", "age > 20"],
                   input=header+a+b"bad\tx\ttrue\n", capture_output=True, timeout=5)
assert p.returncode == 3 and p.stdout == header+a and b"line 3, column 1" in p.stderr
assert "filter" in {c["name"] for c in json.loads(run("commands", "--json"))["commands"]}
data = b"condition\tx\r\nz\t2\na\tNA\nz\t4\na\t\nNA\t1\n\t8"
opts = ["--header", "--column", "x", "--group-by", "condition"]
grouped = stats(data, *opts)
assert grouped["rows"] == 6 and not grouped["sample"]
assert [entry["group"] for entry in grouped["groups"]] == ["z", "a", "NA", ""]
assert grouped["groups"][0] == dict(group="z", count=2, missing=0, min=2, max=4, sum=6,
                                    mean=3, variance=1, stddev=1)
assert grouped["groups"][1] == dict(group="a", count=0, missing=2, min=None, max=None,
                                    sum=0, mean=None, variance=None, stddev=None)
assert stats(data, "--header", "--group-by", "1", "-c", "x") == grouped
assert stats(data, "--header", "-c", "2", "--group-by", "condition") == grouped
assert run("stats", *opts, data=data).splitlines()[1] == b"z\t2\t0\t2\t4\t6\t3\t1\t1"
sample = stats(data, *opts, "--sample")
assert sample["sample"] and sample["groups"][0]["variance"] == 2
assert sample["groups"][2]["stddev"] is None
positional = ["-c", "2", "--group-by", "1"]
assert stats(b"", *positional)["groups"] == stats(b"condition\tx\n", *opts)["groups"] == []
binary = stats(b"\xff|.\n\x00|2\nA|3\n", *positional, "-d", "|", "--missing", ".")
assert binary["groups"][0]["group_hex"] == "ff" and binary["groups"][0]["missing"] == 1
assert binary["groups"][1]["group"] == "\x00"
for args in [["--group-by", "1"], ["-c", "2", "--group-by", "key"],
             ["-c", "2", "--group-by", "0"], positional + ["--group-by", "1"]]:
    run("stats", *args, code=2)
for bad, line in [(b"condition\tx\nq\tbad", 2), (b"condition\tx\nq\t1\nr", 3),
                  (b"condition\tx\nq\t1\nr\t1e400", 3), (b"condition\tv\n", 1)]:
    error = json.loads(run("stats", *opts, "--json", data=bad, code=3))["error"]
    assert error["line"] == line
assert b"column 2" in run("stats", *opts, data=b"condition\tx\nq\tbad", code=3)
run("stats", *positional, data=b"a\t1\nb\t1e200\nb\t0", code=3)
# Growth relocates both the packed key bytes and the group array.
many = b"".join(f"key-{i}\t{v}\n".encode() for v in [1, 3] for i in range(1500))
entries = stats(many, *positional)["groups"]
assert len(entries) == 1500
for i, entry in enumerate(entries):
    assert entry["group"] == f"key-{i}" and entry["mean"] == 2 and entry["variance"] == 1

# A selector is a position only if every byte is a digit, whatever its length.
huge = str(2**64)


def selected(selector, data, code=0):
    """Run one selector through every command, returning stdout or stderr."""
    return [run(*args, data=data, code=code) for args in [
        ("freq", "--header", "-c", selector),
        ("stats", "--header", "-c", selector),
        ("stats", "--header", "-c", selector, "--group-by", "1"),
        ("stats", "--header", "-c", "1", "--group-by", selector),
        ("select", "--header", "-c", selector),
        ("filter", "--header", "--where", selector + " > 1")]]


for column in [huge + "x", "9" * 60 + "_a", huge + "-1", str(2**64 - 1) + "x", "0x", "00x", "1x", "+1"]:
    data = f"id\t{column}\n1\t2\n3\t4\n".encode()
    expected = selected("2", data)
    # Grouped text output labels the key with the name, when given one.
    expected[3] = expected[3].replace(b"group\t", column.encode() + b"\t", 1)
    assert selected(column, data) == expected
    assert run("select", "-c", column, data=data) == f"{column}\n2\n4\n".encode()
    assert run("select", "-c", f"{column},01", data=data) == run("select", "-c", "2,1", data=data)
    for args in [("freq", "-c", column), ("stats", "-c", column),
                 ("stats", "-c", "1", "--group-by", column), ("filter", "--where", column + " > 1")]:
        assert b"named columns require --header" in run(*args, data=data, code=2)
    for err in selected(column, b"id\tother\n1\t2\n", code=3):
        assert b"unknown column name" in err and column.encode() in err

data = b"id\tn\n1\t2\n3\t4\n"
for position in ["02", "0" * 30 + "2"]:
    assert selected(position, data) == selected("2", data)
# Digits never name a column, even if the header contains the same bytes.
for bad in ["0", "00", huge, "9" * 60, "-1", "-1x", f"-{huge}x"]:
    selected(bad, f"id\t{bad}\n1\t2\n".encode(), code=2)
for err in selected(str(2**64 - 1), data, code=3):
    assert b"missing column" in err
# Counts are not selectors and keep the integer parser's precedence.
assert b"exceeds" in run("head", "-n", huge + "x", code=2)


# Values and names in reports, byte for byte. The pieces are written by hand.
# Together their sequences put each escape first, in the middle, last and next
# to every other. A value that is not UTF-8 escapes all its bytes from 0x80.
PIECES = {  # bytes: (text, JSON)
    b"a": (b"a", b"a"), "é".encode(): ("é".encode(), "é".encode()),
    b"\\": (rb"\\", rb"\\"), b'"': (b'"', rb'\"'), b"\t": (rb"\t", rb"\t"), b"\r": (rb"\r", rb"\r"),
    b"\0": (rb"\x00", rb"\u0000"), b"\x1f": (rb"\x1f", rb"\u001f"), b"\x7f": (rb"\x7f", rb"\u007f"),
    b"\xff": (rb"\xff", None)}


def check_values(values):
    """Values maps each value to its text and JSON forms. None means hexadecimal."""
    def member(name, value):
        form = values[value][1]
        return (b'{"%s_hex":"%s"' % (name, value.hex().encode()) if form is None
                else b'{"%s":"%s"' % (name, form))

    n, order = len(values), sorted(values)
    data = b"".join(value + b"|1\n" for value in values)
    args = ["freq", "-d", "|", "-c", "1"]
    percent = b"%.2f%%" % (100 / n)
    assert run(*args, data=data) == b"value\tcount\tpercent\n" + b"".join(
        values[value][0] + b"\t1\t" + percent + b"\n" for value in order)
    assert run(*args, "--json", data=data) == (
        b'{"schema_version":1,"total":%d,"distinct":%d,"frequencies":[' % (n, n) +
        b",".join(member(b"value", value) + b',"count":1}' for value in order) + b"]}\n")

    args = ["stats", "-d", "|", "-c", "2", "--group-by", "1"]
    assert run(*args, data=data) == (
        b"group\tcount\tmissing\tmin\tmax\tsum\tmean\tvariance\tstddev\n" +
        b"".join(text + b"\t1\t0\t1\t1\t1\t1\t0\t0\n" for text, _ in values.values()))
    assert run(*args, "--json", data=data) == (
        b'{"schema_version":1,"sample":false,"rows":%d,"groups":[' % n + b",".join(
            member(b"group", value) + b',"count":1,"missing":0,"min":1,"max":1,"sum":1,'
            b'"mean":1,"variance":0,"stddev":0}' for value in values) + b"]}\n")

    names = [value for value in values if value]  # A name cannot be empty.
    data = b"|".join(names) + b"|end\n"
    args = ["schema", "-d", "|", "--header"]
    assert run(*args, data=data) == b"column\ttype\tmissing\n" + b"".join(
        text + b"\tunknown\t0\n" for text in [values[name][0] for name in names] + [b"end"])
    assert run(*args, "--json", data=data) == b'{"schema_version":1,"rows":0,"columns":[' + b"".join(
        member(b"name", name) + b',"index":%d,"type":"unknown","missing":0},' % i
        for i, name in enumerate(names, 1)) + (
        b'{"name":"end","index":%d,"type":"unknown","missing":0}]}\n' % (len(names) + 1))


values = {}
for length in range(4):
    for pieces in itertools.product(PIECES, repeat=length):
        text = b"".join(PIECES[piece][0] for piece in pieces)
        form = b"".join(PIECES[piece][1] or b"" for piece in pieces)
        if b"\xff" in pieces:
            text, form = text.replace("é".encode(), rb"\xc3\xa9"), None
        values[b"".join(pieces)] = text, form
check_values(values)
# The limits of UTF-8: the last code point, then a surrogate, an overlong NUL,
# a code point that is too high and a cut sequence. Then values longer than
# any buffer, with escapes at the ends and inside.
long = b"x" * 70000
check_values({
    b"\xf4\x8f\xbf\xbf": (b"\xf4\x8f\xbf\xbf", b"\xf4\x8f\xbf\xbf"),
    b"\xed\xa0\x80": (rb"\xed\xa0\x80", None), b"\xc0\x80": (rb"\xc0\x80", None),
    b"\xf4\x90\x80\x80": (rb"\xf4\x90\x80\x80", None), b"a\xf0\x9f\x90": (rb"a\xf0\x9f\x90", None),
    long: (long, long), b"\0" + long + b'"' + long + b"\\":
        (rb"\x00" + long + b'"' + long + rb"\\", rb"\u0000" + long + rb'\"' + long + rb"\\"),
    long + b"\xff" + long: (long + rb"\xff" + long, None), b"\x01\x7f" * 40000:
        (rb"\x01\x7f" * 40000, rb"\u0001\u007f" * 40000)})
# Grouped text output labels the key with the name that was given.
assert run("stats", "--header", "-c", "n", "--group-by", 'a\\"\x1f', data=b'a\\"\x1f\tn\n').startswith(
    b'a\\\\"\\x1f\tcount\t')


# Pipeline reliability: late failures, closed consumers and write errors are
# different events. Keep the three groups separate. Timeouts only bound hangs.
TIMEOUT = 30


def sigpipe(disposition):
    """Set a child's SIGPIPE explicitly: Python ignores it, then restores it."""
    return dict(restore_signals=False,
                preexec_fn=lambda: signal.signal(signal.SIGPIPE, disposition))


def pipeline(*stages, data):
    """Run stages concurrently; return their statuses, stderrs and final stdout."""
    children, upstream = [], None
    with tempfile.TemporaryDirectory() as d:
        source, sink = Path(d, "in"), Path(d, "out")
        source.write_bytes(data)
        logs = [Path(d, f"err{i}") for i in range(len(stages))]
        try:
            for i, args in enumerate(stages):
                with (upstream or open(source, "rb")) as stdin, open(logs[i], "wb") as stderr, \
                        open(sink, "wb") as last:
                    # Leaving this block drops our read end: only the child keeps it.
                    child = subprocess.Popen(
                        args, stdin=stdin, stderr=stderr,
                        stdout=last if i == len(stages) - 1 else subprocess.PIPE,
                        **sigpipe(signal.SIG_DFL))
                children.append(child)
                upstream = child.stdout
            statuses = [child.wait(timeout=TIMEOUT) for child in children]
        finally:
            for child in children:
                if child.poll() is None:
                    child.kill()
                    child.wait()
                if child.stdout:
                    child.stdout.close()
        return statuses, [log.read_bytes() for log in logs], sink.read_bytes()


def shell_block(shell, block, cwd):
    """Run a block from docs/cli.md, returning its status and interleaved output."""
    with tempfile.TemporaryFile() as output:
        child = subprocess.Popen([shell, "-c", block], cwd=cwd, stdin=subprocess.DEVNULL,
                                 stdout=output, stderr=output, start_new_session=True,
                                 **sigpipe(signal.SIG_DFL))
        try:
            status = child.wait(timeout=TIMEOUT)
        finally:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGKILL)  # The stages too, not just Bash.
                child.wait()
        output.seek(0)
        return status, output.read()


def assert_write_error(args, p):
    assert p.returncode == 4, (args, p)
    if "--json" in args:
        error = json.loads(p.stderr)["error"]
        assert error.pop("errno") and error == dict(code=4, message="cannot write stdout"), p
    else:
        assert p.stderr.startswith(b"bx: cannot write stdout (stdout): "), (args, p)
        assert p.stderr.count(b"\n") == 1, (args, p)


def test_late_failure():
    keep = [bx, "filter", "--header", "--where", "age >= 30"]
    summarize = [bx, "stats", "--header", "-c", "expression", "--json"]
    with tempfile.TemporaryDirectory() as d:
        partial = Path(d, "partial")
        statuses, errors, out = pipeline(keep, ["tee", str(partial)], summarize,
                                         data=b"age\texpression\n31\t4\nbad\t10\n45\t6\n")
        assert statuses == [3, 0, 0], (statuses, errors)
        assert partial.read_bytes() == b"age\texpression\n31\t4\n"
    assert b"line 3, column 1: invalid number" in errors[0] and errors[1:] == [b"", b""], errors
    assert json.loads(out) == dict(schema_version=1, sample=False, count=1, missing=0, min=4,
                                   max=4, sum=4, mean=4, variance=0, stddev=0)


def test_guide_recipe():
    """Run the text of docs/cli.md, so that it cannot drift from what is tested."""
    guide = Path(__file__).resolve().parent.parent.joinpath("docs/cli.md").read_text(encoding="utf-8")
    section = guide.split("\n## Check pipelines\n")[1].split("\n## ")[0]
    blocks = re.findall(r"^```(\w+)\n(.*?)^```$", section, re.M | re.S)
    assert [language for language, _ in blocks] == ["bash", "text", "bash"], blocks
    (_, statuses), (_, transcript), (_, recipe) = blocks

    # macOS has an old /bin/bash, often with a newer one first in PATH.
    shells = {os.path.realpath(p) for p in [shutil.which("bash"), "/bin/bash"]
              if p and os.path.exists(p)}
    assert shells, "bash not found: it is required to test the pipeline recipe"
    for shell in sorted(shells):
        with tempfile.TemporaryDirectory() as d, tempfile.TemporaryDirectory() as seen:
            # Each stage lists the directory first, to show where output is staged.
            wrapper, table, report = Path(d, "bx"), Path(d, "ages.tsv"), Path(d, "report.json")
            wrapper.write_text(f'#!/bin/sh\nls > {shlex.quote(seen)}/"$1"\n'
                               f'exec {shlex.quote(bx)} "$@"\n')
            wrapper.chmod(0o755)
            files = ["ages.tsv", "bx", "report.json"]

            status, output = shell_block(shell, statuses, d)
            assert status == 0 and output.decode() == transcript, (shell, status, output)

            # The table still has its bad row. The recipe must publish nothing.
            report.write_bytes(b"old\n")
            old = report.stat()
            status, output = shell_block(shell, recipe, d)
            assert status == 3 and output.decode() == transcript.splitlines(True)[0], (shell, status, output)
            assert report.read_bytes() == b"old\n" and report.stat().st_ino == old.st_ino
            assert sorted(os.listdir(d)) == files, (shell, os.listdir(d))

            table.write_bytes(b"age\texpression\n31\t4\n20\t9\n45\t10\n")
            status, output = shell_block(shell, recipe, d)
            assert status == 0 and output == b"", (shell, status, output)
            result = json.loads(report.read_bytes())
            assert result["count"] == 2 and result["mean"] == 7
            assert sorted(os.listdir(d)) == files, (shell, os.listdir(d))
            # Renamed from a sibling rather than rewritten, with ordinary permissions.
            assert report.stat().st_ino != old.st_ino and report.stat().st_mode == old.st_mode
            for stage in ["filter", "stats"]:
                staged = set(Path(seen, stage).read_text().split()) - set(files)
                assert len(staged) == 1 and staged.pop().startswith("report.json."), (shell, stage)


def test_closed_consumer():
    # The report fails at the final flush, the longer stream while filtering.
    for args, data in [(("inspect", "--json"), b"a\n"),
                       (("filter", "--where", "1 > 0"), b"1\n" * 500000)]:
        for disposition in [signal.SIG_DFL, signal.SIG_IGN]:
            read, write = os.pipe()
            os.close(read)  # Before launch: no race with the first write.
            try:
                p = subprocess.run([bx, *args], input=data, stdout=write, stderr=subprocess.PIPE,
                                   timeout=TIMEOUT, **sigpipe(disposition))
            finally:
                os.close(write)
            if disposition == signal.SIG_DFL:
                assert p.returncode == -signal.SIGPIPE and p.stderr == b"", (args, p)
            else:
                assert_write_error(args, p)


def test_early_consumer():
    # 8 MiB cannot fit in the pipe, so the filter must still be writing.
    statuses, errors, out = pipeline([bx, "filter", "--where", "1 > 0"], [bx, "head", "-n", "1"],
                                     data=b"1\n" * (4 << 20))
    assert statuses == [-signal.SIGPIPE, 0] and errors == [b"", b""], (statuses, errors)
    assert out == b"1\n"


def test_write_error():
    # A read-only descriptor rejects writes on every platform, even for root.
    with open(os.devnull, "rb") as unwritable:
        for args, data in [(("inspect",), b"1\n"), (("inspect", "--json"), b"1\n"),
                           (("stats", "--json"), b"1\n"), (("head",), b"1\n"),
                           (("filter", "--where", "1 > 0"), b"1\n"),
                           (("filter", "--where", "1 > 0"), b"1\n" * 500000)]:
            p = subprocess.run([bx, *args], input=data, stdout=unwritable,
                               stderr=subprocess.PIPE, timeout=TIMEOUT)
            assert_write_error(args, p)


def test_write_error_in_value():
    """The output fails after 100,000 bytes, in the middle of a long value."""
    def limit():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (100000, resource.getrlimit(resource.RLIMIT_FSIZE)[1]))

    table = b'ab\x01"' * 40000 + b"|1\n"
    for command in [["freq"], ["stats", "-c", "2", "--group-by", "1"], ["schema", "--header"]]:
        for args in [command + ["-d", "|"], command + ["-d", "|", "--json"]]:
            with tempfile.TemporaryFile() as output:
                p = subprocess.run([bx, *args], input=table, stdout=output, stderr=subprocess.PIPE,
                                   timeout=TIMEOUT, restore_signals=False, preexec_fn=limit)
                assert_write_error(args, p)
                if "--json" in args:
                    assert json.loads(p.stderr)["error"]["errno"] == errno.EFBIG, p
                else:
                    assert p.stderr.endswith(f": {os.strerror(errno.EFBIG)}\n".encode()), p
                output.seek(0)
                assert output.read() == run(*args, data=table)[:100000], args


def test_closed_stdout():
    """Only output needs an open stdout, except that a sort always does."""
    keep = ["filter", "--where", "1 > 5"]
    silent = [(["head", "-n", "0"], b"1\n"), (["head"], b""), (keep, b"1\n"), (keep, b""),
              (["select", "-c", "1"], b"")]
    failing = [(["sort", "--text", "1"], b""), (["head"], b"1\n"), (["inspect"], b""),
               (["inspect", "--json"], b""), (["fastq", "stats"], b""), (["--help"], b""), (["--version"], b""),
               (["commands", "--json"], b"")]
    with tempfile.TemporaryDirectory() as d:
        table = Path(d, "table")
        for args, data in silent + failing:
            table.write_bytes(data)
            # The file gets the descriptor of stdout until bx moves it.
            for file in [[], [str(table)]] if (args, data) in silent else [[]]:
                p = subprocess.run(["/bin/sh", "-c", 'exec "$@" >&-', "sh", bx, *args, *file],
                                   input=data, capture_output=True, timeout=TIMEOUT)
                if (args, data) in silent:
                    assert (p.returncode, p.stdout, p.stderr) == (0, b"", b""), (args, file, p)
                else:
                    assert_write_error(args, p)
            assert table.read_bytes() == data


def test_input_unchanged():
    """A file must not take a closed standard descriptor: output would overwrite it."""
    rows = b"".join(b"%d\n" % i for i in range(30000))  # longer than any stdio buffer
    text, packed = ["/dev/fd/3"], ["--gzip", "/dev/fd/3"]
    cases = [(args + text, rows, 0) for args in [
        ["head", "-n", "99999999"], ["filter", "--where", "1 >= 0"], ["select", "-c", "1"],
        ["sort", "--text", "1"], ["freq"], ["freq", "--json"], ["stats", "-c", "1", "--group-by", "1"]]]
    cases += [(args + packed, gzip.compress(rows, 1), 0) for args in [
        ["head", "-n", "99999999"], ["filter", "--where", "1 >= 0"], ["select", "-c", "1"]]]
    cases += [(args + text, rows + b"bad\n", 3) for args in [
        ["stats"], ["stats", "--json"], ["filter", "--where", "1 < 0"], ["fastq", "stats"]]]
    cases.append((["fastq", "stats", *text], b"@r\nACGT\n+\nIIII\n" * 9000, 0))
    with tempfile.TemporaryDirectory() as d:
        table = Path(d, "table")
        for args, data, code in cases:
            expected = None
            for closed in ["", ">&-", "<&- >&-", "2>&-", "<&- 2>&-", "<&- >&- 2>&-"]:
                table.write_bytes(data)
                # macOS opens /dev/fd/3 as a duplicate, here writable. Linux opens
                # the file again, only for reading.
                p = subprocess.run(["/bin/sh", "-c", f'exec "$@" 3<>"$0" {closed}', str(table), bx, *args],
                                   stdin=subprocess.DEVNULL, capture_output=True, timeout=TIMEOUT)
                assert table.read_bytes() == data, (args, closed, "input changed")
                if " >&-" in " " + closed and not code:
                    assert p.returncode == 4 and not p.stdout, (args, closed, p.returncode)
                    if "2>&-" not in closed:
                        assert_write_error(args, p)
                    continue
                expected = expected or p
                assert p.returncode == code and p.stdout == expected.stdout, (args, closed, p.returncode)
                assert p.stderr == (b"" if "2>&-" in closed else expected.stderr), (args, closed, p.stderr)
                assert bool(p.stdout) == (code == 0), (args, closed)


def test_closed_descriptors():
    """/dev/stdin still fails if stdin is closed. Temporary files do not get descriptor 2."""
    for path in ["-", "/dev/stdin", "/dev/fd/0"]:
        p = subprocess.run(["/bin/sh", "-c", 'exec "$@" <&-', "sh", bx, "inspect", path],
                           capture_output=True, timeout=TIMEOUT)
        assert p.returncode == 4 and not p.stdout and p.stderr.endswith(b"\n"), (path, p)
    if not os.path.exists("/proc/self/fd"):
        return
    with tempfile.TemporaryFile() as out, subprocess.Popen(
            ["/bin/sh", "-c", 'exec "$@" 2>&-', "sh", bx, "sort", "--text", "1", "--memory", "1M"],
            stdin=subprocess.PIPE, stdout=out) as p:
        rows = b"1\n" * (1 << 20)
        p.stdin.write(rows)  # returns once all but a pipe's worth is read, so after a spill
        taken = os.readlink(f"/proc/{p.pid}/fd/2")
        p.stdin.close()
        assert p.wait(timeout=TIMEOUT) == 0 and taken == os.devnull, (p.returncode, taken)
        out.seek(0)
        assert out.read() == rows


# A command that reads its own output never ends. The limit ends it, in any such test.
GROWTH = 1 << 20


def run_shell(args, redirect, cwd, **streams):
    """Run bx with a shell's redirections and a file size limit."""
    def limit():
        signal.signal(signal.SIGPIPE, signal.SIG_DFL)
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (GROWTH, resource.getrlimit(resource.RLIMIT_FSIZE)[1]))

    streams = streams or dict(stdin=subprocess.DEVNULL, capture_output=True)
    return subprocess.run(["/bin/sh", "-c", f'exec "$@" {redirect}', "sh", bx, *args], cwd=cwd,
                          timeout=TIMEOUT, restore_signals=False, preexec_fn=limit, **streams)


def assert_same_file(args, redirect, p, name):
    message = "input and output are the same file"
    if "--json" in args:
        assert json.loads(p.stderr) == dict(schema_version=1, error=dict(
            code=4, message=message + "; write to another file")), (args, redirect, p)
    else:
        assert p.stderr == f"bx: {message} ({name}); write to another file\n".encode(), (args, redirect, p)
    assert p.returncode == 4 and not p.stdout, (args, redirect, p)


def test_same_file():
    """bx stops before it reads or writes if the output is the input file."""
    rows = b"".join(b"%d\n" % (i % 1000) for i in range(30000))  # longer than any stdio buffer
    head, sort = ["head", "-n", "99999999"], ["sort", "--text", "1"]
    # A sort of this much data would need the directory, which does not exist.
    spill = [*sort, "--memory", "1M", "--temp-dir", "missing"]
    commands = [head, ["filter", "--where", "1 >= 0"], ["select", "-c", "1"], sort, spill, ["inspect"],
                ["freq"], ["stats", "-c", "1"], ["schema"], ["validate"], ["fastq", "stats"]]
    cases = [(args, "a", ">> a", "a", rows) for args in commands]
    cases += [([*args, "--json"], "a", ">> a", "a", rows) for args in commands[5:]]
    for args in [head, sort]:
        cases += [(args, file, redirect, name, rows) for file, redirect, name in [
            (None, "< a >> a", "stdin"), ("-", "< a >> a", "stdin"), (None, "<> a >&0", "stdin"),
            ("a", "1<> a", "a"), ("link", ">> a", "link"), ("a", ">> link", "a"),
            ("hard", ">> a", "hard"), ("/dev/fd/3", "3< a >> a", "/dev/fd/3")]]
        cases.append(([*args, "--gzip"], "a", ">> a", "a", gzip.compress(rows, 1)))
    # Even if nothing would be written, or nothing is left to read.
    cases += [(["head", "-n", "0"], "a", ">> a", "a", rows), (head, "a", ">> a", "a", b""),
              (["inspect", "--json"], None, "< a >> a", "stdin", b"")]
    # Invalid data is not reported, because it is not read.
    cases += [(["stats"], "a", ">> a", "a", b"x\n"), (["stats", "--json"], "a", ">> a", "a", b"x\n"),
              (["validate"], "a", ">> a", "a", b"1\t2\n3\n")]
    with tempfile.TemporaryDirectory() as d:
        table = Path(d, "a")
        table.touch()
        Path(d, "link").symlink_to("a")
        os.link(table, Path(d, "hard"))
        for args, file, redirect, name, data in cases:
            table.write_bytes(data)
            p = run_shell([*args, *[file] * (file is not None)], redirect, d)
            assert table.read_bytes() == data, (args, file, redirect, "input changed")
            assert_same_file(args, redirect, p, name)
        # The shell has emptied this file before bx starts.
        for file, redirect, name in [("a", "> a", "a"), (None, "< a > a", "stdin")]:
            table.write_bytes(rows)
            assert_same_file(sort, redirect, run_shell([*sort, *[file] * (file is not None)], redirect, d), name)
            assert table.read_bytes() == b""
        # Errors that come before any input is open still do.
        table.write_bytes(rows)
        for args, code, error in [(["head", "-x", "a"], 2, b"unknown option"),
                                  (["select", "-c", "1,", "a"], 2, b"expected nonempty names"),
                                  (["head", "missing"], 4, b"cannot open input (missing)")]:
            p = run_shell(args, ">> a", d)
            assert p.returncode == code and error in p.stderr and table.read_bytes() == rows, (args, p)


def test_same_file_unread():
    """The refusal leaves an inherited input at its offset."""
    with tempfile.TemporaryDirectory() as d:
        table = Path(d, "a")
        for args in [["head"], ["stats"], ["sort", "--text", "1"]]:
            for start in [0, 2]:
                table.write_bytes(b"1\n2\n3\n")
                stdin = os.open(table, os.O_RDONLY)
                # At exit, libc can undo what it read ahead. If SIGPIPE ends bx at its
                # message, that does not happen, so any read shows.
                closed, stderr = os.pipe()
                os.close(closed)
                for stream in [subprocess.PIPE, stderr]:
                    os.lseek(stdin, start, os.SEEK_SET)
                    p = run_shell(args, ">> a", d, stdin=stdin, stdout=subprocess.PIPE, stderr=stream)
                    offset = os.lseek(stdin, 0, os.SEEK_CUR)
                    assert offset == start, (args, start, offset, p)
                    if stream == stderr:
                        assert p.returncode == -signal.SIGPIPE, (args, p)
                    else:
                        assert_same_file(args, ">> a", p, "stdin")
                os.close(stdin)
                os.close(stderr)


def test_different_files():
    """Only a regular file on both sides is refused."""
    rows = b"2\n1\n"
    with tempfile.TemporaryDirectory() as d:
        table, out = Path(d, "a"), Path(d, "b")
        table.write_bytes(rows)
        out.touch()
        os.link(out, Path(d, "hard"))
        for args, result in [(["head"], rows), (["sort", "--text", "1"], b"1\n2\n")]:
            for file, redirect in [("a", "> b"), ("a", ">> b"), ("a", ">> hard"), ("a", "1<> b"), ("-", "< a >> b")]:
                out.write_bytes(b"")
                p = run_shell([*args, file], redirect, d)
                assert (p.returncode, p.stderr, out.read_bytes()) == (0, b"", result), (args, redirect, p)
            for file, redirect in [("/dev/null", "> /dev/null"), ("-", "< /dev/null >> /dev/null")]:
                p = run_shell([*args, file], redirect, d)
                assert (p.returncode, p.stderr) == (0, b""), (args, redirect, p)
        assert table.read_bytes() == rows
        # One pipe, then one terminal, as both input and output.
        os.mkfifo(Path(d, "pipe"))
        pipe = os.open(Path(d, "pipe"), os.O_RDWR)
        user, terminal = os.openpty()
        for write, both, read in [(pipe, pipe, pipe), (user, terminal, user)]:
            os.write(write, b"1\n")
            p = run_shell(["head", "-n", "1"], "", d, stdin=both, stdout=both, stderr=subprocess.PIPE)
            assert (p.returncode, p.stderr) == (0, b"") and os.read(read, 1) == b"1", p
        for fd in [pipe, user, terminal]:
            os.close(fd)


# 1. Late failure.
test_late_failure()
test_guide_recipe()
# 2. Closed consumer.
test_closed_consumer()
test_early_consumer()
# 3. Ordinary write error.
test_write_error()
test_write_error_in_value()
test_closed_stdout()
# 4. Closed standard descriptors.
test_input_unchanged()
test_closed_descriptors()
# 5. Output to the input file.
test_same_file()
test_same_file_unread()
test_different_files()
print("CLI tests passed")
