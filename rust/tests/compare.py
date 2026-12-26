#!/usr/bin/env python3
"""compare.py <C++ folder> <Rust folder> <fixtures folder> [rounds]: both versions of Materia write their settings into the same made-up
game, once per graphics mode and set of choices, and every file must hold the same lines.

The C++ folder holds Materia.exe and version.dll, the Rust folder Materia-Rust.exe and materia_loader.dll. WINE names the
Wine command. The choices are the same on every run: round n picks choice n of each setting, then random ones follow."""
import os, random, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
WINE = os.environ.get("WINE", "wine")
CPP, RUST, FIXTURES = (os.path.abspath(p) for p in sys.argv[1:4])
ROUNDS = int(sys.argv[4]) if len(sys.argv) > 4 else 20
STACKS = ["DX11", "DX12", "DX12N", "OFF", "LUMA12"]
CONFIG = "docs/My Games/FINAL FANTASY VII REMAKE/Saved/Config/WindowsNoEditor/Engine.ini"

source = open(os.path.join(HERE, "../app/src/options.rs"), encoding="utf-8").read()
options = [
    (re.search(r'key: "(\w+)"', o)[1], o.count("Choice {"))
    for o in re.split(r"\n    Opt \{", source)[1:]
]


def picks(n):
    r = random.Random(n)
    return [f"{k}={n % c if n < 14 else r.randrange(c)}" for k, c in options]


def plain(data):
    """The lines, without what differs on purpose: names, versions and times."""
    t = data.decode("utf-16") if data[:2] in (b"\xff\xfe", b"\xfe\xff") else data.decode("utf-8", "replace")
    t = re.sub(r"4\.17\.\d+(-rust\.\d+)?", "VERSION", t)
    t = re.sub(r"Materia \(Rust preview\)|Materia-Rust|Materia Rust", "Materia", t)
    t = t.replace("materia-rust", "materia").replace("Materia preview", "Materia")
    t = re.sub(r"(?m)^; [^:>\n]{3,40}: ", "; NAME: ", t)  # a few settings have shorter names
    return [l.rstrip() for l in t.splitlines()]


# The Rust version writes these too, with the values the loader uses without them.
DEFAULTS = {
    "[Advanced] ExitGuardSeconds=3", "[Advanced] ReassertSeconds=20", "[Advanced] SafeMode=1",
    "[FOV] Hotkeys=1", "[FOV] Recommended=90", "[FOV] Step=5", "[FOV] Value=90",
}


def values(lines):
    """A settings file of the loader: what counts are the values, not their order or the comments between them."""
    out, section = set(), ""
    for l in lines:
        if l.startswith("["):
            section = l
        elif "=" in l and not l.startswith(";"):
            out.add(section + " " + l)
    return sorted(out)


def play(job):
    stack, n = job
    out = []
    for folder, exe, dll in ((CPP, "Materia.exe", "version.dll"), (RUST, "Materia-Rust.exe", "materia_loader.dll")):
        with tempfile.TemporaryDirectory() as t:
            game, app = f"{t}/game/End/Binaries/Win64", f"{t}/app"
            os.makedirs(game), os.makedirs(app), os.makedirs(os.path.dirname(f"{t}/{CONFIG}"))
            shutil.copy(f"{FIXTURES}/ff7remake_.exe", game)
            shutil.copy(f"{folder}/{exe}", app), shutil.copy(f"{folder}/{dll}", app)
            open(f"{t}/{CONFIG}", "w").write("[Core.System]\nPaths=../../../Engine/Content\n\n[SystemSettings]\nr.Mine=1\n")
            sets = [a for p in picks(n) for a in ("--set", p)]
            args = ["--dir", "Z:" + game.replace("/", "\\"), "--docs", "Z:" + t.replace("/", "\\") + "\\docs"]
            subprocess.run([WINE, f"{app}/{exe}", *args, "--apply", "--stack", stack, *sets],
                           cwd=app, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=100)
            files = {}
            for where in (game, os.path.dirname(f"{t}/{CONFIG}")):
                for f in os.listdir(where):
                    if f.endswith((".ini", ".txt")):
                        lines = plain(open(f"{where}/{f}", "rb").read())
                        files[f] = values(lines) if f == "ff7r_loader.ini" else lines
            out.append(files)
    a, b = out
    extra = set(b.get("ff7r_loader.ini", [])) - set(a.get("ff7r_loader.ini", []))
    b["ff7r_loader.ini"] = [l for l in b.get("ff7r_loader.ini", []) if l not in extra & DEFAULTS]
    bad = [] if a and "ff7r_loader.ini" in a else ["the C++ version wrote nothing"]
    for f in sorted(a.keys() | b.keys()):
        if a.get(f) != b.get(f):
            gone = [l for l in a.get(f) or ["(no file)"] if l not in (b.get(f) or [])]
            new = [l for l in b.get(f) or ["(no file)"] if l not in (a.get(f) or [])]
            bad.append(f"{f}: only C++ {gone[:6]}, only Rust {new[:6]}" if gone or new else f"{f}: another order")
    return stack, n, bad


jobs = [(s, n) for n in range(ROUNDS) for s in STACKS]
wrong = 0
with ThreadPoolExecutor(int(os.environ.get("JOBS", "8"))) as pool:
    for stack, n, bad in pool.map(play, jobs):
        wrong += bool(bad)
        for b in bad:
            print(f"DIFFERENT {stack} round {n}: {b}")
print(f"{len(jobs)} runs of both versions with {len(options)} settings, {wrong} different")
sys.exit(bool(wrong))
