# SomariPC

Static recompilation of **Somari** and its Hummer Team re-skins for native
Windows x64, built with the [NESRecomp](https://github.com/mstan/nesrecomp)
framework.

The 6502 program in the cartridge is translated to C at build time and compiled
to native code; NESRecomp supplies the cycle-accurate CPU, PPU, APU, MMC3
mapper, controller and save systems around it. There is no emulator core in the
executable and no interpreter fast path for covered code — the game logic is
native C.

**This repository ships no game data.** You build it from a cartridge image you
own.

| | |
| --- | --- |
| Engine | NESRecomp (pinned submodule) |
| CPU backend | cycle-accurate (default), 100% native on the measured route |
| Board | MMC3 (mapper 4) |
| Region | NTSC |
| Window | SDL2 + recomp-ui launcher and in-game menu |

## Features

**Recompilation**

- Cycle-accurate 6502 → C translation, so instruction timing, mapper IRQ
  behaviour and PPU/APU interaction match the console.
- Generated bank views for every PRG bank the game runs, with the interpreter
  retained only as the fallback for code a route has not yet exercised
  (`--miss-log` → `seeds/<variant>_seeds.txt`).
- The NESRecomp cycle host: persistent `.sav` cartridge storage, save states,
  rewind, turbo, the debug console, the launcher and the runtime menu.

**Widescreen**

- `fit`, `16:9`, `21:9`, `32:9` and `stock` picture modes, switchable live from
  the runtime menu (`Aspect`) or from the command line (`--widescreen 21:9`).
- The wide margins are painted from the cartridge's own nametables with the
  scroll, pattern table and mask the PPU actually rendered that line with
  (`src/somari_wide.c`). Sprites, sprite-zero timing and HUD updates stay the
  hardware pass; the compositor only widens the scenery.
- Somari scrolls its window inside a single 1 KiB nametable, so the compositor
  calibrates which of the two tables is the horizontal neighbour by scoring
  both arrangements against the frame the PPU drew. When neither reproduces the
  picture (title screens, fixed cutscenes) the frame is presented as the
  authentic 4:3 picture instead of stretched or repeated.
- Columns the game has not streamed yet are filled with the sky colour sampled
  from the frame, not with black bars.

**Re-skins**

Hummer Team re-released the Somari engine several times. Each re-skin is a
separate build from the same sources (`-DSOMARI_VARIANT=<id>`), so its changed
code is recompiled from its own bytes rather than patched at runtime:

| `-DSOMARI_VARIANT` | Title | ROM file in `ROMs/` |
| --- | --- | --- |
| `Somari` | Somari | `Somari.nes` |
| `Sonic1` | Sonic The Hedgehog | `Sonic The Hedgehog (Unl) [!].nes` |
| `Hummer` | The Hummer (Chaosu Hanma) | `Chaosu Hanma - The Hummer (Asia) (En) (Pirate).nes` |
| `SuperSonic5` | Super Sonic 5 — unverified, see below | `Super Sonic 5 (1997) (Unl) [!].nes` |
| `Sonic3DBlast6` | Sonic 3D Blast 6 — unverified, see below | `Sonic 3D Blast 6 (Unl).nes` |

Every variant shares the game integration, widescreen compositor and window;
only the generated native code, the window title and the saves directory
differ.

**Cartridge swap (one executable, every re-skin)**

Because the re-skins are the same engine, one build boots all of them: the
runtime menu's **Cartridge** row lists every bootable image in `ROMs/` and
inserting one restarts the machine straight into it, no second executable and
no rebuild. `--cart N` does the same from the command line.

- The image this build compiled its native blocks from runs them; the others
  run on the framework's cycle-accurate interpreter, which the framework uses
  for any image that is not the compiled one (its `cyc_load_ines` path).
- Images whose board the machine cannot parse (the 卡聖 dumps, mappers
  121/187) are not offered: they would be rejected by the cartridge loader.
- A swap is a power-on, so unsaved progress in the previous cartridge is
  dropped, exactly as pulling the cartridge would.

**Live reskin (Tab)**

Every other image in `ROMs/` of the same shape is also inserted as a tile
donor, and **Tab** puts the next donor's CHR-ROM over the game that is running:

| Tab order (Somari booted) | CHR-ROM |
| --- | --- |
| the cartridge's own tiles | Somari |
| next | Sonic The Hedgehog |
| next | Chaosu Hanma - The Hummer |
| next | back to Somari |

Tiles live in CHR-ROM and everything else in PRG, so only the tile data is
replaced, in place: the program, its RAM, the mapper's bank registers and the
timing are untouched, and the PPU's tile cache is reloaded so the next frame
draws with the new set. The machine keeps running - the level you are in keeps
playing, reskinned. A donor has to carry exactly the CHR-ROM the running image
does (all these dumps are 256K program + 256K tiles on MMC3); anything else is
refused and the picture stays as it was.

Art only lines up where the two hacks put the same pictures in the same bank,
because each one assigns its graphics differently: a stage looks close to
right, while the title logo comes out scrambled. `--reskin INDEX[@FRAME]` does
the same from the command line (`--reskin 2@1000` swaps once a level is
running) and `SOMARI_DEBUG_WARP=1` logs each swap.

Every image found in `ROMs/` is also inserted into the launcher: each one gets
its own slot, labelled with the cartridge's file name, and the slot you pick is
the cartridge that boots. A slot picked that way is not the compiled program, so
it runs on the framework's interpreter, exactly as a mid-run swap does; a file
browsed to from outside the list is still refused. Tab's walk starts from the
cartridge that booted, whichever way it was chosen. Tab is also the runner's
hold-to-fast-forward key, so a held Tab speeds the machine up while it swaps.

**Title-screen menu**

Sonic 3 answers Start on its title screen with a menu; this port does the same.
Press Start on the cartridge's title screen and a small overlay appears over
the frozen picture:

| Button | What it does |
| --- | --- |
| `START GAME` | hands the Start press back to the game, which begins the stage |
| `LEVEL SELECT` | restarts and opens the cartridge's own select screen, ready to browse |

Arrows / D-pad move between the buttons, Enter or A chooses, Esc or B closes the
menu. The overlay is a game-owned ImGui overlay: the host pauses the machine
while it is open and routes keyboard and gamepad navigation to it, so nothing
about it touches the emulated program.

It answers Start on the title screen and nowhere else. A still picture alone was
not enough to tell the screens apart: a level whose camera is not moving, the
boot logo, the level intro and the cartridge's own select screen all hold still
too, and a Start taken there stopped the game from doing what it should. Zero
page tells them apart instead — `$0007` stays `00` on the title screen and
carries a value that changes every frame everywhere else (`08` on the level
intro, `0B`-`6F` in play, the same on the boot logo and the select screen) — so
the menu arms only after ten frames of `$0007 == 0`, with the still test kept as
a second lock. In a level, on a cutscene, on the boot logo and on the select
screen the press goes to the game untouched.

`--title-menu off` gives Start back to the game for scripted routes (headless
builds default to off, since they cannot show the overlay).

**Level select and sound test**

Somari carries the series' hidden select screen: `Left, Down, B, A, Right, Up,
A, B, Up, Down, Up, Down, Start` at the title screen opens five zones of three
stages, the final zone, the special stage and a sound test (effects `01`-`0B`,
music `20`-`2D`). Typing fourteen buttons to reach it is the only way in, so
the port offers it as two menu sections instead:

| Menu | Row | What it does |
| --- | --- | --- |
| `Level Select` | `Zone`, `Stage` | the entry to start |
| `Level Select` | `Warp to stage` | restarts the cartridge, types the code, and starts that stage |
| `Sound Test` | `Track` | `00`, effects `01`-`0B`, music `20`-`2D` |
| `Sound Test` | `Play` | restarts, opens the sound test and plays the track |

The warp uses the game's own loader: the port types the code on the title
screen and then stores the entry (`$0604`) and sound number (`$0605`) the
screen reads when it is confirmed. No level data is patched and no code is
injected, so every stage, the final zone and the special stage behave exactly
as on the cartridge. Command-line forms: `--warp ENTRY` (`zone*3+stage`, `15`
final, `16` special), `--sound-test TRACK` and `--level-select` (restart and
open the screen for browsing). `ENTRY@FRAME` (`--warp 12@600`) starts the
sequence after that many frames of play, which exercises a restart from a
running machine.

A warp restarts the machine first, because the code is only checked at the
title screen; expect the game's own title, select screen and stage fade rather
than an instant cut, about seven seconds in all. The restart is the
framework's whole machine power-on (`cyc_power_on`, the same call the host
makes at start-up), not a CPU-only reset: resetting just the 6502 from a
running frame leaves the PPU and APU on a different clock and the picture
breaks up.

There is no shorter way in, and the timings are the cartridge's floor: it
accepts the code from about frame 150 after power-on (170 is used), still
reads it at three frames per press, and ignores the pad on its select screen
until about 120 frames after the code (140 is used). Switching screens through
memory does not work either: RAM at the title, on the select screen and in play
differs only in PPU/APU shadows and counters once repeated runs are filtered
out, the engine picks its screen in code; poking `$0604` before the title's own
Start leaves that path loading its fixed stage; and any stray button before the
code breaks the sequence (a `Down` probe turns it into a plain Start).

The last two dumps name the 卡聖 MMC3-clone board in their iNES header (mapper
121 and 187) instead of the MMC3 their payload programs. `tools/prepare_rom.py`
writes a re-headered copy into the build tree; your image is never modified.
Those two images do not boot from the re-headered copy yet — see
**The two 卡聖 A9711 images** under Verification.

**Quality of life**

- recomp-ui launcher: ROM picker, controller binding editor, graphics and audio
  settings, mods screen, all persisted in `config.ini`.
- Runtime menu (`Escape`) with save/load state, rewind, aspect, fullscreen,
  filtering, volume and reset.
- Turbo (`Tab`), 12 save-state slots, rewind, screenshots, `--pause-unfocused`
  for several builds side by side.
- Mesen-format HD texture packs (`MODS HD_PACKS`), QA cheats and the TCP debug
  console from the framework.

## Building

Prerequisites: Windows x64, Visual Studio 2022 with the C++ workload, CMake
3.20+, Python 3.11+ and Git. NESRecomp and recomp-ui come from the pinned
submodules; zlib is built by the setup script.

```powershell
git clone --recurse-submodules <this repo>
cd SomariPC
powershell -NoProfile -ExecutionPolicy Bypass -File tools\setup.ps1

# one build per variant you own
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build.ps1 -Variant Somari
```

Or configure CMake directly:

```powershell
cmake -S . -B build/Somari -G "Visual Studio 17 2022" -A x64 `
      -DCMAKE_PREFIX_PATH="$PWD/build/deps/install" `
      -DSOMARI_VARIANT=Somari
cmake --build build/Somari --config Release --parallel
```

Drop the image into `ROMs/` (the variant table above shows the expected names)
or pass `-DNESRECOMP_ROM="C:/path/game.nes"`. The built program is
`build/<Variant>/Release/SomariRecomp.exe` — a single native executable with
the launcher and the in-game menu inside it, plus the SDL2 and MSVC runtime DLLs
the build copies beside it. Double-click it (or drag an image onto it) and the
launcher starts; nothing else has to be installed.

### Regenerating native coverage

The seed file lists the instruction starts a scripted route observed running on
the interpreter. Extend it after adding to the route:

```powershell
build\Somari\Release\SomariRecomp.exe ROMs\Somari.nes --headless --frames 9000 `
    --title-menu off --input tools\routes\long.txt --miss-log build\miss.txt
copy build\miss.txt seeds\Somari_seeds.txt
```

Re-running CMake regenerates the bank views from the new seed file.

## Controls

| NES | Keyboard |
| --- | --- |
| D-pad | Arrow keys |
| A | `Z` |
| B | `X` |
| Start | `Enter` |
| Select | `\` |

Gamepads work alongside the keyboard; the launcher's **Controls** screen
rebinds both and writes `config.ini`.

| Key | Action |
| --- | --- |
| `Tab` (hold) | Turbo |
| `Escape` | Runtime menu |
| `F1`–`F12` | Load state slot |
| `Shift+F1`–`F12` | Save state slot |
| `Alt+Enter` | Fullscreen |
| Start (still screen) | Title menu: `START GAME` / `LEVEL SELECT` |

The runtime menu also holds the port's own rows: **Aspect** (widescreen),
**Level Select** (zone, stage, warp), **Sound Test** (track, play) and
**Cartridge** (swap the inserted re-skin).

## Verification

Measured on the Windows x64 Release build in this workspace:

- Somari boots to the title screen, enters Green Hill Zone and plays: 3000
  frames of a scripted route ran with **0 interpreted instructions** (100%
  native), 31.9 s versus 50.2 s for the same route with `--interp-only`.
- Sonic The Hedgehog and The Hummer variants reach gameplay with NMI/IRQ
  running (30.7% and 41.4% native before their own seed routes are collected).
- Widescreen presentation checked from headless `--present-out` captures at
  `fit`, `16:9` and `32:9`.
- Level select warp: `--warp 3` starts Marble Zone and `--warp 12` starts Star
  Light Zone from a running machine (headless screenshots), matching the
  select screen's `zone*3+stage` order.
- Sound test: `--sound-test 0x20` reaches the select screen with `SOUND SELECT
  20` highlighted and the track audible in `--wav-out`.
- Cartridge swap: `--cart` boots Sonic The Hedgehog and The Hummer from the
  same executable (headless screenshots of each title/stage); swapped images
  run on the cycle interpreter, as the framework does for a foreign image.
- Live reskin: `--reskin 0@1000` and `--reskin 2@1000` replace the tile set of
  a running Green Hill with The Hummer's and Sonic The Hedgehog's (both
  report `applied (same shape)`, the machine stays `mode=native`, and the
  title-screen comparison changes 75-80% of the picture's pixels).
- Level select browsing: `--level-select` lands on the cartridge's own select
  screen with no stage started, so the player picks there.
- Warp timing: with the sequence at 170 + 78 + 140 frames, `--warp 12` reaches
  Star Light, `--warp 3` Marble, `--level-select` the untouched select screen
  and `--sound-test 0x20` the screen playing track 20, in about seven seconds
  from a cold boot (the earlier 300 + 208 + 250 frames took twice that).
- Restart from a running frame: `--warp 12@600` (600 frames of play first)
  boots the title cleanly and lands in Star Light Zone; with a CPU-only reset
  the same run produced a corrupted picture, which is what the squash fixed.
- Title menu: the windowed build took the Start press on the title screen, the
  machine paused, and the overlay rendered for ten seconds without an ImGui
  assertion (`SOMARI_DEBUG_TITLE=1` logs `title menu opened`).
- Title only: `$0007` reads `00` at six points across a 2000-frame title run and
  `08`/`0B`/`34`/`43`/`6F` for the level intro, the select screen and gameplay
  (including a level standing still), `07`-`56` on the boot logo — so Start was
  routed to the game on all of those and the menu stayed shut, while the same
  press on the title opened it.

Not verified here: interactive play with a real keyboard/gamepad and window, a
full playthrough of every zone, and the appearance of the runtime menu or the
title overlay (nothing in this workspace can capture the window's ImGui pass —
the overlay's buttons, layout and navigation were compiled and exercised, not
looked at).

### The two 卡聖 A9711 images

`Super Sonic 5` and `Sonic 3D Blast 6` carry the 卡聖 (Kǎshèng) A9711 board in
their iNES headers (mappers 121 and 187). That board is an MMC3 clone with a
protection window at `$5000-$5FFF`, so `tools/prepare_rom.py` re-headers them to
MMC3 and the build succeeds. Both stall during boot: the CPU ends up executing
non-code in the bank the MMC3 layout gives it (verified from `--hash-out`: PC
`$B620` with PRG bank 0 mapped there, and that offset is data, not a routine).
Rebuilding with the A9711 protection array served at `$5000-$5FFF` made no
difference — the image never reads that window before it diverges — and the
framework's TriCNES reference build can't boot the re-headered image either, so
the dump's PRG layout does not match plain MMC3 rather than the port
translating it wrong. Supporting these two dumps needs the A9711's own bank
wiring, which this repository does not implement.

If you own them, `The Hummer` and `Sonic The Hedgehog` are the same engine and
build from the same sources as `Somari`.

## Layout

| Path | Purpose |
| --- | --- |
| `CMakeLists.txt` | variant selection, ROM preparation, NESRecomp integration |
| `game.toml` | NESRecomp game configuration (no ROM data) |
| `src/somari_host.c` | host extras: aspect modes, settings, options |
| `src/somari_pause.c` | title-menu state, still-screen test, Start handling |
| `src/somari_pause_imgui.cpp` | the title overlay's ImGui drawing |
| `src/somari_play.c` | level select / sound test warp and cartridge swap |
| `src/somari_wide.c` | widescreen nametable compositor |
| `seeds/` | per-variant native coverage seeds |
| `tools/` | setup, build, ROM preparation |
| `nesrecomp/`, `recomp-ui/` | pinned engine and launcher submodules |

## Credits and licences

- [NESRecomp](https://github.com/mstan/nesrecomp) and
  [recomp-ui](https://github.com/mstan/recomp-ui), both PolyForm
  Noncommercial 1.0.0 — see `nesrecomp/LICENSE` and `recomp-ui/LICENSE`.
- Somari, Sonic The Hedgehog (NES), Sonic 3D Blast 6, Super Sonic 5 and
  Chaosu Hanma / The Hummer are the work of Hummer Team and their publishers.
  This project contains none of their code or data; it only translates a
  cartridge image the user supplies.
