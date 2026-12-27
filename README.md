<div align="center">

# Overgrowth Online

A free, community-made continuation of [Wolfire Games' Overgrowth](https://overgrowth.wolfire.com),<br>
built on its open-source Phoenix Engine.

[![Latest release](https://img.shields.io/github/v/release/crxhvrd/overgrowth-online?label=download&style=for-the-badge&color=2ea44f)](https://github.com/crxhvrd/overgrowth-online/releases/latest)
![Windows 64-bit](https://img.shields.io/badge/Windows-64--bit-0078d4?style=for-the-badge)
[![License](https://img.shields.io/badge/license-mixed-lightgrey?style=for-the-badge)](LICENSES/README.md)

[Install](#install) •
[What's in it](#whats-in-it) •
[Mods](#mods) •
[Help](#help) •
[For developers](#for-developers) •
[License](#license-and-thanks)

<img src="Docs/Images/hero.jpg" alt="The online camp by the lake, in autumn" width="100%">

</div>

Overgrowth Online adds online play, generated maps, living weather, a new enemy AI and a rebuilt renderer to Overgrowth. Everything can also be played alone.

> [!NOTE]
> You need your own copy of [Overgrowth on Steam](https://store.steampowered.com/app/25000/Overgrowth/). This project is unofficial, and is not affiliated with or endorsed by Wolfire Games. It is a public test build, so expect bugs.

## Install

1. Download the zip from the [latest release](https://github.com/crxhvrd/overgrowth-online/releases/latest) and extract it.
2. Close Overgrowth and run **`install.bat`**. It finds the game through Steam.
3. Start Overgrowth from Steam as usual.

Hold <kbd>Shift</kbd> while it starts to play the normal game instead. `uninstall.bat` brings the original game back.

## What's in it

**Online play.** Gather with friends in a camp, pick what to play next, and come back to it afterwards: the story in co-op, arena matches with bots, walks through generated lands, or building a level together.

**Generated maps.** Arenas and landscapes of about a square kilometre, made in seconds: valleys, lakes, woods, mountains, canyons, fens and sea coasts. Everyone in the game gets the same one, and the next is always new.

**Weather and seasons.** On those maps the days pass and the weather changes by itself, from fog and thunderstorms to snow. Every visit begins at another hour, in another season. Snow, sand and mud keep footprints, water moves around whoever walks in it, and all of it stays on the characters. The changing weather and the seasons need Vulkan.

<table>
<tr>
<td width="50%"><img src="Docs/Images/landscape.jpg" alt="A beach on a generated coast"></td>
<td width="50%"><img src="Docs/Images/winter.jpg" alt="The lake from the picture above, in winter"></td>
</tr>
<tr>
<td>A generated coast</td>
<td>The lake from the top of this page, in winter</td>
</tr>
</table>

**Fighting.** A fourth difficulty, *Insane*, with an AI of its own. It judges timing and distance, looks after its health, uses weapons and works in groups. It doesn't read your inputs.

**Characters.** Real fur that moves with the wind and with every step, and gets wet, snowy, muddy and bloody. Each race has its own kind: sleek cats, scruffy rats, wolves with a mane.

**Graphics.** A renderer on OpenGL 4.6 and Vulkan 1.3 that uses all processor cores. Generated maps and the camp have ground, rock and bark from photo scans, woods and meadows that reach far into the distance, and light that shines through leaves, snow and ice. Vulkan adds volumetric clouds, changing weather, seasons, ray tracing, NVIDIA DLSS and AMD FSR. The game uses Vulkan where the graphics card supports it, and OpenGL otherwise. You can choose in **Settings > Screen > Renderer**.

**Controllers.** Xbox and PlayStation controllers work in the game and in every menu, with their own button icons and vibration. The DualSense's adaptive triggers and light bar are used too.

**Everything around it.** New menus and HUD, camera views, cheats, and control over the weather, the season and the time of day from the pause menu.

[Read more about each of these in the documentation.](Docs/README.md)

## Mods

Mods made for the original game work here, from the Steam Workshop or from a folder. [More about mods](Docs/Mods.md), with a list of tested ones.

- Maps, characters, weapons and items also work online, when everyone has the same ones on.
- Mods with their own fighting scripts bring back the original fighting while they are on, and only work alone.
- The Overhaul mod is part of the game now and no longer needed.

<details>
<summary><b>For mod authors</b></summary>

- Mods for the original game need no changes. For one written for this version, see [Mods](Docs/Mods.md#for-authors).
- The network code relies on hooks in `aschar.as` and `enemycontrol.as`.
- Mods can send their own data online: see the [script API](Docs/Markdown/Overgrowth%20Online%20Script%20API.md).
- **Physically based materials:** put `<colour map>_pbr.png` beside a colour map (red occlusion, green roughness, blue metalness, alpha height) and add `#PBR` to a level's Custom Shader.
</details>

## Help

<details>
<summary><b>The installer can't find the game</b></summary>

Tell it where the game is. In Steam, right-click Overgrowth > Manage > Browse local files shows the folder.

```bat
install.bat "D:\SteamLibrary\steamapps\common\Overgrowth"
```

`README.txt` in the zip explains how to install by hand.
</details>

<details>
<summary><b>I can't join my friend, or Multiplayer won't open</b></summary>

You both need the same version of Overgrowth Online, the same mods, and Steam running. If the Multiplayer menu names mods to turn off, those change the game's scripts and only work alone. To join by IP address, the host needs UDP port 25744 open.
</details>

<details>
<summary><b>My DualSense shows Xbox buttons, or its triggers do nothing</b></summary>

Steam Input is probably presenting it to the game as an Xbox controller. Turn Steam Input off in Overgrowth's controller settings in Steam and restart the game.
</details>

<details>
<summary><b>Does it change my normal game?</b></summary>

The installer puts a small launcher in place of `Overgrowth.exe` and keeps the original as `Overgrowth_stock.exe`. Your normal settings and mods are not touched: Overgrowth Online keeps its own in `Documents\Wolfire\OvergrowthOnline`.
</details>

<details>
<summary><b>Does it run on Linux or macOS?</b></summary>

The downloadable build is for 64-bit Windows. On 64-bit Linux, [build the standalone client](COMPILING.md#linux) to play by IP. Steam invites require the Steam build. macOS is unsupported.
</details>

## For developers

Only code and the project's own files are in this repository. The game's art, levels and sounds come from your copy of Overgrowth.

- [Documentation](Docs/README.md): all pages, ours and Wolfire's.
- [Compiling](COMPILING.md): building the game from source, including Linux multiplayer.
- [Rendering](Docs/Rendering.md): the new renderer compared to the original.
- [Networking](Docs/Networking.md): how online play works.
- [Building levels together](Docs/Building-Levels.md): what several people can do in one editor.
- [Script API](Docs/Markdown/Overgrowth%20Online%20Script%20API.md): the online functions for mods.

## License and thanks

> [!IMPORTANT]
> **Not everything here is open source.** The engine is under [Apache 2.0](LICENSE). Newer parts made entirely for Overgrowth Online are under PolyForm Strict: you can play with them and read them, but please don't copy, port or rewrite them for another project, in any programming language, without asking first. Those files say so at the top, and [this page](LICENSES/README.md) lists them.

Based on [Overgrowth's source code](https://github.com/WolfireGames/overgrowth), released by Wolfire Games. Third-party libraries keep their own licenses, listed in [THIRD_PARTY.txt](Tools/package/THIRD_PARTY.txt). The night sky is made from [NASA's Deep Star Maps 2020](https://svs.gsfc.nasa.gov/4851), and the scanned ground, rock and bark from [Poly Haven](https://polyhaven.com)'s free library.
