#!/usr/bin/env python3
"""Builds 3-D Ultra Pinball, Creep Night or The Lost Continent natively for Windows, Linux and
macOS from your own copy of the game. The script recognizes which of the three it is.

    python3 build.py --launcher            builds the launcher, which can do the rest
    python3 build.py <ISO, BIN or game folder> [--target linux|windows|macos|all]

Contains no original game data. Needs only Python 3.9+ and, on the first run,
internet access: compiler (Zig), SDL2, Python modules and a soundfont are downloaded
to toolchain/dl/ and checked against pinned hashes. The result in dist/creepnight/<system>/,
dist/ultrapinball/<system>/ or dist/lostcontinent/<system>/ is for your own use only, because it
contains the translated game.
"""
import argparse
import concurrent.futures as cf
import hashlib
import io
import os
import platform
import shutil
import struct
import subprocess
import sys
import tarfile
import urllib.request
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(ROOT, "toolchain")
PYPI = "https://files.pythonhosted.org/packages/"
ZIG = {
    ("windows", "x86_64"): ("zig-x86_64-windows-0.14.1.zip", "554f5378228923ffd558eac35e21af020c73789d87afeabf4bfd16f2e6feed2c"),
    ("linux", "x86_64"): ("zig-x86_64-linux-0.14.1.tar.xz", "24aeeec8af16c381934a6cd7d95c807a8cb2cf7df9fa40d359aa884195c4716c"),
    ("linux", "aarch64"): ("zig-aarch64-linux-0.14.1.tar.xz", "f7a654acc967864f7a050ddacfaa778c7504a0eca8d2b678839c21eea47c992b"),
    ("macos", "x86_64"): ("zig-x86_64-macos-0.14.1.tar.xz", "b0f8bdfb9035783db58dd6c19d7dea89892acc3814421853e5752fe4573e5f43"),
    ("macos", "aarch64"): ("zig-aarch64-macos-0.14.1.tar.xz", "39f3dc5e79c22088ce878edc821dedb4ca5a1cd9f5ef915e9b3cc3053e8faefa"),
}
CAPSTONE = {
    ("windows", "x86_64"): ("50/e6/6f06fdb6a9ed32b2f7cd9c036b92d5324112c3ef7080f2c71efc367d40dd/capstone-5.0.9-py3-none-win_amd64.whl", "732cedbbb56d42e723f14d7af6387f1454194a820b4b96b56d1e53f865ef85d0"),
    ("linux", "x86_64"): ("d1/39/17747862222bb062e86b501f1f148d5ff589b77908b080d30f7f085cbfb7/capstone-5.0.9-py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl", "273fd8d747d2e35c88f91450be51a603ecfaafb00d96d9f315dcb8689c86193e"),
    ("linux", "aarch64"): ("45/d9/dbeadb9fcd461e608ce79b1cb647fed6baa812fa6e1c68b0ba5ef81291af/capstone-5.0.9-py3-none-manylinux_2_17_aarch64.manylinux2014_aarch64.whl", "41772ad0c71aa5d3e97d541e802593c2e71fb94ac7e20d4202f97ce2a3eb8ed5"),
}
CAPSTONE["macos", "x86_64"] = CAPSTONE["macos", "aarch64"] = ("da/f3/43f4dbfc36c7740d512621a9d42b276ac21bb6ca7cb974d4c8a19060d387/capstone-5.0.9-py3-none-macosx_10_9_universal2.whl", "58a874d9a6cb15122135b1385a782e5b54c8a4d9396161b6498465046d2e0442")
PEFILE = ("54/16/12b82f791c7f50ddec566873d5bdd245baa1491bac11d15ffb98aecc8f8b/pefile-2024.8.26-py3-none-any.whl", "76f8b485dcd3b1bb8166f1128d395fa3d87af26360c2358fb75b80019b957c6f")
SDL_WIN = ("https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-devel-2.32.10-mingw.zip", "f15cff5fca62ec9381a016ef1d42a95c638cd72d2f226ba5781c76fe43dbd1ac")
SDL_LINUX = (PYPI + "2b/1c/91fb667c3968b420de5dd76e840259b44b876b6fc84c5889151633fcc06e/pysdl2_dll-2.32.10-py2.py3-none-manylinux_2_28_x86_64.whl", "1e6139e3ce832d95d8376b77f4c9288bef34d6b131f844f2a5fcc8873ce8e6da")
SDL_MAC = (PYPI + "5e/cb/356315a7a30dff1d6b155d70c5293043fa683c52aae2eda236bab163081f/pysdl2_dll-2.32.10-py2.py3-none-macosx_11_0_universal2.whl", "5ccbd89cd2a032f4ac890606dfe5c33874c0e5e909b2e667438ad7d7fc7fcc5d")
SF2 = ("https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/684543d5e5efaef08d02be50dcda8d552478fa60/GeneralUser-GS.sf2", "9575028c7a1f589f5770fccc8cff2734566af40cd26ed836944e9a5152688cfe")


