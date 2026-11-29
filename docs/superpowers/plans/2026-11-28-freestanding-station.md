# Free-standing Stations Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Let Cargo Tube Stations (and Fluid Tube Stations) be built on their own, raised 4 m on legs, with tubes connected afterwards through the existing end snap points.

**Architecture:** The station hologram stops requiring a tube. Free-standing placement lifts the station 4 m and marks it `mFreeStanding` (saved, replicated). Legs come from vanilla `UFGFactoryLegsComponent` added to the station Blueprints by script, attached to the station mesh, reading four new mesh sockets. Stations that are not free-standing destroy that component before `AFGBuildable::BeginPlay` creates leg instances. Tube linking is unchanged (`ResolveTube`).

**Tech Stack:** UE 5.6.1-CSS, SML 3.12, C++ (`Source/CargoTubeNetwork`), editor Python (`Scripts/`).

**Spec:** `docs/superpowers/specs/2026-11-28-freestanding-station-design.md`

## Global Constraints

- Tube centre of a free-standing station = `CargoTube::SupportMinHeightCm` (1200 cm) above the floor it stands on, so the lift is `SupportMinHeightCm - OuterDiameterCm * 0.5f` = 400 cm. Derive it, never hard-code 400.
- Clamped-on-tube placement must behave exactly as today (straight and slope checks, no legs, no floor needed).
- Legs only on free-standing stations, including stations loaded from saves made before this change (those are all tube-clamped: no legs).
- Hanging modules under a free-standing station are refused (spec "Left to the builder", settled: block).
- No em dashes in any user-facing text. Commits only when the user asks; author leanwrldd, no AI attribution lines.
- This repo has no automated test framework. Every task is proven by a clean editor build (`C:\SF\scripts\build-editor.ps1`) plus the in-game checks it lists, run by the user after `alpakit-dev.bat -Mod CargoTubeNetwork` (launched in a visible window, never polled).

## Review Focus

1. **Old saves:** tube-clamped stations built before this change must load with no legs, since they have no `mFreeStanding` flag. Pinned in Task 2, step 5.
2. **A clamped station high above the ground** (tube 30 m up) must not grow legs, either in the hologram or once built. Pinned in Task 2, step 5.
3. **Free-standing on a foundation vs on terrain:** both lift 4 m, and the legs reach the surface under them, including slopes. Pinned in Task 2, step 5.
4. **Multiplayer client:** a client must see the same legs (or none) as the host. `mFreeStanding` is replicated and the feet offsets replicate in vanilla. Pinned in Task 2, step 5.
5. **Tube to a free-standing station:** aiming the tube hologram at it snaps to an end point at 12 m and the station links within 5 s. Pinned in Task 1, step 5.

---

### Task 1: Free-standing placement and the flag

**Files:**
- Modify: `Source/CargoTubeNetwork/Public/CargoTubeConstants.h` (next to `SupportMinHeightCm`)
- Modify: `Source/CargoTubeNetwork/Public/CargoTubeStation.h`, `Private/CargoTubeStation.cpp`
- Modify: `Source/CargoTubeNetwork/Public/CargoTubeStationHologram.h`, `Private/CargoTubeStationHologram.cpp`
- Modify: `Scripts/create_assets.py` (station and fluid station description texts: "Snaps to the side of a cargo tube" also says "or stands on its own")

**Interfaces:**
- Produces: `constexpr float CargoTube::StationFreeStandingLiftCm = SupportMinHeightCm - OuterDiameterCm * 0.5f;`
- Produces: `bool ACargoTubeStation::IsFreeStanding() const;` `void ACargoTubeStation::SetFreeStanding(bool);` (hologram, before BeginPlay), backed by `UPROPERTY(SaveGame, Replicated) bool mFreeStanding = false;`

- [ ] **Step 1: Station flag.** Add `mFreeStanding` and its accessors; add it to `GetLifetimeReplicatedProps`. Default false, so every station in an old save reads as tube-clamped.
- [ ] **Step 2: Hologram.** Override `SetHologramLocationAndRotation(const FHitResult&)`: when `mSnappedTube` is not valid, call Super, then lift by `StationFreeStandingLiftCm` along world Z. In `CheckValidPlacement`, drop the `UFGCDMustSnap` disqualifier; keep the straight and slope ones for the snapped case. In `CheckValidFloor`, skip the vanilla floor check in both cases (free-standing sits 4 m above the hit by design; `IsValidHitResult` already limits what it can be placed on). In `ConfigureActor`, call `station->SetFreeStanding(!mSnappedTube.IsValid())`.
- [ ] **Step 3: Description texts** in `create_assets.py` for both station Blueprints. These only take effect on the next full asset run; note that in the commit, don't run it for this.
- [ ] **Step 4: Build.** Run `C:\SF\scripts\build-editor.ps1`. Expected: `=== BUILD SUCCEEDED (exit 0) ===`, no warnings from CargoTubeNetwork.
- [ ] **Step 5: In-game check (user).** Station aimed at the ground builds 4 m up (floating, legs come in Task 2). Aimed at a tube, it clamps as before. A tube aimed at the free-standing station snaps to one end, runs through the clamp line, and the log shows `linked to tube` within 5 s. A Request station there gets a pod.

