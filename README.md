# 3-D Ultra Pinball – native ports by static recompilation

Makes the pinball series by Sierra/Dynamix playable natively on current Windows and Linux
(including the Steam Deck), without Wine or an emulator: **3-D Ultra Pinball** (1995),
**Creep Night** (1996), **The Lost Continent** (1997), **3-D Ultra NASCAR Pinball** (1998) and
**3-D Ultra Pinball: Thrillride** (2000). A macOS build is available but **experimental and untested**.

**This project contains no part of the games.** It only contains the recompiler and its own
runtime. You need your own copy of each game.

## Launcher

Download the package for Windows or Linux from the
[releases](https://github.com/Glowing0rb/3d-ultra-pinball-recomp/releases/latest), unpack it to a
folder you can write to and start `launcher`. Windows may warn about an unknown publisher, because
the program is not signed. From a copy of this repository,

    python3 build.py --launcher

builds the same program as `dist/launcher/<system>/launcher`.

The launcher starts the games, builds them from your original files (choose the image or folder,
or drop it on the window) and changes the display options of all games in one place. Mouse,
keyboard and gamepad work everywhere, so it can also be the only entry in Steam.

To build games, the launcher needs the project folder around it (the package contains it) and
Python 3.9+; it downloads the same tools as described below. To only play, copy `dist/` anywhere:
the launcher finds the games next to it, without Python.

## Everything in one package

    python3 bundle.py CREEP.iso PINBALL3.iso ...                  # for the system you are on
    python3 bundle.py *.iso --target linux windows

builds the given games and puts them into one package together with the launcher, which then shows
only these games and nothing to build. For Linux this is a single AppImage that needs nothing else
(good for the Steam Deck: add it as a non-Steam game), for Windows a folder. Both can be made on
any system. The result is in `dist/bundle/`. **It contains the games, so do not pass it on.**

## Building without the launcher

You need Python 3.9+, about 1 GB of disk space and, for the first build, internet access.

    python3 build.py /path/to/CD.iso             # for the system you are on
    python3 build.py CD.iso --target macos       # another system: windows, linux, macos, all
    python3 build.py CD.iso --soundfont none     # without music

Instead of an image (`.iso`, `.bin`) you can pass the folder of an installation. The script
recognizes the game by the SHA-256 checksum of its program and accepts only these five files:

| Game | Program | Result |
|---|---|---|
| Creep Night | `PINBALL2.EXE` (1.0, English) | `dist/creepnight/<system>/creepnight` |
| 3-D Ultra Pinball | `PINBALL.EXE` (English) | `dist/ultrapinball/<system>/ultrapinball` |
| The Lost Continent | `PINBALL3.EXE` (English) | `dist/lostcontinent/<system>/lostcontinent` |
| NASCAR Pinball | `PINBALL.EXE` (English) | `dist/nascar/<system>/nascar` |
| Thrillride | `PINBALL.EXE` (English) | `dist/thrillride/<system>/thrillride` |

    58385331077c0f3949e5b6320a8079e15af02d95002ab3dd4670c96e6ff9af54  PINBALL2.EXE
    4e675a78ba3aa5dc11d5f85f494e4beaefc7f2ea7b85f5f0ab9dc6264946696b  PINBALL.EXE   (3-D Ultra Pinball)
    67b6fe08be195b5d2d9ccd912f1170bf104b3d040b80806f363e5b53ccd5c899  PINBALL3.EXE
    62acae55ed42456d83ff55c6cace8ca073b231a039a8ea73f6749abd91574f8e  PINBALL.EXE   (NASCAR Pinball)
    8c344e2d49ffa44669841f007b4d59de4e6c87b8a5216a704666610720d3ed5e  PINBALL.EXE   (Thrillride)

All of them are the English versions. We do not know whether German or other localized versions with
different programs exist. If yours has another checksum, the build stops: the port relies on
fixed addresses in the program, so another version needs its own support. To check your file, use
`sha256sum PINBALL.EXE` on Linux, `shasum -a 256 PINBALL.EXE` on macOS or
`Get-FileHash PINBALL.EXE` in PowerShell.

`<system>` is `windows` (where the program ends in `.exe`), `linux` or `macos`. Any supported
system can build for all three. All games can be built side by side. Keep the whole folder
together; you can move it anywhere. **`dist/`, `game-*/`, `generated-*/` and `build/` contain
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

Build in desktop mode or copy `dist/` over, then use *Add a Game → Add a Non-Steam Game* in
Steam and select the launcher or the program of a game. Do not enable Proton.

### macOS (experimental)

**Nobody has run this build on a Mac yet.** Reports are welcome. It is a universal binary for
Apple silicon and Intel Macs with macOS 11 or newer.

    python3 build.py CD.iso
    dist/creepnight/macos/creepnight

The paths here are those of Creep Night. If you built it on another system and copied
`dist/creepnight/macos` over, macOS may refuse to start it. Run this once in the copied folder:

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
| Menus: select | Arrow keys | D-pad, left stick, L1 / R1 |
| Menus: OK / back | Enter or Space / Esc | A / B |
| Pointer, click | Mouse | left stick (right stick in menus), A |
| Menu | F10 | Start |
| Fullscreen | F11, Alt+Enter | in the menu |

Keys can be changed in the preferences of the game; the gamepad follows. The table shows the keys
of the later games; 3-D Ultra Pinball lists its own under *F10*.

No menu or minigame needs a mouse. The selected button lights up as it does under the mouse pointer,
beginning with the first arrow key or as soon as a gamepad is used.

- **Leaving a table:** Esc / Select, in NASCAR Pinball *F10 / Start → Main Menu*.
- **High score name with a gamepad:** up/down changes the letter, right adds one, left or B deletes, A is OK.
  NASCAR Pinball and Thrillride ask for the names before a game: select the name and press A.
  After that, the next name or *Play* is selected. In NASCAR Pinball the driver is to the right of
  the name: A changes to the next one.
- **Shooting Gallery and Ghostaga (Creep Night):** Enter, Space, the plunger key or any of A, B, X, Y, L1, R1 shoots.
- **Goblins on the ropes (Creep Night):** left/right selects a skull, Enter, Space or A confirms.
- **Key assignment by keyboard:** the arrow keys can be assigned like any other key, so they select
  buttons only after all keys have been set.

## Display options

The options are off by default. Change them in the launcher, with *F10 → Display options* in a
game, or in `PORT.INI`. The details below are about the first three games; NASCAR Pinball and
Thrillride use a newer engine, see the end of this section.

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
  messages on the table instead. Menus and videos stay 4:3. The tables of 3-D Ultra Pinball (1.45:1)
  and Creep Night (1.55:1) almost fill 16:10 screens and keep narrow borders on 16:9 screens.
  In the other games, as much as the screen needs is also cut off above and below, but only where
  neither balls nor flippers get. All their tables fill 16:10 screens. On 16:9 screens the side
  tables of The Lost Continent and two of the three NASCAR tables do so, too; the others are up to
  1.7:1, and the picture continues in the narrow borders: mirrored, blurred and darker.

**NASCAR Pinball and Thrillride** calculate and show about 90 steps per second by themselves
(800x600 pixels), flippers included.

- **Frame rate** and **VSync** match the images to your screen: the balls are drawn at positions
  between two steps, in full screen resolution, and appear up to 11 ms later. Physics and speed
  stay the same. Everything else keeps its 90 images per second.
- **Physics per image** has no effect there, a key is never more than one step of 11 ms away.
- **Widescreen table** works as in the other games.

## Vibration

Off by default and available in all games: set it to weak, medium or strong in the launcher, in the
menu of a game (*F10* / *Start*) or as `Vibration=0` to `3` in `PORT.INI`. The gamepad then reacts to
the flippers, to nudging and to whatever the ball bounces off: how strong depends on the speed the
ball loses or gains, so bumpers feel different from walls. It works without sound as well and
pauses while you play with the keyboard. On the Steam Deck, vibration also has to be switched on in
the controller settings of Steam.

## Options

`--window`, `--fullscreen`, or a data folder as an argument. Saved games, high scores,
settings and `log.txt` are stored in `%APPDATA%\CreepNight` on Windows,
`~/.local/share/CreepNight` on Linux and `~/Library/Application Support/CreepNight` on macOS;
for the other games the folder is called `UltraPinball`, `LostContinent`, `NascarPinball` or `Thrillride`.
The last two keep there in `REGISTRY.INI` what the originals wrote to the registry. `PORT.INI`, with
`Fullscreen=0/1`, `Smooth=0/1`, `Vibration` and the display options above in its `[Port]` section, is shared by
all games and lies in the folder `UltraPinballPorts` beside them. The first start takes over the
settings of an older version. High scores are saved right after they are entered.

## How it works

1. `recomp/recomp.py` finds all functions of the EXE with the help of its relocation table
   and translates each x86 instruction to C (`generated-*/`). The Lost Continent keeps the rules of
   its tables in 15 DLLs; they are translated together with the EXE, each at an address of its own.
   The programs of NASCAR Pinball and Thrillride have no relocation table; `recomp/relocs.py`
   reconstructs it.
2. `runtime/` replaces the parts of Win32, GDI, DirectSound, MCI and the HMI sound library that
   the games use with SDL2, a MIDI synthesizer (TinySoundFont) and decoders for Cinepak,
   Indeo 3 and 5 and MS ADPCM. `runtime/tb.c` adds DirectDraw and the registry for the two newer games. `runtime/game.h` holds what differs between the games.
3. `build.py` downloads Zig (used as the C compiler) and SDL2 and builds everything.
4. `launcher/` is a small program of its own that uses SDL2 and calls `build.py`.
5. `bundle.py` collects the finished games; `appimage/squashfs.py` writes the file system of the AppImage.

`recomp/selftest.py` compares the translated instructions with a CPU emulator. It needs the
Python packages `unicorn`, `capstone` and `pefile`:
`python recomp/selftest.py game-creepnight/PINBALL2.EXE build/selftest <absolute path to zig> 0/4`

## Third-party components

SDL2 (zlib), TinySoundFont/TinyMidiLoader (MIT/zlib), font8x8 (public domain), and
GeneralUser GS by S. Christian Collins (its own free licence, downloaded during the build).
The Indeo 3 and 5 decoders are written from the public knowledge about the formats; the fixed
numbers in their tables were taken from FFmpeg (`indeo3data.h`, `ivi.c`, `indeo5data.h`).

## AI disclosure

This project was developed with the assistance of AI: the recompiler, the runtime, the build
script and this documentation were largely written by Claude Opus 5.6 (Anthropic) using Claude
Code, directed and play-tested by a human. Expect bugs, and please report them.

## Licence

The code of this project is released under the [MIT License](LICENSE), copyright Glowing0rb.
Files in `third_party/` keep their own licences. The licence covers neither the original games
nor code or programs generated from them.

*3-D Ultra Pinball* is a trademark of its owners. This project is not affiliated with them.
