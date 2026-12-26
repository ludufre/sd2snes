<p align="center"><a href="https://sd2snes.ludufre.com/?lang=en"><img src="gfx/logo.png" alt="sd2snes+" width="320"></a></p>

<p align="center">Firmware for the SD2SNES and FXPAK PRO with a richer menu, more consoles and online play.</p>

<p align="center">
<a href="https://github.com/ludufre/sd2snes/releases/latest"><b>Download</b></a> ·
<a href="https://sd2snes.ludufre.com/?lang=en">Site and guides</a> ·
<a href="https://sd2snes.ludufre.com/manager/">Web Manager</a> ·
<a href="https://sd2snes.ludufre.com/link/?lang=en">sd2snes+ Link</a> ·
<a href="https://discord.gg/5X6pMDCpjE">Discord</a>
</p>

<p align="center">
<img src="gfx/diffs/menubg.gif" width="270" alt="The game list with box art">
<img src="gfx/diffs/igmenu.gif" width="270" alt="The in-game menu, with cheats, savestates and guides">
<img src="gfx/diffs/sms-nes.gif" width="270" alt="NES, Master System and Atari 2600 games running">
</p>

sd2snes+ is built on the [original sd2snes firmware](https://github.com/mrehkopf/sd2snes) by [@mrehkopf](https://github.com/mrehkopf) and its contributors. It keeps that base and adds what you find on this page, on both the SD2SNES (Mk.II) and the FXPAK PRO (Mk.III).

The site is available in English, [Português](https://sd2snes.ludufre.com/?lang=pt), [Español](https://sd2snes.ludufre.com/?lang=es), [Deutsch](https://sd2snes.ludufre.com/?lang=de), [Français](https://sd2snes.ludufre.com/?lang=fr), [Italiano](https://sd2snes.ludufre.com/?lang=it), [Русский](https://sd2snes.ludufre.com/?lang=ru), [Nederlands](https://sd2snes.ludufre.com/?lang=nl), [日本語](https://sd2snes.ludufre.com/?lang=ja) and [简体中文](https://sd2snes.ludufre.com/?lang=zh).

## New in 3.1

- **Friends and open rooms**, with the sd2snes+ Link: see who is online, invite them to a game, or find someone to play with. Link Play now takes up to 5 consoles.
- **Master System on the Mk.II**, with sound and turbo buttons.
- **Super System Analyzer:** test the SNES itself, not only the cartridge.
- **Savestates with a picture**, cheats with a list of values to pick from, and three NES palettes.
- **From the cloud to the card**, with the sd2snes+ Link: themes, covers, game info and cheats, without a computer.

<img src="gfx/diffs/friends.png" width="400" alt="The Friends screen in the main menu">

[Everything that changed in 3.1](https://github.com/ludufre/sd2snes/releases/tag/v3.1)

## Install or update

1. Download the `.zip` from [Releases](https://github.com/ludufre/sd2snes/releases/latest).
2. Copy the whole `sd2snes` folder to the root of the SD card and replace the files.
3. Put the card back, then switch the console off and on.

The first boot offers a short tour of what is new. To add box art, info cards and cheats for your games, open the [Web Manager](https://sd2snes.ludufre.com/manager/) in your browser with the card in the computer.

With an [sd2snes+ Link](https://sd2snes.ludufre.com/link/?lang=en), later updates come over Wi-Fi: **Main menu > Link > Firmware updates**.

> [!IMPORTANT]
> Copy everything in the zip, not only the firmware file ([what each file does](docs/reference.md#firmware-files-on-the-card)). The files belong to the same build, and with one missing a game may not start or may lose features.

> [!NOTE]
> **Coming from 2.15 or older?** Saves, covers and cheats now live in folders by console and by the first two letters of the game. The Web Manager sorts them for you, and nothing is deleted.

No games or BIOS files are included. Need help? See the [install guide](https://sd2snes.ludufre.com/start/?lang=en) and the [help page](https://sd2snes.ludufre.com/help/?lang=en).

## What runs on each board

Not sure which one you have? [Find out here](https://sd2snes.ludufre.com/help/?lang=en#faq-versao).

| | SD2SNES (Mk.II) | FXPAK PRO (Mk.III) |
|---|---|---|
| **SNES**, including DSP, Super FX, SA-1, S-DD1, CX4, OBC1 and SPC7110 | Yes | Yes |
| **MSU-1** | Yes, except SPC7110 and Super FX 3 | Yes |
| **Savestates** in SNES games | Yes, except SA-1 | Yes |
| **Super FX 3** (*DOOM*, *Star Fox* FX3) | Yes | Yes |
| **Sufami Turbo** | Yes | Yes |
| **BS-X Memory Packs** | Yes, except in SA-1 cartridges | Yes |
| **Game Boy** (Super Game Boy) | Yes | Yes |
| **Game Boy Color** | Experimental, some screens in the wrong colors | Experimental |
| **NES** | Experimental, no VRC6 or Camerica games | Experimental, no MMC2 or MMC4 games (*Punch-Out!!*) |
| **Famicom Disk System** | Experimental, missing the extra sound channel | Experimental |
| **Master System** | Experimental, no Codemasters games | Experimental |
| **Atari 2600** | Experimental, no 32 KB games | Experimental, no *Decathlon* or *Robot Tank* |
| **MP3 and WAV player** (SNESAMP) | No | Yes |

*Experimental* means that some games still freeze or show glitches, and the menu warns you before they start. Master System games do not save to the card yet. Check a game in the [compatibility list](https://sd2snes.ludufre.com/gamesdb/compatibility), or see the [NES mappers](docs/reference.md#nes-mappers) of each board.

The in-game menu, cheats and savestates are for SNES games. Super FX 3 and a few rare cartridges do not have the menu or savestates; SPC7110 and Sufami Turbo have the menu, but not savestates. The Super Game Boy has savestates of its own, in **Configuration > SGB Settings**.

## Features

This is the short list. The site shows [every feature in detail](https://sd2snes.ludufre.com/firmware/features/?lang=en), with pictures and options.

### Menu and library

- **Box art and info cards:** cover, screenshot or video clip, and a description before the game starts.
- **10 languages**, with a short description for every option.
- **Themes, music and sounds:** get themes in the [gallery](https://sd2snes.ludufre.com/studio/themes/?lang=en), or make your own [theme](https://sd2snes.ludufre.com/theme/?lang=en), [font](https://sd2snes.ludufre.com/studio/fonts/?lang=en) and [sounds](https://sd2snes.ludufre.com/studio/sounds/?lang=en).
- **File manager:** copy, move, rename and delete on the console.
- **Saves screen:** every save and savestate slot, with its date.
- **Game options:** settings for one game only.
- **Players** for `.spc`, `.pcm` and `.nsf` music.
- **SNESAMP**, a player for the MP3 and WAV files of a folder (Mk.III only): titles from the files' tags, seek, shuffle, repeat and a spectrum display. The cartridge decodes the music and plays it through its own sound output. Open a file, or **Main menu > Music player** in its folder.
- **SNES Mouse** support, parental lock and a cartridge memory test.

### During the game

<img src="gfx/diffs/savestates.gif" width="400" alt="Saving and loading a savestate">

- **In-game menu** on **L + R + Y + Left**: cheats, savestates, saves, guides and trainer.
- **Savestates** in games with special chips too.
- **Guides:** read the game's manual on the TV, with the game paused.
- **Trainer:** search the memory for lives or coins, then freeze the value or save it as a cheat.
- **Reset** takes you back to the menu, on the game you were playing.

### Patches and cheats

- **IPS and BPS patches** applied when the game starts. The original ROM stays as it is.
- **Several patches for one game:** pick one from a list, or create a patched copy.
- **Cheats** you can turn on, type in and edit on the console, in the menu or in the game.

### Other consoles and rare cartridges

<img src="gfx/diffs/gbc.gif" width="400" alt="A Game Boy Color game running">

- **NES, Famicom Disk System, Master System, Game Boy Color and Atari 2600**, straight from the file list, with turbo on **X** and **Y**.
- **Rare chips:** Seta ST011 and ST018, and the RP2040 in *Xeno Crisis*.
- **Tournament cartridges:** Campus Challenge '92 and PowerFest '94, with the round timer.
- **Unlicensed cartridges** from the original dump, *Super 20 in 1* and *Gamars Puzzle*.
- **SNES Classic** `.sfrom` files.

If a game needs a chip or BIOS file that is not on the card, the menu tells you which one.

## Online with the sd2snes+ Link

<img src="gfx/diffs/linkplay.gif" width="400" alt="A DOOM match between two consoles">

The [sd2snes+ Link](https://sd2snes.ludufre.com/link/?lang=en) is a small ESP32-S3 board that plugs into the cartridge's USB port. There is nothing to open or solder: you [install it from the browser](https://sd2snes.ludufre.com/link/install/?lang=en).

- **Link Play (beta):** SNES games over the internet, for 2 to 5 consoles. See the [list of games](https://sd2snes.ludufre.com/link/games/?lang=en).
- **Friends, quick match and open rooms (beta)**, to find someone to play with.
- **Game Boy link cable (beta)** between two consoles.
- **RetroAchievements** on the real console.
- **Cloud saves:** your saves and savestates go up on their own.
- **Cloud patches:** find translations and hacks for your ROM and install them from the TV.
- **Radio**, **Satellaview** broadcasts and your game on **Discord**.
- **Bluetooth mouse** in *Mario Paint*.
- **ROM search** by name, the clock set by the internet, and the card in the Web Manager over Wi-Fi.

Making a homebrew game? The [Link SDK](https://sd2snes.ludufre.com/sdk/) lets it use the internet.

## Help and bug reports

Questions, translations and people to play with are on [Discord](https://discord.gg/5X6pMDCpjE), in English and Portuguese. Found a bug? [Open an issue](https://github.com/ludufre/sd2snes/issues) with your board, the firmware version and the name of the game. If it also happens on the original firmware, report it to the [original project](https://github.com/mrehkopf/sd2snes).

## Credits and license

- Menu music: "un tarde" by K. Jose, licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/); "Jungle song" and "28" by Beyond (public domain). Each `.spc` embeds the [SNESMOD](https://github.com/mukunda-/snesmod) SPC700 driver (MIT, © 2009-2025 Mukunda Johnson).

- IPS/BPS patching and the original reset-to-menu work: [@Xeroxxx](https://github.com/mrehkopf/sd2snes/pull/293) (adapted here).
- In-game cheat menu: [@Relikk](https://github.com/Relikk).
- 6502 CPU core used by the Atari 2600 core: [verilog-6502](https://github.com/Arlet/verilog-6502) by [@Arlet](https://github.com/Arlet) (Arlet Ottens), vendored in `verilog/sd2snes_a26/arlet/`. The TIA, RIOT, video and audio blocks around it are original implementations written from public documentation.
- Atari 2600 on the Mk.II and the four Atari palettes: [STorm2600](https://github.com/AndinhoNFS/STorm2600-sd2snes-Chip-mk2) by [@AndinhoNFS](https://github.com/AndinhoNFS) (GPL-2.0-or-later): the core in `verilog/sd2snes_atari/` (its own 6507, TIA, RIOT and mappers), the SNES-side player in `snes/atari/` and the Mk.II firmware side of `src/atari.c`.
- Master System on the Mk.II: STormSMS by [@AndinhoNFS](https://github.com/AndinhoNFS) (GPL-2.0-only), the core in `verilog/sd2snes_smsmk2/` (its own microcoded Z80, VDP and PSG), the SNES-side player in `snes/smsmk2/` and the Mk.II firmware side of `src/sms.c`.
- NES on the Mk.II: STormNes by [@AndinhoNFS](https://github.com/AndinhoNFS) (GPL-2.0-only): the core in `verilog/sd2snes_nesmk2/` (21 variants), the SNES-side player in `snes/nesmk2/`, the Mk.II firmware side of `src/nesmk2.c` and the palette module `src/modules/nespal/`.
- Famicom Disk System: [STorm FDS](https://github.com/AndinhoNFS) by [@AndinhoNFS](https://github.com/AndinhoNFS) (GPL-2.0-only): the disk drive and disk registers (`fds_drive.v`, `fds_regs.v`), the Mk.II core in `verilog/sd2snes_fds/` (built on the author's STormNes NES core, `verilog/sd2snes_nesmk2/`), the Mk.II SNES-side player in `snes/nesmk2/` and the disk image and save code (`src/fdsmk2.c`, `src/fds_disco.c`). On the Mk.III the FDS is a variant of this fork's NES core (`verilog/sd2snes_nes_fds/`), whose FDS sound channel was written for this fork from the NESdev wiki.
- Game Boy Color on the Mk.II: by [@AndinhoNFS](https://github.com/AndinhoNFS) (GPL-2.0-only, like the core it is built on; his new files, such as the CPU, are GPL-2.0-or-later): the core in `verilog/sd2snes_gbcmk2/` (a cut-down build of the Game Boy Color core with his own microcoded SM83 CPU, a timing-only PPU and a shorter line log, so that it fits the Mk.II's FPGA), the SNES-side player in `snes/gbcmk2/` and the Mk.II firmware side of `src/gbc.c`.
- SPC7110 core: written for this fork. The ALU, data port, memory mapping and decompressor are RTL adaptations of the SPC7110 implementation in [ares](https://github.com/ares-emulator/ares) (ISC, © 2004-2025 ares team, Near et al; original decompressor by neviksti, optimized by talarubi); every derived file carries the ISC notice. The RTC-4513 interface and the register protocol around it were written from public documentation. The expansion-ROM mapping used by the *Far East of Eden Zero* fan translations (banks $40-4f) was first implemented by [@terminator2k2](https://github.com/terminator2k2) in his fork.
- Competition cart support (Campus Challenge '92 / PowerFest '94): first implemented for sd2snes by [@terminator2k2](https://github.com/terminator2k2). This fork's implementation was written independently, from a register/timer specification recovered by disassembling the cartridges' own menu programs, cross-checked against [MAME](https://github.com/mamedev/mame) (`sns_pfest94`, BSD-3-Clause, © Fabio Priuli) for the PowerFest '94 timer rule.
- Seta ST011 and ST018 cores (including the ARMv3 CPU of the ST018, written from scratch), the copy-protected bootleg core with its dump tools, the Xeno Crisis core and its soft CPU support code (`xc_soc`, [sd2snes-xenocrisis](https://github.com/sttng/sd2snes-xenocrisis)), the pipelined Super FX 3 CPU (`gsu_fx3`, [sd2snes-super](https://github.com/sttng/sd2snes-super/tree/SuperFX3)), the Mk.II build of the Super 20 in 1 core, and the unusual bank $4F DSP-1 map of *Hind Strike* (brought over by [@terminator2k2](https://github.com/terminator2k2)): M2M ([@sttng](https://github.com/sttng)). The bootleg protection schemes follow [fullsnes](https://problemkaputt.de/fullsnes.htm) and the nesdev research by nocash and Revenant, cross-checked against [MAME](https://github.com/mamedev/mame).
- Super 20 in 1 multicart core, Gamars Puzzle mapper and SFROM support: [@terminator2k2](https://github.com/terminator2k2), who also brought these contributions together. The Super 20 in 1 bank register follows [MAME](https://github.com/mamedev/mame)'s `sns_rom_20col_device` (GPL-2.0+, © Fabio Priuli, byuu).
- Sufami Turbo support: written for this fork. The cartridge memory map was taken from the board database of [ares](https://github.com/ares-emulator/ares) (ISC, © 2004-2025 ares team, Near et al), board BANDAI-PT-923, cross-checked against [MAME](https://github.com/mamedev/mame) (`sns_rom_sufami`, BSD-3-Clause, © Fabio Priuli) and the fullsnes hardware notes. No code from either project is used: both are reference documentation for a map the hardware defines.
- Z80 CPU core used by the Mk.III Master System core: [TV80](https://github.com/hutch31/tv80) by Guy Hutchison, based on the T80 core by Daniel Wallner, vendored in `verilog/sd2snes_sms/tv80/`.
- NES core (Mk.III): the CPU, PPU, APU and memory mapper in `verilog/sd2snes_nes/` (`cpu.v`, `ppu.v`, `apu.v`, `mmu.v`, `nes.v`, `compat.v`) come from [fpganes](https://github.com/strigeus/fpganes) by Ludvig Strigeus (GPL-2.0), adapted to the sd2snes; each file keeps its notice.
- SNESAMP: the player ROM (`bin/snesamp.bin`) comes from [snesamp](https://github.com/lucaslealdev/snesamp/tree/sd2snes) (GPL-2.0). The MP3 decoder in `src/mad/` is derived from [libmad](https://www.underbit.com/products/mad/) (© 2000-2004 Underbit Technologies, Inc., GPL), changed to work in 15 KB of RAM.
- Game Boy Color core: built on the Super Game Boy core of the original sd2snes project ([@RedGuyyyy](https://github.com/RedGuyyyy)), extended to the Color hardware from the [Pan Docs](https://gbdev.io/pandocs/), with [SameBoy](https://github.com/LIJI32/SameBoy) (MIT, © Lior Halphon), gambatte and [ares](https://github.com/ares-emulator/ares) as behavioural references; the OAM DMA bus-conflict rules follow SameBoy's model. The boot ROM shipped as `cgb_boot.bin` is SameBoy's, under the same MIT licence (`cgb_boot.LICENSE` on the card).
- Fixes and features brought over from the official firmware v1.12.0 (SA-1 accuracy and MSU-1 on the Mk.II's SA-1 core, `$213F` and the region patch, the reset hook, the clock's day of the week and others): ikari_01 ([@mrehkopf](https://github.com/mrehkopf)), adapted here.
- USB fixes from [mrehkopf/sd2snes#316](https://github.com/mrehkopf/sd2snes/pull/316): [@JamesDunne](https://github.com/JamesDunne).
- Super System Analyzer (`voultar-analyzer.sfc`, the menu's *SNES test*): [Voultar](https://wiki.voultar.com/snes/super_system_analyzer), included with permission.
- PixelFX Morph support in the Link: idea and tests on a real Morph by [@OnkelLom](https://github.com/OnkelLom).
- Project, translation, covers and web tools: [@ludufre](https://github.com/ludufre).
- Original [sd2snes project](https://github.com/mrehkopf/sd2snes) and its contributors: [@mrehkopf](https://github.com/mrehkopf), [@RedGuyyyy](https://github.com/RedGuyyyy), [@Relikk](https://github.com/Relikk), [@furious](https://github.com/furious), [@redacted173](https://github.com/redacted173), [@francois-berder](https://github.com/francois-berder), [@Godzil](https://github.com/Godzil), [@mlarouche](https://github.com/mlarouche), [@devinacker](https://github.com/devinacker), [@Xeroxxx](https://github.com/Xeroxxx), [@tcprescott](https://github.com/tcprescott), [@freelancer42](https://github.com/freelancer42), [@LuigiBlood](https://github.com/LuigiBlood), [@DevLaTron](https://github.com/DevLaTron), [@gasparitiago](https://github.com/gasparitiago).

Licensed under **GPL-2.0**, following the original sd2snes project. sd2snes+ changes © 2026 Luan Freitas and contributors. Source for every released firmware binary is in this repository and its Git tags/releases. The [sd2snes+ Link](https://sd2snes.ludufre.com/link/), the dongle on the cartridge's USB port, is a separate program under its own license and is not part of this repository; the headers that describe the interface between the two (`src/link_abi.h`, `src/netblk.h`, `src/radio.h` and `src/romidx_fmt.h`) are dual-licensed `GPL-2.0-only OR MIT`. See also the [original README](https://github.com/mrehkopf/sd2snes/blob/master/README.md) and [Save States (FURiOUS)](https://github.com/mrehkopf/sd2snes/blob/master/README.Savestates.FURiOUS.md).
