# Espresso

Espresso is a Wii U emulator. It is the Wii U emulator of
[Arcadia](https://github.com/Rabiehw1/Arcadia), which installs it, keeps it up to date and starts
your games with it, and it also runs on its own.

Espresso is a modified version of [Cemu](https://github.com/cemu-project/Cemu). It ships no
Nintendo firmware, system files, keys, certificates or games: the keys that Cemu built in are
gone, and Espresso reads your own from a file when it needs them.

## Getting it

- **With Arcadia:** open **Settings**, choose **Wii U** and press **Install**. Arcadia downloads
  the latest release from this repository and updates it from there.
- **On its own:** download `espresso-<version>-windows-x86_64.zip` from the
  [releases page](https://github.com/Rabiehw1/Expresso/releases), unzip it anywhere and run
  `espresso.exe`.

Espresso needs 64-bit Windows 10 or 11 and a graphics card with Vulkan or OpenGL 4.5. It doesn't
check for updates itself; Arcadia does that, or you can download a new release.

## Games

Espresso plays games you dumped from your own console:

- **Decrypted games** run with no keys: `.wua` archives, extracted game folders (with `code`,
  `content` and `meta` inside), `.rpx` programs and `.wuhb` homebrew.
- **Encrypted disc images** (`.wud`, `.wux`) need your console's own keys. Without them Espresso
  says which key is missing and where it goes, and doesn't start the game.

Espresso doesn't download games, updates or graphic packs.

## Your keys and console files

Espresso reads keys from `console_keys.txt` in its data folder (Arcadia's Wii U data folder, or
Espresso's own folder when it runs on its own). Each line is `name = value`; the Wii U tab of the
game menu lists every name Espresso knows and whether you have added it. Espresso never shows or
logs key values: when a key is missing it names the key instead.

| What | File | Needed for |
| --- | --- | --- |
| Common key | `console_keys.txt` (`common_key`) | encrypted titles and disc images |
| Disc keys | `keys.txt` | `.wud` and `.wux` disc images |
| Online keys and files | `console_keys.txt`, `otp.bin`, `seeprom.bin` | online play |
| amiibo keys | `key_retail.bin` | amiibo |

Take these from your own console only.

## The game menu

Press the **Guide** (Home) button or **Escape** during a game. The game and its sound pause, and
the menu opens inside the game window with:

1. **Resume game**
2. **Save state** and **Load state**, shown unavailable: Espresso has no save states yet.
3. **Settings**, with **General**, **Video**, **Audio**, **Controllers** and **Wii U** tabs.
4. **Return to library** (with Arcadia) or **Quit Espresso** (on its own).

Use the D-pad or left stick, **A** to choose and **B** to go back, **LB**/**RB** (or **L**/**R**)
for the tabs. On a keyboard, use the arrow keys, **Enter**, **Escape** and **Page Up**/**Page
Down**. The mouse works too. Each setting says whether it changes at once, with the next game or
after a restart.

**Video → GamePad screen** hides the GamePad picture, shows it beside the TV picture, or swaps the
two. The Screen button (Tab on a keyboard) still switches between them.

## Settings and folders

Espresso keeps its settings in `settings.xml`, and per-game settings in `gameProfiles` in its
data folder. `bin/gameProfiles/default` in this repository is reference material from Cemu: it
isn't packaged or loaded.

When Arcadia starts Espresso it passes the data and logs folders, so settings, saves, keys and
caches stay in Arcadia's Wii U folder, and logs go to `espresso.log` (the run before is kept as
`espresso.prev.log`).

## Command line

| Option | Meaning |
| --- | --- |
| `-g <path>` | Start this game |
| `-config_path <folder>` | Keep settings, saves, keys and caches in this folder |
| `-logs_path <folder>` | Write `espresso.log`, `espresso.prev.log` and `last-session.json` here |
| `--list-settings` | Print the game menu's settings catalogue as JSON and exit |
| `-f` | Start the game in full screen |

`last-session.json` records how the last game ended (exited, failed to start or crashed), for
Arcadia. `espresso --help` lists the other options.

## Online play

Online play needs an account set to an online service (**Settings → Wii U → Accounts**) and your
console's own `otp.bin`, `seeprom.bin` and online keys in the data folder. Espresso ships none of
them.

## Building

See [BUILD.md](/BUILD.md), and `.github/workflows/espresso-release.yml` for the reference Windows
build. After changing a setting in `src/gui/wxgui/GameMenu/GameMenuSettings.cpp`, run
`python3 tools/list_settings.py`.

## Releases

Every push to `main` is a release, tagged `v<series>.<n>` (the series is in
`.github/release-series`). Each release has the Windows package and a `manifest.json` with its
size and SHA-256, which Arcadia checks before it installs anything. Pushes to other branches
build and test the same package without publishing it. Each build also searches this
repository's whole history for the keys removed from Cemu (`tools/check_no_keys.py`).

## What changed from Cemu

- The common key, icon keys, online-service keys, amiibo keys and toy keys are removed; Espresso
  reads your own from `console_keys.txt` and `key_retail.bin`, and uses zeros when one is missing.
- Cemu's built-in per-game patches are removed; no fix in Espresso checks for a particular game.
- The updater, Discord presence, graphic pack downloads and the online checksum list are removed.
- The game menu, Arcadia's command-line options, logs and `last-session.json` are added.

## Licence

Espresso is under the [Mozilla Public License 2.0](/LICENSE.txt), like Cemu. Files in
`dependencies` and some files in `src` keep their own licences, as their headers say. The fonts
are under the SIL Open Font License (`bin/resources/sharedFonts/OFL.txt`), and `licences` lists
the licences of everything else that ships with Espresso.

Espresso's changes, made from December 2026, are recorded in this repository's history; the
original notices in each file are kept.

Wii U is a trademark of Nintendo. Espresso is not affiliated with Nintendo or with the Cemu
project.

## Credits

- **[Cemu](https://github.com/cemu-project/Cemu)**, by Exzap, Petergov and the Cemu contributors
  (MPL-2.0): Espresso is built on Cemu's emulator.
- The libraries and fonts listed in [licences](/licences/README.md).
