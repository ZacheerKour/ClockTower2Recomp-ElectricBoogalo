#!/usr/bin/env python3
"""Fail if a git repo tracks something that looks like game data, generated code or private details.

  python repo_guard.py [--root DIR] [--ban NAME]... [--allow PATH]...   check tracked files
  python repo_guard.py --history [same options]                         check every blob in every commit
  python repo_guard.py --selftest                                       prove each rule fires

It is a net, not proof: read the tracked file list yourself before the first push.
"""
import argparse, os, re, subprocess, sys, tempfile
from pathlib import Path, PurePosixPath

BAD_EXT = {".iso", ".bin", ".cue", ".chd", ".img", ".cso", ".mdf", ".mds", ".ccd", ".pbp", ".ecm", ".gcm", ".rvz", ".wbfs",
           ".z64", ".n64", ".v64", ".elf", ".xbe", ".xex", ".rom", ".7z", ".zip", ".rar", ".exe", ".dll", ".pdb",
           ".mcd", ".mcr", ".ps2", ".psu", ".sav", ".state", ".pst", ".dmp", ".tim", ".str", ".xa", ".xmv", ".pss"}
BAD_DIR = {"gen", "generated", "extracted", "dumps", "saves", "sidefill", "launcher-art"}
GEN_BANNER = re.compile(rb"(?i)(auto-?generated|@generated|generated (by|from) \w*recomp)")
BIOS = (b"Sony Computer Entertainment", b"System ROM Version")
HOME = re.compile(r"(?i)(?:[a-z]:[\\/]+Users|(?<![\w.~-])/(?:[a-z]/)?(?:Users|home))[\\/]+([^\\/\s'\"`<>*%$:;,)\]]+)")
HOME_OK = {"public", "default", "you", "me", "user", "username", "name", "yourname", "runner"}
MAIL = re.compile(r"(?<![A-Za-z0-9._%+-])[A-Za-z0-9._%+-]{1,64}@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+")
MAIL_OK = ("noreply.github.com", "noreply@github.com", "noreply@anthropic.com", "git@github.com", "example.com", "example.org")
MAX_SIZE = 5 * 1024 * 1024


def check(path, data, ban=()):
    p, out = PurePosixPath(path), []
    if p.suffix.lower() in BAD_EXT:
        out.append("game-like or binary file type")
    if {d.lower() for d in p.parts[:-1]} & BAD_DIR:
        out.append("folder for generated or extracted files")
    if p.name.lower() in {b.lower() for b in ban}:
        out.append("banned file name")
    if len(data) > MAX_SIZE:
        out.append("over 5 MB")
    if len(data) >= 64 * 1024 and all(m in data for m in BIOS):
        out.append("PlayStation BIOS strings")
    if p.suffix.lower() in {".c", ".cc", ".cpp", ".h", ".inc"} and GEN_BANNER.search(data[:2048]):
        out.append("generated-code banner")
    if b"\0" not in data[:8192]:
        text = data.decode("utf-8", "replace")
        out += [f"home folder path: {m.group()}" for m in HOME.finditer(text) if m.group(1).lower() not in HOME_OK]
        out += [f"e-mail address: {m.group()}" for m in MAIL.finditer(text) if not m.group().lower().endswith(MAIL_OK)]
    return out


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], stdout=subprocess.PIPE, check=True).stdout


def tracked(root):
    """(path, bytes) as staged, so the result matches what a commit would contain."""
    for line in git(root, "ls-files", "-s", "-z").decode("utf-8", "replace").split("\0"):
        if line:
            meta, path = line.split("\t", 1)
            mode, sha, _ = meta.split()
            if mode != "160000":  # submodule pointer, no content here
                yield path, sha


def history(root):
    for line in git(root, "rev-list", "--all", "--objects").decode("utf-8", "replace").splitlines():
        sha, _, path = line.partition(" ")
        if path:
            yield path, sha


def scan(root, every_commit=False, ban=(), allow=()):
    found, count = [], 0
    with subprocess.Popen(["git", "-C", str(root), "cat-file", "--batch"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as cat:
        for path, sha in (history if every_commit else tracked)(root):
            if path in allow:
                continue
            cat.stdin.write(sha.encode() + b"\n")
            cat.stdin.flush()
            _, kind, size = cat.stdout.readline().split()
            data = cat.stdout.read(int(size) + 1)[:-1]
            if kind == b"blob":
                count += 1
                found += [(path, sha[:9], why) for why in check(path, data, ban)]
    if every_commit:
        for who in set(git(root, "log", "--all", "--format=%ae%n%ce").decode("utf-8", "replace").split()):
            if not who.lower().endswith(MAIL_OK):
                found.append(("(commit author)", "-", f"e-mail address: {who}"))
    return found, count


def selftest():
    home = "C:" + "/Users/" + "somebody/x"
    mail = "somebody" + "@" + "mail.test"
    for path, data, word in [
        ("a/disc.ISO", b"", "file type"), ("src/gen/x.c", b"", "folder"), ("GAME.DAT", b"", "banned"),
        ("big.txt", b"x" * (MAX_SIZE + 1), "5 MB"), ("b.dat", b" ".join(BIOS) + bytes(1 << 16), "BIOS"),
        ("x.c", b"// Auto-generated", "banner"), ("n.md", home.encode(), "home"), ("m.md", mail.encode(), "e-mail")]:
        assert any(word in w for w in check(path, data, ban=["game.dat"])), path
    clean = b"See C:/Users/<you>/Games, https://github.com/a/b and user@users.noreply.github.com"
    assert check("docs/ok.md", clean) == [], check("docs/ok.md", clean)
    assert check("tools/repo_guard.py", Path(__file__).read_bytes()) == []  # must not flag itself
    with tempfile.TemporaryDirectory() as d:
        run = lambda *a: git(d, "-c", "user.name=t", "-c", "user.email=t@users.noreply.github.com", *a)
        run("init", "-q")
        Path(d, "disc.iso").write_bytes(b"x"); Path(d, "ok.txt").write_bytes(b"ok")
        run("add", "-A"); run("commit", "-qm", "1")
        assert [f[0] for f in scan(d)[0]] == ["disc.iso"]
        run("rm", "-q", "disc.iso"); run("commit", "-qm", "2")
        assert scan(d) == ([], 1)
        assert [f[0] for f in scan(d, every_commit=True)[0]] == ["disc.iso"]  # deleted, but still in history
    print("selftest ok")


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("--root", default=os.getcwd())
    a.add_argument("--history", action="store_true")
    a.add_argument("--ban", action="append", default=[], help="file name that must never be tracked")
    a.add_argument("--allow", action="append", default=[], help="exact repo path to skip")
    a.add_argument("--selftest", action="store_true")
    o = a.parse_args()
    if o.selftest:
        return selftest()
    found, count = scan(o.root, o.history, o.ban, o.allow)
    for path, sha, why in found:
        print(f"{path} [{sha}]: {why}")
    print(f"{'FAILED' if found else 'ok'}: {count} files checked, {len(found)} problems")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
