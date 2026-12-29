# Input across stalled frames

Loading a new area can stop the game or its input for longer than 150 ms. Motion
history, velocities and contact are then stale and are discarded, as before
(`continuity_generation`). What the player physically holds is not:

- A button held before and after the gap stays held. A release during the gap is
  counted once. A press which began during the gap starts a new generation.
- Walking stops while input is old and continues with the next fresh sample. The
  gap itself never turns the view.
- A hand on an underbarrel module keeps its grip if the same physical press is
  still down when input returns (`survives_stall`, `can_retain_module_grip`).

`retention_generation` changes when focus, tracking, the reference pose or gameplay
is lost, but not with elapsed time. Those cases still need a centred stick and a new
grip. Firing needs a new trigger pull after a stall. Vehicles keep their own rules.
