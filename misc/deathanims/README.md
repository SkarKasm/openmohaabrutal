# Death animations, measured for the ragdolls

`rd_deathanims [tiki] [extra]` (cgame console, needs the model loaded, e.g. after `actor human/german_wehrmact_soldier`)
samples every death animation of a soldier's model ten times a second and prints `DEATHANIM` lines:
hips and head positions, how far the trunk leans and which way, knees, hips, elbows, hands and feet.

`python3 analyse.py qconsole.log death_animations.json` sums each animation up: how long it runs,
when his head drops below 60% of his standing hip height, when he has settled, which way he ends up
lying, how far his hips travel, and whether it starts from standing. `code/cgame/cg_deathanims.h` is
made from that summary.

Only numbers measured from the animations are kept here, not the animations themselves.
