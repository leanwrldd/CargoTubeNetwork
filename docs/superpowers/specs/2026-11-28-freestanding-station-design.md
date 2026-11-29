# Free-standing stations (short design, 2026-11-28)

## Intent
Build a Cargo Tube Station (and Fluid Tube Station) on its own, before any tube exists, then run tubes to it.
Today the station hologram refuses to build unless it is snapped onto a tube.

## What already exists
- Stations have tube snap points at both ends (`TubeSnapPoint0/1`, on the clamp line, facing in). The tube hologram
  snaps to them on a station that has no tube, so the tube runs straight through the clamp line.
- A built station links to any tube within 6.4 m of its clamp line (`ResolveTube`, retried every 5 s while unlinked).
So connecting tubes afterwards already works. Only placement is missing.

## Design
1. **Placement.** The station hologram drops the "must snap to a tube" requirement. Aimed at a tube: unchanged
   (clamps on, straight and slope checks). Aimed at anything else: placed like a normal building on ground or
   foundations, with the normal floor and clearance checks.
2. **Raised on legs** (user ask: "small supports, like a storage container"). Free-standing, the station is lifted
   so its tube centre line sits 12 m above the floor it stands on, the same height as the lowest tube support.
   A level tube then runs from the station to a 12 m support without sloping. The station floor is the tube's
   underside, so the lift is 4 m. Vanilla `UFGFactoryLegsComponent` (what storage containers use) draws the legs
   down to the ground, so they also follow uneven terrain.
   - Leg sockets added to `SM_CargoTubeStation` (four corners of the footprint), by script like the other sockets.
   - Leg mesh: vanilla's default factory leg unless it looks wrong at this scale; then the support pole mesh.
   - Legs only when free-standing. A station clamped onto a tube shows none.
3. **Tubes afterwards.** Unchanged: aim the tube hologram at the station, it snaps to an end point, and the station
   links within 5 s.
4. **Fluid stations** inherit all of this. **Modules** are unchanged (they stack on the station, legs or not).

## Approaches considered
- **Remove the must-snap check, reuse the snap points** (picked): smallest change, the tube side is already built.
- **Real tube ports, like a junction**: the station becomes a routing node. Much bigger change to routing and
  docking for no gain the user asked for. Not picked.

## Non-goals
- No change to how pods dock or route.
- No new tube snapping rules.

## Left to the builder
- Whether hanging modules under a free-standing station clash with the legs (likely: block hanging modules on a
  free-standing station, or let legs start below the lowest module).
- Exact leg count and spacing for a 16 x 8 m footprint.
- Likely fine but unproven: legs on a plain `AFGBuildable`. The hologram side lives in `AFGBuildableHologram`
  (`mLegs`), the station hologram's base, not in the factory classes. If it still fails, legs are drawn by our own
  code with the same look.
