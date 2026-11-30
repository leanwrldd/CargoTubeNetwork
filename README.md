# CargoTube Network

Beta Satisfactory 1.2 mod (SML ^3.12.0): dual-lane spline cargo tubes, junctions with
path reservations, snap-on stackable station modules and self-propelled pods.

Current state (0.4.0 beta): tubes, supports, tube-side and free-standing stations with stackable modules,
fluid stations, pods, pioneer transport, station display boards, supplier links, station UI, MAM research,
and 4-way junctions. Tested in game, mainly in single player.

Known limits for the beta:
- Multiplayer (host + clients) is not verified; dedicated servers are untested.
- Conflicts with AdvancedFluidBuffer: saves with its tanks crash on load (that mod's 1.2 layout mismatch,
  not this mod; see DESIGN.md).

See DESIGN.md.

## Layout

- Repo root = plugin root. Junctioned into `C:\SF\SML\Mods\GameFeatures\CargoTubeNetwork`.
- `CargoTubeNetwork` is the folder, `.uplugin`, mod reference and C++ module name. Keep them identical.
- `Content/CargoTubeNetwork.uasset` is the FGGameFeatureData asset; `BuiltInInitialFeatureState` is
  `Active` in the `.uplugin`.
- `Scripts/create_assets.ps1` regenerates editor assets headlessly.
- `Scripts/check_station_ui.ps1` checks the vanilla widget names the station window uses (see DESIGN.md "Station UI").

## Build

1. `C:\SF\scripts\build-editor.ps1` (needed before the first Alpakit run of a new mod).
2. `Scripts\create_assets.ps1`.
3. `C:\SF\scripts\alpakit-dev.bat -Mod CargoTubeNetwork`.

To confirm it loaded, search `%LOCALAPPDATA%\FactoryGame\Saved\Logs\FactoryGame.log` for `LogCargoTube`.

See [DESIGN.md](DESIGN.md) for design notes.
