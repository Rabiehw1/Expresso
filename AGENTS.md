# Agent guidelines for Espresso

## Project overview

Espresso is a Wii U emulator and the Wii U emulator of Arcadia (github.com/Rabiehw1/Arcadia),
which installs it and starts games with it. It is a modified version of Cemu (MPL-2.0), written
in C++20 with CMake, vcpkg and a wxWidgets interface. Releases are built for Windows. The
repository is named Expresso; the program is Espresso.

Emulation changes can have subtle timing, compatibility and performance effects. Keep behaviour
outside the intended fix as it is, avoid broad refactors of hardware emulation, and mark code
that couldn't be tested on real games with a short comment that it needs proper testing.

## Rules

- **No Nintendo data.** Never add firmware, system libraries, keys, certificates, games or other
  Nintendo data. Keys come only from the player's `console_keys.txt` and `key_retail.bin`
  (`src/Cemu/ncrypto/PlayerKeys.cpp`). Run `python3 tools/check_no_keys.py <Cemu checkout>` before
  pushing; CI runs it on the whole history.
- **No disassembly or leaked material.** Don't disassemble game or Nintendo code, and don't use
  leaked SDKs or documents.
- **No copy-protection bypass.** Decrypted games run without keys; encrypted discs need the
  player's own.
- **Universal fixes only.** No fix may check for a particular game (no title-ID checks).
- **Never log key values.** Name the missing key instead.
- **Don't call Espresso clean-room.** Cemu was closed-source until 2022.
- **Licences.** Keep `LICENSE.txt`, every existing copyright notice and licence header, the
  dependency licences and `licences/`. New files carry
  `SPDX-FileCopyrightText: <year> Espresso contributors` and `SPDX-License-Identifier: MPL-2.0`.
- **Names.** Players see Espresso everywhere. Cemu is named in licence headers, the credits
  (README, About, `licences/`) and internal identifiers that saves and file formats depend on.
  Links go to this repository, not to Cemu's website, wiki or Discord.
- **Arcadia.** Keep the Arcadia conventions working: `-config_path`, `-logs_path`,
  `espresso.log` and `espresso.prev.log`, `last-session.json`, `--list-settings` and the game menu
  (`src/gui/wxgui/GameMenu`, laid out as Arcadia's `docs/game-menu-and-settings.md` describes).
  After changing a setting in `src/gui/wxgui/GameMenu/GameMenuSettings.cpp`, run
  `python3 tools/list_settings.py`.
- **Game profiles.** `bin/gameProfiles/default` is reference material: don't load it at runtime
  or package it.
- **Releases.** Every push to `main` publishes a release. Work on branches, and merge into `main`
  only when the owner says to.
- **Cemu itself.** Nothing in this repository is sent to Cemu. Cemu asks new contributors for
  human-written code, so AI-written code is never offered there.

## Project structure

- `src/Cafe/` - the emulated console: CPU, GPU (Latte), OS libraries, file systems.
- `src/Cafe/Arcadia/` - Arcadia's command-line options, logs, `last-session.json` and the game pause.
- `src/gui/wxgui/` - the wxWidgets interface; `GameMenu/` is the in-game menu and its settings.
- `src/input/`, `src/audio/`, `src/config/`, `src/Cemu/`, `src/Common/` - input, sound, settings,
  shared code.
- `dependencies/` - vendored libraries and submodules; change only to update or patch one.
- `bin/` - files copied next to `espresso.exe`.
- `tools/` - `check_no_keys.py` and `list_settings.py`.

## Building

See BUILD.md and `.github/workflows/espresso-release.yml` for the reference Windows build. Use an
out-of-tree build (`cmake -S . -B build`).
