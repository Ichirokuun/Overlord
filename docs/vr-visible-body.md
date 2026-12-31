# Visible body and first-person shadows

The game has no player body in normal play: only arms are drawn, and they never
cast a shadow. Two saved booleans, both default **on**, change that in VR:

- `vr_visibleBody`: torso and legs below the headset, with a shadow.
- `vr_firstPersonShadows`: the tracked hands and held weapons cast shadows.

They are in the launcher under Basics > Your body and apply without a restart.

## Model

No asset is shipped. `player_body.cpp` picks a model the level has already loaded:
a first-person `viewbody_*`, or a friendly `body_*`. Models matching the player's
current hand model (outfit) come first. Injured, enemy and civilian models are
excluded. If no loaded model has a usable standing skeleton, the body stays hidden.

Mods are followed without configuration:

- A mod which replaces a native model under its own name is used as is.
- A mod which gives the player new hands is matched by name. For
  `h2_gfl_ump9_viewhands` the choice is `h2_gfl_ump9_viewbody`, then
  `h2_gfl_ump9_body`, then a body naming the same character, such as
  `h2_gfl_ump9_body_winter`, and only then a native model.

The choice is repeated when a script changes the hands. Leg, hip and shoulder
measurements come from the selected skeleton. It needs the native joint names.
Squad models hang the arms from the spine. First-person bodies hang them from
`tag_view`/`tag_torso`, beside the pelvis; that branch is carried by the chest.

`vr_body_status` prints the selected model, every suitable name, why better matches
were rejected and the current state. It also saves this, with the skeletons of the
rejected models, to `minidumps/overlord-body.txt`. `vr_bodyModel` forces a loaded model by name until the game closes.

## Pose

`player_body_pose.hpp` is engine-independent and needs no animation asset:

- The shoulders hang from the shared body estimate, `vr_bodyBackOffset` metres
  behind the eyes (default 0.12), so looking around does not swing the torso.
- Head height above the capsule floor selects standing, crouched or prone. Stick
  stances and physical ducking use the same path.
- Feet stay planted in the world. They step at speed-dependent stride and cadence,
  or when leaning or turning moves the body away from them. Legs use two-bone IK.
- The tracked hands draw the arms, sleeves included. The body's upper arm lies along
  the drawn one, so there is no gap at the shoulder, and ends in a cuff just inside
  the drawn sleeve, so two sleeves never show through each other. The rest of the arm
  is not drawn. If no arm is drawn, the body's whole arm is folded inside the chest.
  `vr_body_status` shows the joined arms as `arms=` (1 left, 2 right, 3 both).

`sleeve_trim.hpp` measures where the hand model's sleeve goes all the way round and
ends the body's there. `prepare_trimmed_body` creates reduced triangle lists for every
level of detail and moves the corners at the cut onto the cuff; the game's own data is
not changed. `player_body_sleeves` in `vr_body_status` reports the result. Gloves which
cannot be trimmed are still folded into the chest (`complete=false`). If a sleeve cannot
be trimmed, the upper arm is drawn back into the torso instead (`drawn_back=true`).

The result goes through `scene_models::skeletal_model` as an ordinary world object.

The body is hidden while a script, turret, vehicle, ladder, climb, death or remote
camera owns the player, when weapons are disabled, and when tracking is stale.

## Shadow of the head

`player_head.cpp` submits the head and its hair with the body. They cast sun and lamp
shadows and are removed from the eyes. `shadow_head.hpp` is the same file as in MWR-VR.
For a mod's hands the order is:

1. The character's own model: `h2_gfl_m4_sopmod_ii_viewhands` selects
   `h2_gfl_m4_sopmod_ii_head`.
2. Another character of the same mod, because some have no head model (`h2_gfl_ump9`,
   `h2_gfl_ump45`, `h2_gfl_st_ar15`). `m4a1` comes first, then heads with separate hair.
3. A soldier, only when the mod has no usable head. Native hands use a friendly soldier.

`..._hair` with the same name is a second object. Bones move with the nearest
`j_spine4`, `j_neck` or `j_head` above them; the skull sits below the headset and turns
with it within a neck's range.

