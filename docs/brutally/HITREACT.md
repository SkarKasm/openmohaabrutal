# HitReact on living soldiers (Brutally MoHAA)

Ported from Brutally RealRTCW VR: shot soldiers who survive stagger under the bullets, and
soldiers blown off their feet lie there a few seconds and then get up. The server keeps the AI
still; the client's active ragdolls (HitReact on Jolt) draw the body.

## Server (`code/fgame/g_hitreact.cpp`)

- A non-lethal hit from an enemy stuns an actor for 1.1 to 1.6 s (each hit extends it, 5 s at
  most). A non-lethal blast (grenade, explosion, rocket, landmine) knocks him down for 2.2 to
  3.7 s, then he gets up over 3.4 s.
- While stunned, down or getting up he is held in the pain think state
  (`ACTOR_STATE_PAIN_HITREACT` in `actor_pain.cpp`): no fighting, no walking. Down, he plays
  his crouch animation so his hit boxes drop.
- Only actors with pain on and the stock pain think react. Animals, scripted actors with
  pain off or `nolongpain`, and actors with another pain think are left alone.
- State lives in a table in `g_hitreact.cpp`, not in the actor, so savegames are unchanged.
- Cvars: `g_hitreact` 0 off, 1 stun only, 2 stun and knockdown (default 2, archived);
  `g_hitreact_debug 1` prints each change.

## Network

- Server to client: two spare bits of the 16-bit network `eFlags`, set on actors only:
  `EF_HR_STUNNED` (0x4000) and `EF_HR_DOWNED` (0x8000). Stock clients receive and ignore them,
  so the protocol stays compatible with stock clients and servers.
- Client to server: `hrfell <ent>`, `hrdownpos <ent> <x> <y>`, `hrstagger <ent>`,
  `hrgetupyaw <ent> <yaw>`, the same as RealRTCW-VR's `vrfell`, `vrdownpos`, `vrstagger`,
  `vrgetupyaw`. Honoured in single player only; in multiplayer the server's timers alone decide.

## Client (`code/cgame/cg_hitreact.c`, `code/cgame/cg_ragdoll.cpp`)

`CG_HitReact_State(cent)` reads the two bits. The ragdoll code drives the living bodies:

- Stunned or downed and not yet a ragdoll: `CG_Ragdoll_Apply` builds a HitReact body from his
  pose (`RD_Build`, living), takes the bullet kept by `CG_Ragdoll_Hit` a moment earlier
  (braced: velocity x 0.25; with no bullet heard of, a jolt in the chest from the player's
  side), then `HR_Stun` or `HR_KnockDown`.
- Every frame `CG_Ragdoll_Think` calls `HR_Living(stunned, downed)`. When it says he's himself
  again the body is freed and his animation takes over. Killed meanwhile: `HR_Killed`, the
  same body dies (no pop).
- Coming to on his feet (450 ms) and the end of the get-up (the last 26% of 3.2 s) are eased
  into the animation the server plays (`RD_DrawLiving`).
- HitReact's events go to the server through `CG_HitReact_HostEvent` (`hrfell`, `hrdownpos`,
  `hrstagger`, `hrgetupyaw`).
- Later bullets into a living body: `HR_BodyShot` (x 0.25) and `HR_Rehit`.
- Cvar `cg_ragdollLiving` (1): 0 leaves the living to their animations. Needs `cg_ragdolls`
  and `cg_ragdollActive`, and counts against `cg_ragdollMaxActive`.

Bullet hits reach `CG_Ragdoll_Hit` from the gore branch's `CGM_BRUTAL_GORE_HIT` message once
the two are merged; until then a stun starts with the chest jolt.

## Checks

`misc/brutally/hitreact_living_test.c` runs HitReact against the server's timings (no game
data needed). Dec 22: a single shot, a burst, a blast and hard shoves all come to, and the
server lets the AI go 0.1 to 0.2 s after the body is back in its animation.

## Not ported yet

- Tight hit boxes on a downed body (RealRTCW-VR's `vrcaps` capsules): his server hit boxes are
  his crouch pose, not where the ragdoll lies.
- Fighting back while reeling from a chest shot, dropping the gun when shot in the arm, bleeding
  out, and the downed "grace" against stray fire.