class Game:
    sources = ["runtime"]                                    # C files next to the generated ones

    def __init__(self, title, exe, sha, files, program, sub, flags, folders=()):
        self.title, self.exe, self.sha, self.files, self.program, self.flags = title, exe, sha, files, program, flags
        self.sub = sub                                       # folder below build/ and dist/
        self.data, self.generated = "game-" + sub, "generated-" + sub
        self.folders = folders                               # copy all archives and videos in them


GAMES = [
    Game("3-D Ultra Pinball: Creep Night", "PINBALL2.EXE", "58385331077c0f3949e5b6320a8079e15af02d95002ab3dd4670c96e6ff9af54",
         ["PINBALL2.EXE", "RESOURCE.001", "RESOURCE.MAP", "INTRO1.AVI", "INTRO2.AVI", "FINAL1.AVI", "FINAL2.AVI"],
         "creepnight", "creepnight", []),
    Game("3-D Ultra Pinball", "PINBALL.EXE", "4e675a78ba3aa5dc11d5f85f494e4beaefc7f2ea7b85f5f0ab9dc6264946696b",
         ["PINBALL.EXE", "RESOURCE.001", "RESOURCE.002", "RESOURCE.MAP", "SHELL/UPB.AVI", "SHELL/FINALE.AVI"],
         "ultrapinball", "ultrapinball", ["-DULTRA_PINBALL"]),
    Game("3-D Ultra Pinball: The Lost Continent", "PINBALL3.EXE", "67b6fe08be195b5d2d9ccd912f1170bf104b3d040b80806f363e5b53ccd5c899",
         ["PINBALL3.EXE", "PINBALL3.DAT", "RESOURCE.001", "RESOURCE.MAP", "INTRO1.AVI", "INTRO2.AVI", "FINAL1.AVI", "FINAL2.AVI"] +
         [n + ".DLL" for n in "L0 L1 L4 L5 T0 T2 T3 T4 T5 V0 V1 V2 V3 V4 V5".split()],
         "lostcontinent", "lostcontinent", ["-DLOST_CONTINENT"]),
    Game("3-D Ultra NASCAR Pinball", "PINBALL.EXE", "62acae55ed42456d83ff55c6cace8ca073b231a039a8ea73f6749abd91574f8e",
         ["PINBALL.EXE", "NS1.DLL", "NS2.DLL", "NS3.DLL"], "nascar", "nascar", ["-DNASCAR"], ["DATA/", "DATA16/", "AVI/"]),
    Game("3-D Ultra Pinball: Thrillride", "PINBALL.EXE", "8c344e2d49ffa44669841f007b4d59de4e6c87b8a5216a704666610720d3ed5e",
         ["PINBALL.EXE", "TBL6A.DLL", "TBL6B.DLL", "TBL6MAIN.DLL"], "thrillride", "thrillride", ["-DTHRILLRIDE"], ["DATA/"]),
]
LAUNCHER = Game("Launcher", "", "", [], "launcher", "launcher", [])
LAUNCHER.data = LAUNCHER.generated = None
LAUNCHER.sources = ["launcher", "runtime/settings.c", "runtime/text.c"]
PROGRESS = False                                             # print progress for the launcher


def progress(part):
    if PROGRESS:
        print("@%.3f" % part, flush=True)


def die(msg):
    sys.exit("ERROR: " + msg)


