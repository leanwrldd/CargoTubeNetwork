# CargoTube Network: design notes

The full design (logistics rules, junctions, stations, pods) lives in the project's design doc.
This file records decisions that affect the code and the art.

## Tube size

- **The cargo tube is about 4x the size of a vanilla hypertube** (user decision, 2026-11-18).
  Read as 4x the diameter, so the cross-section is about 16x the area.
- Vanilla hypertube diameter: not yet measured. Measure it from the `Build_PipeHyper` mesh bounds
  (or in game) before modelling the tube, then record it here with the derived cargo tube
  diameter. Clearance, snapping offsets and junction footprints all scale from that number.
- Implication: vanilla hypertube meshes, supports and attachments cannot be reused as is; the
  tube needs its own spline mesh, supports and clearance data.
