#!/usr/bin/env python3
"""Builds the trade harness: a command line program, or one web page.

  python3 build.py cli OUT_DIR                 needs a C compiler (CC, default cc)
  python3 build.py web OUT_DIR                 needs Emscripten's emcc on the PATH
  python3 build.py stand-in OUT_DIR            needs GBDK 4.3's lcc on the PATH

SameBoy's core is downloaded once into OUT_DIR, at a pinned version and
checksum. It is not part of this repository. See README.md.
Released under the GNU General Public License v3.0.
"""
import concurrent.futures
import hashlib
import html
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
TRADE = HERE.parent.parent / "components" / "trade"
VERSION = "1.0.2"
URL = f"https://codeload.github.com/LIJI32/SameBoy/tar.gz/refs/tags/v{VERSION}"
SHA256 = "2dadfcc71cb7a425bfde497087c85ec2999213e519e9ed5ee06f0d57fee38c51"
SKIP = {"debugger.c", "sm83_disassembler.c", "symbol_hash.c", "cheats.c", "cheat_search.c", "rewind.c"}
DEFINES = ["-D_GNU_SOURCE", "-DGB_DISABLE_REWIND", "-DGB_DISABLE_DEBUGGER", "-DGB_DISABLE_CHEATS",
           "-DGB_DISABLE_CHEAT_SEARCH", f'-DGB_VERSION="{VERSION}"', '-DGB_COPYRIGHT_YEAR="2025"']


def sameboy(out):
    root = out / f"SameBoy-{VERSION}"
    if root.is_dir():
        return root
    data = urllib.request.urlopen(URL, timeout=60).read()
    if hashlib.sha256(data).hexdigest() != SHA256:
        sys.exit("SameBoy's download does not have the expected checksum.")
    archive = out / "sameboy.tar.gz"
    archive.write_bytes(data)
    with tarfile.open(archive) as t:
        t.extractall(out, filter="data")
    return root


def compile_all(cc, out, extra):
    root = sameboy(out)
    objects = out / ("obj-" + pathlib.Path(cc).stem)
    objects.mkdir(exist_ok=True)
    core = [f for f in sorted((root / "Core").glob("*.c")) if f.name not in SKIP]
    ours = sorted(HERE.glob("*.c")) + [TRADE / f"trade_{n}.c" for n in ("link", "wire", "deal", "make", "data")] + extra
    if extra:
        ours.remove(HERE / "main.c")
    jobs = [([cc, "-O2", "-std=gnu11", "-w", "-DGB_INTERNAL", *DEFINES, f"-I{root}", "-c", str(f)], f) for f in core]
    jobs += [([cc, "-O2", "-std=gnu11", "-Wall", "-Wextra", *DEFINES, "-isystem", str(root), f"-I{HERE}", f"-I{TRADE}",
               "-c", str(f)], f) for f in ours]

    def run(job):
        target = objects / (job[1].parent.name + "-" + job[1].stem + ".o")
        subprocess.run([*job[0], "-o", str(target)], check=True)
        return str(target)

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        return list(pool.map(run, jobs))


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("cli", "web", "stand-in"):
        sys.exit(__doc__)
    out = pathlib.Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if sys.argv[1] == "stand-in":
        target = out / "stand_in.gbc"
        subprocess.run([shutil.which("lcc") or sys.exit("GBDK's lcc is not on the PATH."), "-Wm-yC", "-Wl-yt0x10", "-Wl-yo4", "-Wl-ya4", "-Wm-ynSTANDIN",
                        "-o", str(target), str(HERE / "test_game" / "test_game.c")], check=True)
    elif sys.argv[1] == "cli":
        cc = os.environ.get("CC", "cc")
        target = out / "trade_harness"
        subprocess.run([cc, *compile_all(cc, out, []), "-lm", "-o", str(target)], check=True)
    else:
        code = out / "harness.js"
        subprocess.run(["emcc", "-O2", *compile_all("emcc", out, [HERE / "web" / "web.c"]), "-o", str(code),
                        "-sSINGLE_FILE", "-sMODULARIZE", "-sEXPORT_NAME=Harness", "-sENVIRONMENT=worker",
                        "-sALLOW_MEMORY_GROWTH", "-sSTACK_SIZE=1MB", "-sEXPORTED_FUNCTIONS=_malloc",
                        "-sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString"], check=True)
        script = code.read_text() + "\n" + (HERE / "web" / "worker.js").read_text()
        if "</script" in script.lower():
            sys.exit("The compiled code can not be put in a page as it is.")
        rev = subprocess.run(["git", "-C", str(HERE), "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
        page = (HERE / "web" / "page.html").read_text()
        page = page.replace("@LICENCE@", html.escape((sameboy(out) / "LICENSE").read_text()))
        page = page.replace("@VERSION@", rev or "unknown version").replace("@CODE@", script)
        target = out / "trade-partner-test.html"
        target.write_text(page)
    print(target)


if __name__ == "__main__":
    main()
