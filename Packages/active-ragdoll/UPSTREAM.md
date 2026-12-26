# Active Ragdoll Design References

This package provides a **100% clean-room original C++20 implementation** of procedural locomotion, dynamic balance recovery, and protective arm bracing systems for Lucia Engine. No external code, shaders, or assets were copied.

## License

- **Package license:** MIT (matching Lucia Engine).
- **Third-party code:** None (clean-room implementation; no `THIRD_PARTY_NOTICES.md` entry required).

## Architectural Design References

| Local Module | Reference Topic | Reference URL |
| --- | --- | --- |
| `Native/ProceduralGait.h`, `Native/ProceduralGait.cpp` | Procedural Animation (predictive footholds, phase-driven gait scheduling, parabolic swing lift, hip bob/sway, slope adaptation) | `https://blueprintbin.com/procedural-animation` |
| `Native/BalanceRecovery.h`, `Native/BalanceRecovery.cpp` | Physical Balance Recovery (contact impulse -> decaying body velocity chased by feet, capture-point vs support-polygon state machine: `Balanced`, `Recovering`, `DelayedTrip`, `LostSupport`) | `https://blueprintbin.com/physical-balance-recovery` |
| `Native/FallBracing.h`, `Native/FallBracing.cpp` | Protective Fall Bracing (per-arm world-space target solver, velocity-motor arm drives toward floor or wall, wrist-proximity braking force along surface normal, open-hand flatten blend) | `https://blueprintbin.com/protective-fall-bracing` |

## Clean-Room Verification

All algorithms, data structures, state machines, tuning defaults, Editor UI layouts, stylesheets, SVG artwork, and unit tests in `Packages/active-ragdoll/` were authored from scratch from biomechanical and game-engineering specifications using Lucia Engine's native C++20 math and UI types.
