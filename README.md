# Reload From DD

Your equipment takes its consumables straight from the **Dimensional Depot**:

- **Weapon ammo**: rifle ammo, rebar and nobelisks, when reloading
- **Jetpack fuel** and **chainsaw fuel**, when refuelling
- **Gas mask filters** and **hazmat suit filters**, when a new filter is needed
- **Healing items** (berries, nuts, mushrooms, inhalers) used from your hand

Nothing has to be in your inventory. The equipment counters on the HUD show both parts, for example `5 + 40` (5 in your inventory, 40 in the depot), and a notice warns you when your ammo, fuel, filters or healing items run low.

## Installation

You need Satisfactory 1.2.5.1 (build 520140 or newer) with Satisfactory Mod Loader (SML) 3.12.1 or newer installed.

The easiest way is [Satisfactory Mod Manager](https://smm.ficsit.app/): search for **Reload From DD**. It installs the version published on ficsit.app, which can be older than the newest release here. To install a release from this repository by hand instead:

1. From the Releases page, download the zip for where it will run:
   - `ReloadFromDD-Windows.zip` for your game
   - `ReloadFromDD-WindowsServer.zip` or `ReloadFromDD-LinuxServer.zip` for a dedicated server
2. Extract it into `FactoryGame/Mods/ReloadFromDD/` inside the game or server folder, so that `ReloadFromDD.uplugin` sits directly in that folder.
3. Start the game or server. The mod appears under **Mods** in the main menu.

In multiplayer, every player and the host or server need the same version.

## Inventory or depot first?

The mod follows the game's own setting, **"Take from inventory before Dimensional Depot"** (the same one that building and crafting use). Each player's own setting applies to them.

- **Inventory first:** your inventory is used first and the depot covers the rest. For healing items, the stack in your hand is used first; when only one is left, the depot pays instead, so the item stays in your hand while the depot has more.
- **Depot first:** the depot is used first and your inventory covers the rest. For healing items, the depot pays while it has stock.

## Settings

Open **Mods → Reload From DD** from the main menu or the pause menu. Every switch is on by default, and changes apply immediately. The switches are personal: in multiplayer, each player's own settings apply to them.

| Setting | What it covers |
|---|---|
| Weapon ammo | Rifle ammo, rebar and nobelisks |
| Jetpack fuel | All jetpack fuels |
| Chainsaw fuel | Solid biofuel for the chainsaw |
| Gas mask and hazmat filters | Gas mask filters and iodine-infused filters |
| Healing items | Berries, nuts, mushrooms and medicinal inhalers |
| Low-stock warning | A notice when what your equipment uses runs low, and again when it runs out (see below) |
| Show inventory + depot on the HUD | The equipment counters show `inventory + depot` instead of one total |

A switched-off kind behaves exactly like the base game.

### Low-stock warning

The warning counts your inventory and the depot together, for the equipment you're using:

| Equipment | Warns below |
|---|---|
| Weapon in your hand | one magazine of the ammo it reloads next |
| Jetpack, chainsaw | 10 fuel items |
| Gas mask, hazmat suit | 2 filters |
| Healing item in your hand | 5 items |

It shows the game's own centre-screen notice, for example "Low on Rifle Ammo: 10 left (inventory and Dimensional Depot)", and "Out of ..." at zero. It warns again after you restock and run low once more. Equipping an item or switching its kind back on while it's still low also warns again.

## Multiplayer

- **Install the mod on the server or host and on every player's game.** Players without it can't join.
- **Every player uses their own switches,** host included. A joined player can turn on a kind the host has off, and the other way round. Your switches apply from the moment you join.
- **All players share one depot,** as in the base game.

### Dedicated servers

A dedicated server has no switches of its own: each player's settings decide for them. `ReloadFromDD.cfg` on a server is no longer used (it was in 0.1.x).

From the Server Manager console (admin rights), `RFDD.Status` lists the switches of every connected player. The server refuses `RFDD.Set`: players change their switches in their own Mod Options.

## Limits and notes

- **Vanilla Addons:** the Vanilla Addons mod has the same feature. If it is installed, this mod stays inactive (and says so in the log), so items are never counted or taken twice. Use one or the other.
- **Other mods:** equipment from other mods is covered when it uses the base game's weapon, jetpack, chainsaw or filter code. Tested: Better Guns 1.0.1 (the ARM-A1 and SM-237 reload from the depot, in single player and for a player joined to a listen-server host; the low-stock warning counts their real magazine size) and Nobelisk Plus 1.0.5 in single player (including its Pulse Rebar).
- **Saves:** nothing is written into your save. Removing the mod returns everything to the base game's behaviour.
- **No depot built:** like building from the depot in the base game, the mod uses whatever the depot holds.
- **HUD counters.** The equipment HUD's item counts (spare ammo, chainsaw and jetpack fuel, gas mask and hazmat filters, healing items) include the depot when that kind is switched on, as `inventory + depot` or as one total. They also update by themselves within a few seconds when only the depot changes, for example when an uploader adds ammo. A joined player's counters include the depot once the depot itself has reached their game; in one test on a large save that took 23 seconds after joining.

## Status

Version 0.1.0 has been tested on Windows in single player, as a listen-server host with a joined player, and on Windows and Linux dedicated servers with a joined player, using a late-game save. Tests were driven by console scripts that set exact inventory and depot counts:
- every kind, with the depot only and with inventory plus depot, under both priority settings
- each switch turned off, including a host or server turning one off for a joined player
- a joined player's reload, eating, filters and jetpack: the server takes the items from the depot and the player's game shows matching counts
- a manual playthrough of every item, including the hazmat suit against radiation and the Mod Options menu
- edge cases: a full inventory, the depot emptied during a reload, less than a full magazine available, a jetpack with only a non-preferred fuel, and no fuel at all

Version 0.1.1's HUD counter fix was tested in single player and with a player joined to a Windows dedicated server: the counters with depot stock only, with the depot changing on its own, and with each kind switched off.

Version 0.2.0 was tested with the same scripted approach, on a late-game test save:
- single player: every kind under both priority settings, the edge cases above, ammo switching to depot-only types, the low-stock warning for each kind (low, out, after a restock, switched off), and the HUD's `inventory + depot` counters for every slot, switched on and off
- per-player switches: as a listen-server host with a joined player, and with a player joined to a Windows dedicated server, each side turning its own switches off and on while the other's stayed as they were; the HUD counters on both kinds of joined player
- a player joined to a Linux dedicated server: the rifle and the jetpack using the depot, their HUD counters, and the player's own Ammo switch off and on
- a joined player driving a vehicle while the depot's fuel changes: their switches stay in effect and the jetpack keeps its fuel type
- Better Guns 1.0.1 in single player and as a listen-server host with a joined player; Nobelisk Plus 1.0.5 in single player

It has not been tested in an internet game across several PCs; all multiplayer tests ran on one PC.

## Building from source

1. Set up the [SML starter project](https://docs.ficsit.app/satisfactory-modding/latest/Development/BeginnersGuide/index.html) with the Unreal Engine version it requires.
2. Clone this repository into the starter project as `Mods/ReloadFromDD`.
3. Package it with Alpakit. Building the LinuxServer target also needs Unreal's Linux cross-compile toolchain.

`Tools/create_config_asset.py` creates or updates the Mod Options asset (`Content/ReloadFromDDConfiguration.uasset`) and `Tools/verify_config_asset.py` checks it. Both run headless in the editor, with instructions at the top of each file. `Tools/make_icon.py` redraws the icon and needs Python with Pillow.

For development, set `RELOADFROMDD_DEV_COMMANDS=1` in `ReloadFromDD.Build.cs`. That adds `RFDD.*` test commands and a script runner; the test scripts are in `Tools/tests/`. `Docs/recon.md` lists the game functions the mod hooks.

## License

Copyright (C) 2026 Zambie223

Reload From DD is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See [LICENSE](LICENSE) for the full text.

## Responsible AI use disclosure

Most of the code, tooling and documentation in this mod were written by an AI coding assistant (Claude, made by Anthropic, used through Claude Code), working under the maintainer's direction. The maintainer set the requirements and design decisions. Correctness was checked with scripted runs against a real Satisfactory game client and dedicated servers (see Status above), but not every line has been reviewed by a person. AI-written code can contain mistakes: review it before relying on it, and back up your saves.
