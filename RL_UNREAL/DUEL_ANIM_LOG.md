# Duel animation polish log

Session 2026-12-05 02:20–08:00. Only the playable duel is touched: `/Game/DuelPlay` montage copies and Duel code.
Training originals (`/Game/CombatSandbox`) and the headless training copy are unchanged (backup + md5 manifest: `Saved/AnimBackup/20261205_0218`).

Judging tool: `Tools/duel_scenario.py <1-4> <sec> tag=..` runs a PIE scenario in 0.25x slow motion (`duel.ScenarioSlomo`) and builds
contact sheets in `Saved/DuelShots/sheets`. Shots named with `{t}` carry the real game time (centiseconds) at capture.

| # | Time | Criterion | Finding | Change | Result |
|---|------|-----------|---------|--------|--------|
| 1 | 02:50 | A5 guard raise/lower | Plain 0.22 s crossfade from idle to the guard loop: the sword travels in a straight line and the raise looks like a pose swap. | Player only: raise plays `APose2DefenseR_Root` (0.40 s) once and hands over to `DefenseR_Loop`; release plays `DefenseR2APose_Root` (0.57 s). The lower clip never blocks actions (excluded from `ActionMontage`), so attacks/dodges/movement cut it at once. Guard timing (startup, parry window) unchanged. | g3: lower is smooth; the raise dipped back to idle at the handover. |
| 2 | 03:05 | A4 blend pop | Raise clip blend-out 0.12 s vs loop blend-in 0.22 s → the base pose showed through mid-crossfade (sword dropped and came back). | Handover blend = max(GuardBlendIn, 0.12) on both sides. | g4: continuous raise in ~5 shots, no dip. |
