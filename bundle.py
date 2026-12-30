#!/usr/bin/env python3
"""Makes one ready-to-play package from your own copies of the games.

    python3 bundle.py CREEP.iso PINBALL3.iso ...                     for the system you are on
    python3 bundle.py *.iso --target linux                           one AppImage, also from Windows
    python3 bundle.py *.iso --target linux windows

The package contains the launcher and the given games, nothing has to be installed or built any more.
Linux gets a single AppImage, Windows a folder. The launcher in it shows only these games.

The package contains the original content of the games. It is for your own use only, do not pass it on!
"""
import argparse
import os
import shutil
import struct
import sys
import zlib

import build
from appimage import squashfs

NAME = "3d-ultra-pinball"
OUT = os.path.join(build.ROOT, "dist", "bundle")
APPIMAGE = ("https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64",
            "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d")
DESKTOP = """[Desktop Entry]
Type=Application
Name=3-D Ultra Pinball
Comment=Launcher for the native ports
Exec=launcher
Icon=%s
Categories=Game;ArcadeGame;
Terminal=false
""" % NAME


def icon(n=256):
    """The ball of the launcher as a PNG file."""
    rows, r = bytearray(), n * 0.46
    for y in range(n):
        rows.append(0)
        for x in range(n):
            dx, dy = x + .5 - n / 2, y + .5 - n / 2
            d, hx, hy = dx * dx + dy * dy, dx + r / 3, dy + r / 3
            light = 256 - 190 * d / (r * r) + (200 if hx * hx + hy * hy < r * r / 10 else 0)
            alpha = max(0, min(1, r - d ** .5 + .5))
            rows += bytes(max(0, min(255, int(c * light / 200))) for c in (0x40, 0x90, 0xe0)) + bytes([int(255 * alpha)])

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def sdl_license():
    for base, _, names in os.walk(build.TOOLS):
        if "SDL.h" in names:
            with open(os.path.join(base, "SDL.h"), encoding="utf-8") as f:
                s = f.read()
            return s[s.index("/*") + 2:s.index("*/")].strip().replace("\n  ", "\n") + "\n"
    build.die("SDL.h not found")


def contents(games, target):
    """{path in the package: (file or bytes, mode)}"""
    out = {"play-only": (b"The launcher shows only the games in this package.\n", 0o644),
           "LICENSE": (os.path.join(build.ROOT, "LICENSE"), 0o644),
           "LICENSE-SDL2.txt": (sdl_license().encode(), 0o644)}
    program = ".exe" if target == "windows" else ""
    for g in games + [build.LAUNCHER]:
        top = os.path.join(build.ROOT, "dist", g.sub, target)
        keep = {g.program + program, "SDL2.dll", "libSDL2-2.0.so.0"}
        for base, _, names in os.walk(top):
            for n in names:
                p = os.path.join(base, n)
                rel = os.path.relpath(p, top).replace(os.sep, "/")
                if rel == "soundfont.sf2":
                    out[rel] = (p, 0o644)                    # once for all games
                elif rel in keep or rel.startswith("game/"):
                    where = "" if g is build.LAUNCHER else "%s/%s/" % (g.sub, target)
                    out[where + rel] = (p, 0o755 if rel == g.program + program else 0o644)
    return out


def appimage(files, dest, jobs):
    tree = {}
    for path, v in files.items():
        *folders, name = path.split("/")
        t = tree
        for d in folders:
            t = t.setdefault(d, {})
        t[name] = v
    tree["AppRun"] = "launcher"
    tree[NAME + ".desktop"] = (DESKTOP.encode(), 0o644)
    tree[NAME + ".png"] = (icon(), 0o644)
    tree[".DirIcon"] = NAME + ".png"
    with open(build.fetch(*APPIMAGE), "rb") as f:
        runtime = f.read()
    tmp = dest + ".part"
    with open(tmp, "w+b") as f:
        f.write(runtime)
        squashfs.write(f, tree, jobs)
    os.chmod(tmp, 0o755)
    os.replace(tmp, dest)


def folder(files, dest):
    """Copies to dest, which must be from an earlier run, empty or new."""
    if os.path.isdir(dest) and os.listdir(dest):
        if not os.path.isfile(os.path.join(dest, "play-only")):
            build.die("Not an earlier package, please choose another place: " + dest)
        shutil.rmtree(dest)
    for path, (source, _) in files.items():
        p = os.path.join(dest, *path.split("/"))
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if isinstance(source, bytes):
            with open(p, "wb") as f:
                f.write(source)
        else:
            shutil.copyfile(source, p)


def main():
    build.setup_output()
    here = build.host_system()[0]
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("sources", nargs="+", help="ISO/BIN images of the CDs or folders of the installed games")
    a.add_argument("--target", nargs="+", choices=["linux", "windows"], default=[here if here in ("linux", "windows") else "linux"],
                   help="default: this system")
    a.add_argument("--output", default=OUT, help="folder for the packages (default: dist/bundle)")
    a.add_argument("--soundfont", help="your own .sf2 file, 'none' = no music (default: download GeneralUser GS)")
    a.add_argument("--jobs", type=int, default=build.JOBS)
    o = a.parse_args()
    targets = list(dict.fromkeys(o.target))
    for s in o.sources:
        if not os.path.exists(s):
            build.die("Not found: " + s)
    games = []
    for i, s in enumerate(o.sources):
        print("== Game %d of %d: %s" % (i + 1, len(o.sources), os.path.basename(os.path.normpath(s))), flush=True)
        g = build.make_game(s, targets, o.soundfont, o.jobs)
        if g not in games:
            games.append(g)
    print("== Launcher", flush=True)
    build.make_launcher(targets, o.jobs)
    print("== Package", flush=True)
    os.makedirs(o.output, exist_ok=True)
    for t in targets:
        files = contents(games, t)
        if o.soundfont == "none":
            files.pop("soundfont.sf2", None)
        if t == "linux":
            dest = os.path.join(o.output, NAME + "-x86_64.AppImage")
            appimage(files, dest, o.jobs)
        else:
            dest = os.path.join(o.output, NAME + "-windows")
            folder(files, dest)
        print("  done:", dest)
    print("Contains: " + ", ".join(g.title for g in games) + "\nFor your own use only: the package contains the original content of the games.")


if __name__ == "__main__":
    main()
