import json
import math
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

bx = str(Path(sys.argv[1]).resolve())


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
print("CLI tests passed")
