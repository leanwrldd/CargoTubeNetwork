# CargoTube Network

Work in progress Satisfactory 1.2 mod (SML ^3.12.0): dual-lane spline cargo tubes, junctions with
path reservations, snap-on stackable station modules and self-propelled pods.

Current state: **scaffold only** (0.1.0). The module loads and logs to `LogCargoTube`; it adds no
buildables and no hooks yet.

## Layout

- Repo root = plugin root. Junctioned into `C:\SF\SML\Mods\GameFeatures\CargoTubeNetwork`.
- `CargoTubeNetwork` is the folder, `.uplugin`, mod reference and C++ module name. Keep them identical.
- `Content/CargoTubeNetwork.uasset` is the FGGameFeatureData asset; `BuiltInInitialFeatureState` is
  `Active` in the `.uplugin`.
- `Scripts/create_assets.ps1` regenerates editor assets headlessly.

## Build

1. `C:\SF\scripts\build-editor.ps1` (needed before the first Alpakit run of a new mod).
2. `Scripts\create_assets.ps1`.
3. `C:\SF\scripts\alpakit-dev.bat -Mod CargoTubeNetwork`.

To confirm it loaded, search `%LOCALAPPDATA%\FactoryGame\Saved\Logs\FactoryGame.log` for `LogCargoTube`.

See [DESIGN.md](DESIGN.md) for design notes.
