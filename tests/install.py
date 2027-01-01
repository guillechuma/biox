"""Install into temporary directories, build against the result and uninstall it."""
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

make, cc = (shlex.split(arg) for arg in sys.argv[1:3])
FILES = ["bin/bx", "include/biox.h", "lib/libbiox.a", "lib/pkgconfig/biox.pc"]


def run(*args, **options):
    return subprocess.run(args, check=True, capture_output=True, text=True, timeout=120, **options).stdout


def installed(root):
    return sorted(str(p.relative_to(root)) for p in root.rglob("*") if p.is_file())


with tempfile.TemporaryDirectory() as d:
    d = Path(d).resolve()

    # A package build: files go below DESTDIR, but biox.pc names the final place.
    stage = d / "stage dir"
    run(*make, "install", f"DESTDIR={stage}", "prefix=/opt/biox")
    assert installed(stage / "opt/biox") == FILES, installed(stage)
    assert "prefix=/opt/biox\n" in (stage / "opt/biox/lib/pkgconfig/biox.pc").read_text()

    usr = d / "usr"
    run(*make, "install", "DESTDIR=", f"prefix={usr}")
    assert installed(usr) == FILES, installed(usr)
    version = run(usr / "bin/bx", "--version")
    if shutil.which("pkg-config"):
        env = dict(os.environ, PKG_CONFIG_PATH=str(usr / "lib/pkgconfig"))
        assert version == f"bx {run('pkg-config', '--modversion', 'biox', env=env)}", version
        flags = run("pkg-config", "--cflags", "--libs", "biox", env=env).split()
        for program in ["consumer", "gzip_consumer"]:
            run(*cc, "-std=c17", f"tests/{program}.c", *flags, "-o", d / program)
        assert run(d / "consumer", input="a\nb\n").startswith("2 ")
    else:
        print("no pkg-config: biox.pc was not used")

    (usr / "lib/other").touch()
    run(*make, "uninstall", "DESTDIR=", f"prefix={usr}")
    assert installed(usr) == ["lib/other"], installed(usr)

    # The quoted ~ would otherwise create a directory with that name.
    bad = d / "bad"
    for target in ["install", "uninstall"]:
        p = subprocess.run([*make, target, f"DESTDIR={bad}/", "prefix=~/biox"], capture_output=True, text=True)
        assert p.returncode and "not an absolute path: ~/biox" in p.stderr, p
    assert not bad.exists()

print("Install tests passed")