def fetch(url, sha):
    """Downloads a file, verifies it and keeps it in toolchain/dl."""
    path = os.path.join(TOOLS, "dl", url.rsplit("/", 1)[1])
    if os.path.exists(path):
        with open(path, "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() == sha:
                return path
    print("  downloading", os.path.basename(path), flush=True)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    try:
        with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "build.py"}), timeout=60) as r:
            total = int(r.headers.get("Content-Length") or 0)
            chunks = []
            for chunk in iter(lambda: r.read(1 << 20), b""):
                chunks.append(chunk)
                if total:
                    progress(min(1, sum(map(len, chunks)) / total))
            data = b"".join(chunks)
    except OSError as e:
        # Python from python.org on macOS lacks CA certificates; the hash is checked either way
        p = subprocess.run(["curl", "-fsSL", url], stdout=subprocess.PIPE) if shutil.which("curl") else None
        if not p or p.returncode:
            die("Download failed: %s (%s)" % (url, e))
        data = p.stdout
    if hashlib.sha256(data).hexdigest() != sha:
        die("Checksum mismatch: " + url)
    with open(path + ".part", "wb") as f:
        f.write(data)
    os.replace(path + ".part", path)
    return path


def unpack(archive, dest, strip=0, want=None):
    """Unpacks to dest; strip removes leading folders, want filters paths."""
    if os.path.exists(os.path.join(dest, ".ok")):
        return dest
    tmp = dest + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)

    def target(name):
        parts = name.replace("\\", "/").split("/")[strip:]
        if not parts or not parts[-1] or ".." in parts or (want and not want("/".join(parts))):
            return None
        p = os.path.join(tmp, *parts)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        return p

    if archive.endswith((".zip", ".whl")):
        with zipfile.ZipFile(archive) as z:
            for i in z.infolist():
                p = target(i.filename)
                if p:
                    with z.open(i) as s, open(p, "wb") as d:
                        shutil.copyfileobj(s, d)
    else:
        with tarfile.open(archive) as t:
            for i in t:
                p = target(i.name) if i.isfile() else None
                if p:
                    with t.extractfile(i) as s, open(p, "wb") as d:
                        shutil.copyfileobj(s, d)
                    os.chmod(p, i.mode & 0o755)
    open(os.path.join(tmp, ".ok"), "w").close()
    shutil.rmtree(dest, ignore_errors=True)
    os.replace(tmp, dest)
    return dest


