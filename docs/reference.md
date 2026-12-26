# Reference

Lists that are too long for the [README](../README.md).

## NES mappers

| Board | Mappers |
|---|---|
| Both | 0, 1, 2, 3, 4 (MMC3, and MMC6 with an NES 2.0 header), 5 (MMC5, only *Castlevania III: Dracula's Curse* (USA) for now), 7, 11, 16 and 159 (Bandai FCG), 18, 19 (Namco 163), 21, 22, 23 and 25 (VRC2 and VRC4), 32, 33, 34, 37 and 47 (MMC3 multicarts), 48, 65, 66, 67 (Sunsoft-3), 69 (FME-7), 70, 72, 75 (VRC1), 76, 78, 80, 82, 86, 87, 88, 89, 92, 93, 95, 105 (*Nintendo World Championships 1990*), 118, 140, 152, 153 (*Famicom Jump II*), 154, 155, 180, 184, 185, 206, 210 |
| FXPAK PRO (Mk.III) only | 24 and 26 (VRC6), 28, 71 and 232 (Camerica), 79, 94, 97, 113 |
| SD2SNES (Mk.II) only | 9 (MMC2, *Punch-Out!!*), 10 (MMC4) |

On the Mk.II, mapper 78 needs an NES 2.0 header that names submapper 1 or 3. Four-screen cartridges do not run on either board, PAL games run at NTSC speed, and cartridges with a sound chip of their own play without the extra channels.

## Firmware files on the card

**Updating: the firmware and its card overlays are one set** (since 2.19). Part of the firmware's seldom-used code lives in files next to it in `/sd2snes`: `ovl1`, `ovl2`, `ovl5`, `ovl6` and `ovl7` (`.img` on the Mk.II, `.im3`/`.stm` on the Mk.III) and, on the Mk.II, `ovl3.img`, `ovl4.img`, `ovl8.img` and `bootscr.img`, and they belong to that one build: they go together with `firmware.img`/`firmware.im3`/`firmware.stm`, `m3nu.bin` and `menu.bin`. If one is missing or comes from another build, the menu says so once per load (*Required file not found: ovl1.img* / *Update with the firmware: ovl1.img*) and carries on without what lives there:
- `ovl1`: the theme and the text outline/anti-aliasing, `.sfn` fonts, System Information, covers, the menu music, the game info card (the game starts straight away);
- `ovl2`: the patch dialog, *Create patched ROM*, the actions of the Saves screen, the context menu's one-off actions (favorites, autoboot, delete, remove from a list) and the online rooms' commands; a Recent games or Favorites entry that carries a patch refuses to start without it (a missing-file box, never the unpatched game);
- `ovl5`: **starting a game**; without it every game is refused with the missing-file box (the menu itself always comes up);
- `ovl6`: reading `config.yml` at power-on (without it that session runs on the default settings, in English, and never rewrites your `config.yml`), the file manager's clipboard, the Japanese/Chinese menu and the menu music pick;
- `ovl7`: the Famicom Disk System (without it a `.fds` game is refused with the missing-file box);
- `ovl3.img` (Mk.II only): NES games on the Mk.II. Next to it, the card module `nespal.bin` keeps the NES palette you pick (without it every NES game starts in RGB and the choice is not saved);
- `ovl4.img` (Mk.II only): the in-game tools: the in-game menu and its guides, savestates, cheats and the cheat editor, the button combos during a game and RetroAchievements (the game runs without them);
- `ovl8.img` (Mk.II only): patches and battery saves when a game starts, and *Xeno Crisis* (without it a game starts unpatched and with a blank save, nothing it saves in that session goes to the card, and the save already on the card is left alone; *Xeno Crisis* is refused with the missing-file box).

Without `bootscr.img` (or with one from another build) the Mk.II has no diagnostic screens: a boot that would show one (the menu cannot be loaded, say) blinks the LED green/yellow instead (green/red still means no card). So copy **everything** in the zip and power-cycle the console.
