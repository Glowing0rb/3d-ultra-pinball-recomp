# Creep Night – native port by static recompilation

Makes **3-D Ultra Pinball: Creep Night** (Sierra/Dynamix, 1996) playable natively on
current Windows and Linux (including the Steam Deck), without Wine or an emulator. A macOS
build is available but **experimental and untested**.

**This project contains no part of the game.** It only contains the recompiler and its own
runtime. You need your own copy of the game.

## Building

You need Python 3.8+, about 1 GB of disk space and, for the first build, internet access.

    python3 build.py /path/to/CD.iso             # for the system you are on
    python3 build.py CD.iso --target macos       # another system: windows, linux, macos, all
    python3 build.py CD.iso --soundfont none     # without music

Instead of an image (`.iso`, `.bin`) you can pass the folder of an installation. Only
`PINBALL2.EXE` version 1.0 is supported; the script verifies its checksum.

The result is `dist/windows/creepnight.exe`, `dist/linux/creepnight` or
`dist/macos/creepnight`. Any supported system can build for all three. Keep the whole folder
together; you can move it anywhere. **`dist/`, `game/`, `generated/` and `build/` contain
original game content or code derived from it. Do not redistribute them.**

### Downloads

Only `build.py` uses the network. The finished game never does.

| Download | Size | Purpose |
|---|---|---|
| Zig 0.14.1 | 44–78 MB | C compiler for all targets |
| GeneralUser GS | 31 MB | soundfont for the MIDI music (skipped with `--soundfont`) |
| SDL2 for Windows | 14 MB | headers for all targets, `SDL2.dll` |
| SDL2 for Linux | 5 MB | library, only for the Linux target |
| SDL2 for macOS | 6 MB | framework, only for the macOS target |
| capstone, pefile | 1–2 MB | disassembler and EXE parser |

Every file is pinned to a version and a SHA-256 hash. Downloads are kept in `toolchain/dl/`.
To build offline, copy that folder from a machine with the same operating system that has
already built the same targets.

### Steam Deck

Build in desktop mode or copy `dist/linux`, then use *Add a Game → Add a Non-Steam Game* in
Steam and select `creepnight`. Do not enable Proton.

### macOS (experimental)

**Nobody has run this build on a Mac yet.** Reports are welcome. It is a universal binary for
Apple silicon and Intel Macs with macOS 11 or newer.

    python3 build.py CD.iso
    dist/macos/creepnight

If you built it on another system and copied `dist/macos` over, macOS may refuse to start it.
Run this once in the copied folder:

    chmod +x creepnight
    xattr -dr com.apple.quarantine .

macOS uses some Ctrl + arrow key combinations and F11 itself. If they get in the way, change
the keys in the game or turn off the shortcuts in the system settings.

## Controls

| | Keyboard | Gamepad |
|---|---|---|
| Flippers | Ctrl / Shift | L1, L2 / R1, R2 |
| Plunger (hold) | Down arrow | A, D-pad down |
| Nudge left / center / right | Z / Space / `/` (US key positions) | X / Y / B |
| Pointer, click | Mouse | left stick, A |
| Menu | F10 | Start |
| Fullscreen | F11, Alt+Enter | in the menu |

Keys can be changed in the game under *Preferences → Controls*; the gamepad follows.

## Display options

All of these are off by default. Change them with *F10 → Display options* or in `PORT.INI`.

- **Frame rate** (`FrameRate`): `0` = original (40 fps), `-1` = unlimited, any other number from
  40 = cap in fps. The game still calculates 40 steps per second, so physics and speed stay the
  same; the balls are drawn at positions in between, in full screen resolution. In return they
  appear up to 25 ms later. Flippers get blended images between their three original positions
  and start to move on the screen as soon as the key is pressed; the ball still meets them at the
  next step. Other animations keep their original images.
- **VSync** (`VSync=0/1`): only together with a higher frame rate.
- **Physics per image** (`FramePhysics=0/1`): only together with a higher frame rate. The game's
  physics move the balls up to the time of each image instead of once per step, so the balls are
  shown without delay and a flipper hits as soon as the key is pressed (at 144 fps after 3 ms on
  average instead of 12 ms). Speed, gravity and the strength of the flippers stay the same, and so
  do timers and animations with their 40 steps per second. But a ball does not take exactly the
  same way as in the original once it has hit something.
- **Widescreen table** (`Widescreen=0/1`): removes the status panel and shows scores, balls and
  messages on the table instead. The table then has a ratio of about 1.55:1, so 16:10 screens are
  almost filled and 16:9 screens keep narrow borders. Menus and videos stay 4:3.

## Options

`--window`, `--fullscreen`, or a data folder as an argument. Saved games, high scores,
settings and `log.txt` are stored in `%APPDATA%\CreepNight` on Windows,
`~/.local/share/CreepNight` on Linux and `~/Library/Application Support/CreepNight` on macOS. `PORT.INI` in that folder has a `[Port]` section with
`Fullscreen=0/1`, `Smooth=0/1` and the display options above. High scores are saved right after they are entered.

## How it works

1. `recomp/recomp.py` finds all functions of the EXE with the help of its relocation table
   and translates each x86 instruction to C (`generated/`).
2. `runtime/` replaces the parts of Win32, GDI, DirectSound and MCI that the game uses with
   SDL2, a MIDI synthesizer (TinySoundFont) and a Cinepak decoder.
3. `build.py` downloads Zig (used as the C compiler) and SDL2 and builds everything.

`recomp/selftest.py` compares the translated instructions with a CPU emulator. It needs the
Python packages `unicorn`, `capstone` and `pefile`:
`python recomp/selftest.py game/PINBALL2.EXE build/selftest <absolute path to zig> 0/4`

## Third-party components

SDL2 (zlib), TinySoundFont/TinyMidiLoader (MIT/zlib), font8x8 (public domain), and
GeneralUser GS by S. Christian Collins (its own free licence, downloaded during the build).

## AI disclosure

This project was developed with the assistance of AI: the recompiler, the runtime, the build
script and this documentation were largely written by Claude Opus 5.6 (Anthropic) using Claude
Code, directed and play-tested by a human. Expect bugs, and please report them.

## Licence

The code of this project is released under the [MIT License](LICENSE), copyright Glowing0rb.
Files in `third_party/` keep their own licences. The licence covers neither the original game
nor code or programs generated from it.

*3-D Ultra Pinball* is a trademark of its owners. This project is not affiliated with them.
