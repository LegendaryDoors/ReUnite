<p align="center">
  <img src="assets/icon/reunite_256.png" alt="ReUnite" width="160">
</p>

<h1 align="center">ReUnite</h1>

ReUnite is an unofficial PC port of four PlayStation 2 games where SpongeBob, Danny Phantom, Jimmy Neutron and other
Nicktoons heroes team up:

- **Nicktoons Unite!**
- **Nicktoons: Battle for Volcano Island**
- **Nicktoons: Attack of the Toybots**
- **SpongeBob SquarePants featuring Nicktoons: Globs of Doom**

It is not an emulator: the games' own code has been translated to run natively on Windows, so they play smoothly and
can do things the PS2 never could, like widescreen and high frame rates.

**The games are not included.** You need your own copy of each game for the PlayStation 2 (USA version), as a disc
image (`.iso`).

## How to play

1. Download the latest release from the [Releases](../../releases) page and extract it anywhere.
2. Run `ReUnite.exe`. The first time, it asks for each game's disc image; skip the games you don't have.
3. Choose a game, choose your settings and press PLAY.

## Features

- **Widescreen**: real 16:9, with the menus and the camera adjusted to fit.
- **Sharp graphics**: play at 1080p, 4K or higher.
- **High frame rates**: up to 240 FPS in gameplay.
- **Keyboard and mouse**: play without a controller; the mouse works in the menus.
- **Button prompts that match your device**: keyboard keys, or Xbox, PlayStation and Nintendo-style buttons.
- **Controllers**: plug in and play.
- **HD texture packs** (Nicktoons Unite!): install packs made for PCSX2 from the settings menu.
- **Level Select**: the hidden developer menus of Battle for Volcano Island, Attack of the Toybots and Globs of Doom,
  to play any level. (Nicktoons Unite! has its own.)
- **Photo mode** (Globs of Doom): press F10 to stop the game and fly the camera.
- **Extras**: what the developers left hidden in Nicktoons Unite!, Battle for Volcano Island and Globs of Doom, such as a
  test level, a sound player, a model viewer and text consoles.
- **Cheats page** (Globs of Doom): press F2 while you play.
- **Settings menu**: resolution, frame rate, controls and more, before the game starts.

## System requirements

- Windows 10 or 11 (64-bit)
- A graphics card that supports DirectX 11
- Any reasonably recent 64-bit processor

## Known issues

- Attack of the Toybots has not been played from start to finish yet. Every level runs; the other three games have been
  finished.
- Controllers have only been tested with simulated ones so far. If a button is wrong, change it on the CONTROLS page.
- Multiplayer with 3-4 players has had little testing.

## FAQ

**Windows says "Windows protected your PC". Is that normal?**
Yes. ReUnite isn't signed, so Windows doesn't recognise it. Click **More info**, then **Run anyway**. Only download it
from this page.

**Where are my saves and settings?**
In each game's folder next to `ReUnite.exe`: `Unite`, `Volcano`, `Toybots` and `Globs`. If that folder can't be written
to (for example inside Program Files), they go to the same folders in `%LOCALAPPDATA%\ReUnite`.

**Does it work with the PAL versions (SpongeBob SquarePants and Friends: Unite! and the others)?**
No, for now only the USA versions work (SLUS-21284, SLUS-21469, SLUS-21605 and SLUS-21818).

**Do I need all four games?**
No. Each one works on its own: play the ones you have.

**How do I update to a new version?**
Extract the new version, then copy the `Unite`, `Volcano`, `Toybots` and `Globs` folders from your old ReUnite folder into
the new one. They hold your saves and settings.

**Can I use cheat files made for PCSX2?**
Yes, if they are for the same version of the game. Put the `.pnach` file in the game's folder (for example `Unite`), open
`config.ini` there and change `#PS2X_PNACH=` to `PS2X_PNACH=name-of-the-file.pnach`.

**How do I install an HD texture pack?**
In the settings menu, select HD TEXTURES and press Enter, then choose the pack's .zip file or folder (or drop it on
the window). Packs made for PCSX2 work; a .7z needs to be extracted first.

## Building

You only need this if you want to work on ReUnite: see [BUILDING.md](BUILDING.md).

## Credits

ReUnite builds on [urban-reign-recomp](https://github.com/thiagordsfx/urban-reign-recomp),
[PS2Recomp](https://github.com/ran-j/PS2Recomp), [PCSX2](https://pcsx2.net/) (graphics), the
[Shadow of the Colossus PC port](https://github.com/LightVelox/sotc-vibe-pc), the
[Ace Combat 5 recompilation](https://github.com/sal063/Ace-Combat-5-Static-recompilation) and
[Kenney's Input Prompts](https://kenney.nl/assets/input-prompts). The full list is in [CREDITS.md](CREDITS.md).

## Legal

ReUnite is a fan project, not affiliated with or endorsed by THQ, Nickelodeon or Blue Tongue Entertainment. No game
files are included. ReUnite is free software under the [GPL-3.0](LICENSE).