`vr_shadowHead <model>` uses another loaded model until the game closes, for example
`h2_gfl_hk416_head`; `none` removes the head, `""` returns to automatic selection.

### Hiding it from the eyes

Native preparation (`0x140723380`) sets one visibility byte per scene object and view.
Clearing the eyes' byte afterwards hides an object there and keeps its shadow. MWR's
tables are known: 512 records of `0xb0` bytes with the object pointer at `+0x98`,
followed by the eyes' 512 bytes. H2 is expected to match but this is not established
from its binary. `scene_dobj_visibility.hpp` therefore reads candidate addresses from
the preparation code and `R_AddDObjToScene`, and accepts one only after the visible
body's own pointer was found there and marked visible. Until then no head is submitted.

`vr_body_status` shows `shadow_only_objects table=confirmed` when this worked. Otherwise
the native code saved in `minidumps/overlord-body.txt` shows what differs.

## Shadow mask

Native shadow views reject `0x01000040`: bit 24 marks first-person models and bit 6
objects which must not cast (see [body equipment](vr-body-equipment.md)). The adapter
finds that constant at the reviewed initializer `0x140727CB2` and clears bit 24 while
VR and the option are active. Dependent sites are changed only if they contain the
same constant. If the initializer does not match, nothing is patched and
`vr_body_status` reports `mask_sites=0...`. Holstered equipment keeps bit 6.

## Lamp shadows

Sun shadows accept any scene object. A lamp's shadow map draws only objects linked to
it in `GfxWorld::primaryLightEntityShadowVis`, one bit per object and lamp. The game
links its own entities there; `lamp_shadow` does the same for the body, hands and held
weapons, for lamps in range. The table's order is inferred from older games on this engine
and its size from public H2 asset tools; the body's lamp shadow in the game confirms it.

Links alone did not give the hands and held weapons a lamp shadow. While hand shadows
are on, they are therefore submitted as world objects 4012 (left or both empty) and
4013 (right), without the first-person flags. The exact native check which stopped them
is not identified. `vr_handShadowRoute` compares routes without a restart and is not
saved: `2` (default) keeps the first-person submission, `1` uses `R_AddDObjToScene`,
`0` is the native object without shadows. On route `1`, equipment held in a hand
(knife, grenades, claymore) disappears.

`vr_body_status` reports the route and reached lamps. It saves the shadow materials of
the hands and weapons and the native scene/shadow code to `minidumps/overlord-body.txt`.

## Limits

- Only lamps placed in the level are covered. Effect lights use another path.

- The shadow has no head until the scene table is confirmed (see above).
- Feet use the capsule floor, not the ground under each foot, so they can float or
  sink on stairs and slopes.
- Legs have no collision and can enter walls when standing close to them.

## Sun shadows and the second eye

The second eye reuses the first eye's sun shadow map instead of drawing it again
(`engine_stereo_sun_shadow`). The body, hands and held weapons are ordinary entries
in the caster lists, so they are already in the shared map. Before reusing it, the
renderer compares both eyes' caster lists, light views and targets, and checks that
nothing else wrote to the map; any difference draws the second eye's shadow natively.
A caster that exists for one eye only therefore costs time, not a missing shadow.

`vr_body_status` reports `sun_shadow_reuse`: `reused` counts second-eye passes saved,
`lists_differ` those refused because the eyes had different casters. If a shadow
looks different in each eye, `vr_sunShadowReuse 0` turns the reuse off for the session.

## Validation

`player_body_tests.hpp` covers binding, all stances, continuity between them, foot
planting at four speeds and three directions, turning, teleport, jumping, invalid
input, model choice and mask lookup. `shadow_head_tests.hpp` and
`shadow_only_tests.hpp` cover the head's choice, skeletons and pose, and the table
lookup with synthetic code. The table's layout in H2 needs the game.

Seen in the game: the body, including one from a character mod, and its lamp shadow.
Hands and held weapons cast shadows there too; held equipment stays visible on route 2.
Check in the headset: which levels find a model; torso position when looking down,
including chest equipment; a head and hair in the shadow and nothing of them in view; walking, strafing, sprinting, stairs, crouch and prone;
shadows from sun and lamps with no flicker on hands or weapons; vehicles, ladders,
breaches, checkpoint loads and level changes.
