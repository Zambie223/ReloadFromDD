# Changelog

Changes made after the first public release are listed here.

## 0.2.0 (2026-12-27)

Needs Satisfactory 1.2.5.1 (build 520140) or newer and SML 3.12.1 or newer.

### Changed
- **Settings are per player.** Each player's own Mod Options decide what the mod does for that player, in single player, as a host and as a joined player. The host's or server's switches no longer apply to anyone else.
- **Dedicated servers:** `ReloadFromDD.cfg` on a server has no effect any more, and the server refuses `RFDD.Set`. `RFDD.Status` on the server lists every connected player's switches.
- **Joining a game:** your own switches apply from the moment you join. Before, a joined player's equipment ignored the depot until the host's settings arrived, which took up to 2 minutes on a large save. The depot still has to reach your game first.

### Added
- **Low-stock warning** (its own switch, on by default). A notice appears when what your equipment uses runs low, counting inventory and depot together, and again when it runs out:
  - ammo for the weapon in your hand: less than one magazine;
  - jetpack or chainsaw fuel: below 10;
  - gas mask or hazmat filters: below 2;
  - the healing item in your hand: below 5.
- **Inventory + depot on the HUD** (its own switch, on by default). The equipment counters show both parts, for example `5 + 40`: 5 in your inventory and 40 in the depot. Switched off, they show one total as in 0.1.1.

### Fixed
- Switching ammo type now reaches types that are only in the depot, for example homing rifle ammo.
- Joined players: the jetpack's fuel count and its available fuel types could stay one depot change behind (the count showed one too many). They now update once the depot's new amounts reach your game.

### Compatibility
- **Better Guns 1.0.1:** its ARM-A1 and SM-237 now reload from the depot. Before, they wouldn't reload when the ammo was only in the depot. The low-stock warning counts their real magazine size (50 for the ARM-A1). Tested in single player and with a player joined to a listen-server host.
- **Nobelisk Plus 1.0.5:** works, including its Pulse Rebar from the depot. Tested in single player.

## 0.1.1

### Fixed
- The equipment HUD's counts now include the depot: spare ammo for the rifle, rebar gun and nobelisk detonator, chainsaw fuel, and the fuel and filter counts for the jetpack, gas mask and hazmat suit. Before, they showed only what was in your inventory (reloading and refuelling from the depot already worked).
