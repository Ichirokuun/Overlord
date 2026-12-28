# Room-scale movement

Physical movement in the room moves the native player capsule, so collision,
enemy aim, triggers and pickups stay below the headset. Basics > Room scale >
**Collision follows your body** uses the saved `vr_roomscaleMovement` boolean,
default **on**. Off keeps the previous behavior: only the thumbstick moves the
capsule. Switching during play keeps the current view.

## Behavior

- The capsule follows once the head is more than 10 cm away. Head sway and neck
  pivots stay inside that dead zone and cost no collision traces.
- Following uses native PM collision. It slides along walls, uses the CoD-family
  step heights (18 units, 10 prone) and does not change velocity, so it adds no
  bob, spread or footsteps.
- On the ground it requires walkable support within one step. Leaning over a
  ledge does not drop the player; use the thumbstick to walk off.
- Distance the capsule cannot follow remains as lean, up to 70 cm. A head-sized
  sweep against world solids and glass keeps the view out of walls by shifting
  the shared tracking origin. Player clip is ignored for the head because it
  often extends above low cover. Stepping back responds immediately.
- Authored, vehicle, mounted and fixed-optic cameras do not follow. Gameplay
  resumes with the view above the capsule. Mantles, ladders and death keep their
  native movement.

## Ownership

| Component | Responsibility |
| --- | --- |
| `roomscale_origin.hpp` | Turn pivot and the resulting world-space head offset |
| `roomscale_body.hpp` | Per-command head targets and the displacement consumed by the capsule |
| `gameplay/roomscale_movement_policy.hpp` | Portable sweep, step, ledge and lean policy |
| `gameplay/roomscale_movement.cpp` | Player admission, native traces and origin write |
| `movement.cpp` | Calls following once after the outer `PM_WalkMove` / `PM_AirMove` |

Command construction records an absolute head target for each command time.
Prediction and the server each resolve the capsule against that target, then
record the consumed displacement for that time. The camera, hands and equipment
subtract the value for the rendered `commandTime`. Targets are absolute because
prediction replays commands: applying a per-frame delta would walk repeatedly.
Commands which move without following carry the previous value forward. Load,
recenter and camera ownership changes start a new epoch and reject older results.

## Diagnostics and acceptance

`vr_roomscale_status` reports client/server moves, blocked sweeps, refused
ledges, restrained leans and the remaining head-to-capsule offset. `vr_status`
includes the same offsets.

Offline regressions in `tests/vr/roomscale_body_tests.hpp` use box collision and
cover the policy, replayed prediction with a delayed server, turning, recenter,
rollback, switching the option off and leaving an authored camera. They do not
establish native runtime behavior. Headset acceptance still needs: walking,
strafing and turning without view jitter; doorways and corners; leaning over
cover; stairs and ledges; jumping while stepping; prone; ladder entry and exit;
moving platforms; checkpoint load; and leaving vehicles and turrets.