### Task 2: Legs

**Files:**
- Create: `Scripts/station_legs.py` (helpers: `add_leg_sockets(mesh)`, `add_legs(bp, mesh_component_name="Mesh")`)
- Create: `Scripts/add_station_legs.py` + `.ps1` runner (applies the helpers to the two existing station meshes and Blueprints without a full asset rebuild; runner copied from `create_research.ps1`)
- Modify: `Scripts/create_assets.py` (call the same helpers where `Build_CargoTubeStation` and `Build_CargoTubeFluidStation` are built, so a full rebuild keeps the legs)
- Modify: `Private/CargoTubeStation.cpp` (`BeginPlay`), `Private/CargoTubeStationHologram.cpp`

**Interfaces:**
- Consumes: `ACargoTubeStation::IsFreeStanding()`, `mSnappedTube` (Task 1)
- Produces: sockets `SOCKET_Leg0..3` on `SM_CargoTubeStation` and `SM_CargoTube_FluidStationBase` at `(±(StationLengthCm/2 - 100), ±(StationDepthCm/2 - 100), 0)`; a `UFGFactoryLegsComponent` named `Legs`, child of the `Mesh` component, `mLegSocketNames = SOCKET_Leg0..3`, `mMaxLegLengthOverride = 2000`, `mMinimumLegLength = -1`, default leg and foot meshes

- [ ] **Step 1: Script helpers.** `add_leg_sockets` adds the four sockets (skips ones already present, so it re-runs cleanly). `add_legs` adds the component under the Blueprint's `Mesh` subobject handle and sets the properties above. Neither saves; callers save.
- [ ] **Step 2: Run** `Scripts\add_station_legs.ps1` (game and editor closed). Expected: log lines `CTN: legs on Build_CargoTubeStation (4 sockets)` and the same for the fluid station, exit 0.
- [ ] **Step 3: Station BeginPlay.** Before `Super::BeginPlay()`: if `!mFreeStanding`, find the `UFGFactoryLegsComponent` and `DestroyComponent()` it, so `AFGBuildable` creates no leg instances. This also covers old saves.
- [ ] **Step 4: Hologram preview.** While snapped to a tube, hide the hologram's legs (`mLegs`, from `AFGBuildableHologram`): `SetFeetOffsetsToZero()` and hide the component; restore when unsnapped. If vanilla re-traces them every frame anyway, override at the end of `SetHologramLocationAndRotation`/`TrySnapToActor` instead.
- [ ] **Step 5: Build, then in-game check (user).** `build-editor.ps1` succeeds. Free-standing on flat ground: four legs, about 4 m. On a slope: legs reach the terrain at each corner. On a foundation: legs stand on it. Clamped on a tube 30 m up: no legs, neither in the preview nor built. Old save: existing stations show no legs. Second player as client: same legs as the host.
- [ ] **Fallback, only if vanilla legs do not appear on our station at all:** stop and report before writing our own legs (the spec's fallback is "drawn by our own code with the same look"; the user picks the mesh).

### Task 3: Block hanging modules under free-standing stations

**Files:**
- Modify: `Public/CargoTubeStationModuleHologram.h`, `Private/CargoTubeStationModuleHologram.cpp`

**Interfaces:**
- Consumes: `ACargoTubeStation::IsFreeStanding()`; `ACargoTubeStationModule::GetStation()`
- Produces: `UCargoTubeCDNoHangOnLegs : UFGConstructDisqualifier` with text "Cannot hang modules under a station on legs"

- [ ] **Step 1:** In `CheckValidPlacement`, when `mSnappedHanging` and the stack's station `IsFreeStanding()`, add the disqualifier. Stacking on top stays allowed.
- [ ] **Step 2: Build, then in-game check (user).** Module aimed at the lower half of a free-standing station shows the red disqualifier text. Aimed at its top, it stacks. On a tube-clamped station, both directions work as before.

### Task 4: Docs and package

**Files:**
- Modify: `DESIGN.md` (new "Free-standing stations (2026-11-28)" section: lift, flag, legs, hanging blocked), `CHANGELOG.md` (one line)

- [ ] **Step 1:** Write both.
- [ ] **Step 2:** Launch `alpakit-dev.bat -Mod CargoTubeNetwork` in a visible window and hand over to the user for the in-game checks in Tasks 1 to 3.
