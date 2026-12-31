# Kadesh XR

**A VR port of Homeworld (1999)** for Meta Quest 3.

Kadesh XR runs the original 1999 real-time strategy game as a standalone OpenXR app:
the battlefield is drawn in stereo 3D in front of you at table-top scale, and the whole
game is played with the Quest Touch controllers (bare hands are in the works, see below).

![Fleet battle in the headset: frigates and ion cannons exchanging fire](Docs/media/battle.gif)

It is an **unofficial, non-commercial fan project**, forked from
[Gardens of Kadesh](https://gitlab.com/gardens-of-kadesh/gardens-of-kadesh) (GoK), the
community continuation of the Homeworld source code that Relic Entertainment released in 2003.
The full GoK history is kept under [`engine/`](engine/). That history is GoK's own, unchanged,
and includes files GoK archived from the original 1999 release in the past (for example under
the since-removed `engine/zarchive/`); they are not in the current source tree or in the APK.

**No game data is included.** You need your own legal copy of the game
(Homeworld Remastered Collection on Steam), from which you copy three files to the headset.

> Developer notes (plans, design docs) and the daily dev logs are under [`Docs/`](Docs/).

## In the headset

The Sensors Manager, the game's strategic map, is in stereo too. Here a move order is given
with the controller's pointer ray: the move disc, then the height line to the destination.

![Sensors Manager: issuing a move order with the controller](Docs/media/sensors-manager.gif)

Both eyes as the headset renders them (left eye on the left, for parallel viewing): every
ship, effect and the backdrop are drawn in true stereo, not as a flat screen.

![Left and right eye views side by side](Docs/media/stereo.gif)

All clips are captured on a Quest 3 from mission 16 of the campaign, without sound.

## How it is made: AI-assisted development

Kadesh XR is developed with [Claude Code](https://claude.com/claude-code), Anthropic's AI
coding agent. Almost all of the code, scripts and documentation in this fork were written by
Claude Code, directed by the maintainer (Bowie), who sets the goals, makes the design decisions,
plays every change in the headset and decides what ships.

What that means in practice:

- **Every change is built and run on a real Quest 3.** Rendering, input and performance work
  is checked on the device (logcat, headset captures, Perfetto/GPU profiling), not only on the
  desktop build.
- **Nothing is hidden.** The daily dev logs in [`Docs/devlog/`](Docs/devlog/) record what was
  done and why, the bugs found and their root causes, measurements, commit hashes, and the time
  and AI token usage of each session. Plans and design notes are in [`Docs/`](Docs/).
- **This is a separate fork.** Its changes are not submitted to Gardens of Kadesh; GoK's own
  history is kept unchanged under [`engine/`](engine/).

Bug reports, questions and reviews of the code are welcome: see [Contact](#contact).

## Requirements

- Meta Quest 3 (Quest 3S, Quest Pro and Quest 2 are allowed by the manifest but untested).
- Developer mode enabled on the headset, to sideload the APK.
- A legally owned copy of **Homeworld Remastered Collection** (Steam). Three files from its
  classic Homeworld data folder are needed: `Homeworld.big`, `HW_Comp.vce`, `HW_Music.wxd`.
- A Windows, macOS or Linux computer with a USB cable to copy the APK and the data.

## Install

See **[INSTALL.md](INSTALL.md)**: developer mode, sideloading the APK, and copying the game data
(with helper scripts for Windows, macOS and Linux).

If the data files are missing, the app opens a window in the headset that says which files to
copy and where to put them.

## Controls (summary)

The pointer hand works like the mouse, the other hand like the hand on the keyboard.
Defaults are right-handed; the XR menu (long-press ☰) has a LEFT-HANDED switch that swaps
every role (A↔X, B↔Y). The full table is in the game: Options → CONTROLLER.

| Pointer hand (right) | |
|---|---|
| Aim ray | cursor; points into the 3D view to pick ships |
| Trigger | left click: select, drag a box, double-click |
| Grip | right click: context menu |
| Stick | rotate the camera around the focus |
| Stick press (hold) | move command (`M`) |
| A | focus on the selection (`F`) |
| B | cancel / back (`Esc`) |

| Modifier hand (left) | |
|---|---|
| Grip (hold) | Shift |
| Trigger (hold) | Ctrl |
| X (hold) | Alt (focus on what you click) |
| Y (hold) | special ability (`Z`) |
| Stick up/down | zoom |
| Stick flick left/right | previous / next formation (`Shift+Tab` / `Tab`) |
| Stick press (short) | sensors manager (`Space`) |
| Stick press (hold) | radial menu: groups, overlay, select all, formations, tactics, quick save/load, more |
| ☰ short / long press | pause / XR settings menu (world scale, eye resolution, controls, cheats) |

The tutorial has been rewritten for the controllers (text and button pictures).

Bare hands (Quest 3, in the source, not in a release yet): the same split, so a pinch of the
pointer hand clicks and drags a selection box, and the other hand holds the modifiers. The
tutorial switches its text and pictures to what you are using, hands or controllers. All
gestures are in the game under Options → CONTROLLER, page HANDS.

## Features and status

Version 0.1.0, first public build.

- Stereo 3D main view, sensors manager and cut-scenes; HUD, menus and subtitles on panels
  that line up with the scene. Full-screen menus (build, research, launch) show on a large
  virtual screen.
- The tutorial and the single-player campaign are playable with controllers only.
- Radial menu, controller help pages in the options, left-handed mode, world-scale presets,
  per-eye resolution setting, optional campaign cheats (XR menu → CHEATS).
- New renderer for Quest: most drawing goes straight to OpenGL ES 3 with both eyes in one pass;
  the rest goes through [gl4es](https://github.com/ptitSeb/gl4es).
- 72 fps, the headset's refresh rate, in the tutorial and in the big mission 16 battle, with
  occasional short dips.

### Known issues

- Not every campaign mission has been played through in the headset; please report problems.
- Multiplayer and skirmish have not been tested in VR.
- The pencil-sketch campaign movies are not played.
- Bare-hand control is not in a release yet: version 0.1.0 is meant for controllers.
- The game has no recenter of its own: long-press the Meta button to recenter.
- Only the English Remastered data has been tested.
- Uninstalling the app deletes the copied game data and the saved games on the headset.

## Building from source

Development happens on macOS (Apple Silicon). See [`CLAUDE.md`](CLAUDE.md) for the detailed
project notes.

Prerequisites: Android SDK with NDK 27.0.11902837, Android Studio (its bundled JDK), and
Homebrew `meson ninja cmake pkgconf sdl2-compat`.

```sh
scripts/build-android.sh             # SDL2 + gl4es into deps/ on first run, then engine, then debug APK
scripts/build-android.sh --install   # also install on a connected headset and launch
scripts/build-android.sh --release   # signed release APK (see below)
scripts/push-gamedata.sh             # copy the game data from ~/Library/Application Support/Homeworld
scripts/build-mac.sh --run           # desktop (flat) build on macOS, for game-logic work
```

Release signing: `--release` reads the keystore location and passwords from a properties file
outside the repository (default `~/.kadesh-xr/release-signing.properties`, override with
`KADESH_SIGNING_PROPERTIES`); the script explains how to create one if it is missing.

Before committing, `scripts/check-no-gamedata.sh` checks that no original game data is in the
repository (`--install-hook` installs it as a pre-commit hook).

## Licensing

**This project is not open source.** Please read this section before using or redistributing it.

- The Homeworld source code was released by Relic Entertainment under the
  **Relic End-User License Agreement (REULA)**, [`engine/COPYING.REULA`](engine/COPYING.REULA).
  In short: **non-commercial use only**; modified versions belong to the rights holder; no
  trademark rights are granted. The project as a whole, including all our changes, remains
  bound by the REULA and is distributed under its terms. See [`engine/COPYING`](engine/COPYING)
  and the Gardens of Kadesh
  [explanation of the REULA](engine/documentation/contributors/license-agreement.md).
  This is our understanding, not legal advice.
- Our own contributions (Bowie, [fantastxu](https://github.com/fantastxu)) are additionally
  offered under the **MIT licence**, following the Gardens of Kadesh convention: the
  contributor list is [`engine/COPYING.MIT`](engine/COPYING.MIT). This lets the code be
  relicensed if the original code ever is.
- Third-party libraries in the APK: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- **No game data** (`.big`, `.vce`, `.wxd` or anything taken from them) is or will be distributed
  here. Bring your own copy.
- You may not sell this software or use it commercially.

### Trademarks

Homeworld is a trademark of its respective owner. Kadesh XR is not affiliated with, endorsed or
sponsored by the owners of Homeworld, Relic Entertainment, Gearbox, Sierra or Meta.
Meta Quest is a trademark of Meta Platforms, Inc. The app icon is original artwork.

## Credits

- Relic Entertainment, for Homeworld and for releasing its source code.
- The Homeworld SDL and [Gardens of Kadesh](https://gitlab.com/gardens-of-kadesh/gardens-of-kadesh)
  contributors, whose work this is built on (see [`engine/README.md`](engine/README.md)).
- The authors of SDL, gl4es, OpenXR and NanoSVG.

## Contact

- Bugs and questions: GitHub Issues of this repository.
- Discord: `bowie.xu`
- X: [@BowieXu](https://x.com/BowieXu)
- Email: kadeshxr.project@gmail.com