# ---------------------------------------------------------------- Game data
class Iso:
    """Minimal ISO 9660 reader for .iso and raw .bin images."""

    def __init__(self, path):
        self.f = open(path, "rb")
        for self.size, self.off in ((2048, 0), (2352, 16), (2352, 24), (2336, 8)):
            pvd = self.read(16, 2048)
            if pvd[1:6] == b"CD001":
                break
        else:
            die("Not a readable CD image: " + path)
        self.files, self.long = {}, {}                       # long: first sector -> long file name
        for i in range(17, 32):
            d = self.read(i, 2048)
            if d[1:6] != b"CD001" or d[0] == 255:
                break
            if d[0] == 2 and d[88:91] in (b"%/@", b"%/C", b"%/E"):   # Joliet
                self.walk(struct.unpack_from("<I", d, 158)[0], struct.unpack_from("<I", d, 166)[0], "", 0, True)
        self.walk(struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0], "", 0)

    def read(self, lba, n):
        if self.size == 2048:
            self.f.seek(lba * 2048)
            return self.f.read(n)
        out = []
        for i in range((n + 2047) // 2048):
            self.f.seek((lba + i) * self.size + self.off)
            out.append(self.f.read(2048))
        return b"".join(out)[:n]

    def walk(self, lba, size, prefix, depth, joliet=False):
        d, i = self.read(lba, size), 0
        while i < len(d) and depth < 8:
            n = d[i]
            if n == 0:
                i = (i // 2048 + 1) * 2048
                continue
            r = d[i:i + n]
            name = r[33:33 + r[32]]
            start, length = struct.unpack_from("<I", r, 2)[0], struct.unpack_from("<I", r, 10)[0]
            if name not in (b"\0", b"\1"):
                path = prefix + name.decode("utf-16-be" if joliet else "latin1", "replace").split(";")[0].upper()
                if r[25] & 2:
                    self.walk(start, length, path + "/", depth + 1, joliet)
                elif joliet:
                    self.long[start] = path.split("/")[-1]
                else:
                    self.files[path] = (start, length)
            i += n

    def get(self, name):
        return self.read(*self.files[name])

    def long_name(self, name):
        return name[:name.rfind("/") + 1] + self.long.get(self.files[name][0], name.split("/")[-1])


class Folder:
    def __init__(self, path):
        self.files = {}
        for base, _, names in os.walk(path):
            for n in names:
                p = os.path.join(base, n)
                self.files[os.path.relpath(p, path).replace(os.sep, "/").upper()] = p

    def get(self, name):
        with open(self.files[name], "rb") as f:
            return f.read()

    def long_name(self, name):
        return name


def import_game(source):
    """Finds one of the supported games, copies its files and returns it."""
    src = Folder(source) if os.path.isdir(source) else Iso(source)
    found = [(g, n) for g in GAMES for n in src.files
             if n.split("/")[-1] == g.exe and hashlib.sha256(src.get(n)).hexdigest() == g.sha]
    if not found:
        die("No matching program found. Supported are the versions from the CDs:" +
            "".join("\n  %s: %s (SHA-256 %s...)" % (g.title, g.exe, g.sha[:16]) for g in GAMES))
    if len({g.title for g, _ in found}) > 1:
        die("More than one game found. Please give the folder of one of them.")
    g, exe = found[0]
    print("  " + g.title)
    dest = os.path.join(ROOT, g.data)
    base = exe[:-len(g.exe)]
    todo = {}
    for n in g.files:
        if base + n in src.files:
            todo[n] = base + n
        elif not n.endswith(".AVI"):
            die("Missing file: " + n)
    todo.update({n[len(base):]: n for n in src.files if n.startswith(base + "MID/") and n.endswith(".MID")})
    for n in src.files:
        if n.startswith(tuple(base + d for d in g.folders)) and n.endswith((".TBV", ".AVI")):
            # Like the installer of NASCAR Pinball: the graphics with more colours go to the others
            todo[src.long_name(n)[len(base):].replace("DATA16/", "DATA/")] = n
    # German and French are only placeholders on the CD of Creep Night
    for n, where in (("PINBALL2.INI", "ENGLISH/"), ("OVERRIDE.DAT", "ENGLISH/LARGE/")) if g is GAMES[0] else (("OVERRIDE.DAT", "LARGE/"),) if g is GAMES[2] else ():
        for c in (where + n, base + n):
            if c in src.files:
                todo[n] = c
                break
    for n, s in todo.items():
        p = os.path.join(dest, *n.split("/"))
        data = src.get(s)                                    # the source may be the destination
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
    print("  %d files imported" % len(todo))
    return g


# ---------------------------------------------------------------- Compiling
def compile_all(zig, target, inc, jobs, game):
    out = os.path.join(ROOT, "build", game.sub, target)
    os.makedirs(out, exist_ok=True)
    triple = {"windows": "x86_64-windows-gnu", "linux": "x86_64-linux-gnu.2.28",
              "macos-x86_64": "x86_64-macos.11.0", "macos-aarch64": "aarch64-macos.11.0"}[target]
    flags = ["-target", triple, "-O2", "-fno-sanitize=undefined", "-fno-strict-aliasing", "-w",
             "-I" + inc, "-Iruntime"] + (["-I" + game.generated] if game.generated else []) + game.flags
    src = []
    for d in ([game.generated] if game.generated else []) + game.sources:
        src += [d] if d.endswith(".c") else [os.path.join(d, f) for f in sorted(os.listdir(os.path.join(ROOT, d))) if f.endswith(".c")]
    done = []
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=os.path.join(TOOLS, "cache"), ZIG_LOCAL_CACHE_DIR=os.path.join(TOOLS, "cache"))

    def cc(args):
        p = subprocess.run([zig, "cc"] + args, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if p.returncode:
            die("Compiler:\n" + p.stdout.decode("utf-8", "replace"))

    def one(f):
        o = os.path.join(out, os.path.basename(f)[:-2] + ".o")
        cc(flags + ["-c", f, "-o", o])
        done.append(o)
        progress(len(done) / len(src))
        return o

    with cf.ThreadPoolExecutor(jobs) as ex:
        objs = list(ex.map(one, src))
    return triple, objs, cc


def fat_binary(slices, dest):
    """Joins Mach-O files [(cputype, cpusubtype, path)] into one universal binary."""
    align = 14
    head, body = struct.pack(">II", 0xCAFEBABE, len(slices)), b""
    start = 1 << align
    for cpu, sub, path in slices:
        with open(path, "rb") as f:
            data = f.read()
        body += b"\0" * (-len(body) % (1 << align))
        head += struct.pack(">IIIII", cpu, sub, start + len(body), len(data), align)
        body += data
    with open(dest, "wb") as f:
        f.write(head.ljust(start, b"\0") + body)


def build_macos(zig, inc, jobs, dist, game):
    fw = "SDL2.framework/Versions/A/"
    lib = os.path.join(ROOT, "build", "macos-libSDL2.dylib")
    os.makedirs(os.path.dirname(lib), exist_ok=True)
    with zipfile.ZipFile(fetch(*SDL_MAC)) as z:
        for n in z.namelist():
            if n.startswith("sdl2dll/dll/" + fw) and "/Headers/" not in n and not n.endswith("/"):
                p = os.path.join(dist, *n.split("/")[2:])
                os.makedirs(os.path.dirname(p), exist_ok=True)
                with open(p, "wb") as f:
                    f.write(z.read(n))
        with open(lib, "wb") as f:
            f.write(z.read("sdl2dll/dll/" + fw + "SDL2"))
    os.chmod(os.path.join(dist, *fw.split("/"), "SDL2"), 0o755)
    slices = []
    for arch, cpu, sub in (("x86_64", 0x01000007, 3), ("aarch64", 0x0100000C, 0)):
        triple, objs, cc = compile_all(zig, "macos-" + arch, inc, jobs, game)
        out = os.path.join(ROOT, "build", game.sub, "macos-" + arch, game.program)
        cc(["-target", triple, "-s", "-o", out] + objs + [lib, "-Wl,-rpath,@executable_path"])
        slices.append((cpu, sub, out))
    prog = os.path.join(dist, game.program)
    fat_binary(slices, prog)
    os.chmod(prog, 0o755)
    return prog


def build(target, zig, jobs, sf2, game):
    win = unpack(fetch(*SDL_WIN), os.path.join(TOOLS, "sdl2-2.32.10"), 2,
                 lambda p: p.startswith("include/") or p in ("lib/libSDL2.dll.a", "bin/SDL2.dll"))
    # The archive holds 32 and 64 bit; headers are identical, libraries must be 64 bit
    inc = os.path.join(win, "include", "SDL2")
    dist = os.path.join(ROOT, "dist", game.sub, target)
    os.makedirs(dist, exist_ok=True)
    if target != "macos":
        triple, objs, cc = compile_all(zig, target, inc, jobs, game)
    if target == "macos":
        prog = build_macos(zig, inc, jobs, dist, game)
    elif target == "windows":
        with zipfile.ZipFile(fetch(*SDL_WIN)) as z:
            pre = "SDL2-2.32.10/x86_64-w64-mingw32/"
            lib = os.path.join(ROOT, "build", game.sub, target, "libSDL2.dll.a")
            for a, b in ((pre + "lib/libSDL2.dll.a", lib), (pre + "bin/SDL2.dll", os.path.join(dist, "SDL2.dll"))):
                with open(b, "wb") as f:
                    f.write(z.read(a))
        prog = os.path.join(dist, game.program + ".exe")
        cc(["-target", triple, "-s", "-Wl,--subsystem,windows", "-o", prog] + objs + [lib])
    else:
        lib = os.path.join(dist, "libSDL2-2.0.so.0")
        with zipfile.ZipFile(fetch(*SDL_LINUX)) as z, open(lib, "wb") as f:
            f.write(z.read("sdl2dll/dll/libSDL2-2.0.so"))
        prog = os.path.join(dist, game.program)
        cc(["-target", triple, "-s", "-o", prog] + objs + [lib, "-lm", "-Wl,-rpath,$ORIGIN"])
        os.chmod(prog, 0o755)
    if game.data:
        shutil.copytree(os.path.join(ROOT, game.data), os.path.join(dist, "game"), dirs_exist_ok=True)
    if sf2:
        shutil.copyfile(sf2, os.path.join(dist, "soundfont.sf2"))
    print("  done:", prog)


def host_system():
    here = platform.system().lower().replace("darwin", "macos")
    host = (here, {"amd64": "x86_64", "x86_64": "x86_64", "aarch64": "aarch64", "arm64": "aarch64"}.get(platform.machine().lower()))
    if host not in ZIG:
        die("Building is not supported on this system: %s %s" % host)
    return host


def compiler(host):
    return os.path.join(unpack(fetch("https://ziglang.org/download/0.14.1/" + ZIG[host][0], ZIG[host][1]),
                               os.path.join(TOOLS, "zig-0.14.1-%s-%s" % host), 1), "zig.exe" if host[0] == "windows" else "zig")


def make_launcher(targets, jobs):
    zig = compiler(host_system())
    for t in targets:
        build(t, zig, jobs, None, LAUNCHER)


def make_game(source, targets, soundfont, jobs):
    """Builds a game from its original files and returns it."""
    host = host_system()
    if not os.path.exists(source):
        die("Not found: " + source)
    print("1/4 Game data", flush=True)
    game = import_game(source)
    print("2/4 Tools", flush=True)
    zig = compiler(host)
    mods = [unpack(fetch(PYPI + p, s), os.path.join(TOOLS, "py-%s-%s-%s" % ((n,) + host)))
            for n, (p, s) in (("capstone", CAPSTONE[host]), ("pefile", PEFILE))]
    if soundfont == "none":
        sf2 = None
    elif soundfont:
        sf2 = soundfont
        if not os.path.isfile(sf2):
            die("Not found: " + sf2)
    else:
        sf2 = fetch(*SF2)
    print("3/4 Recompiling", flush=True)
    env = dict(os.environ, PYTHONPATH=os.pathsep.join(mods), PYTHONIOENCODING="utf-8")
    subprocess.run([sys.executable, os.path.join("recomp", "recomp.py"), os.path.join(game.data, game.exe), game.generated] +
                   [os.path.join(game.data, n) for n in game.files if n.endswith(".DLL")],
                   cwd=ROOT, env=env, check=True)
    print("4/4 Compiling", flush=True)
    for t in targets:
        build(t, zig, jobs, sf2, game)
    return game


def setup_output():
    if sys.version_info < (3, 9):
        die("Python 3.9 or newer is required")
    for s in (sys.stdout, sys.stderr):
        if isinstance(s, io.TextIOWrapper):
            s.reconfigure(encoding="utf-8", errors="replace")


JOBS = max(1, min(8, (os.cpu_count() or 2) - 1))


def main():
    setup_output()
    here = platform.system().lower().replace("darwin", "macos")
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("source", nargs="?", help="ISO/BIN image of the CD or folder of the installed game")
    a.add_argument("--launcher", action="store_true", help="build the launcher instead of a game")
    a.add_argument("--progress", action="store_true", help=argparse.SUPPRESS)
    a.add_argument("--target", choices=["linux", "windows", "macos", "all"], default=here if here in ("linux", "windows", "macos") else "all",
                   help="default: this system; macos is experimental")
    a.add_argument("--soundfont", help="your own .sf2 file, 'none' = no music (default: download GeneralUser GS)")
    a.add_argument("--jobs", type=int, default=JOBS)
    o = a.parse_args()
    global PROGRESS
    PROGRESS = o.progress
    if bool(o.source) == o.launcher:
        a.error("give either the source of a game or --launcher")
    targets = ("windows", "linux", "macos") if o.target == "all" else (o.target,)
    if o.launcher:
        make_launcher(targets, o.jobs)
    else:
        make_game(o.source, targets, o.soundfont, o.jobs)


if __name__ == "__main__":
    main()
