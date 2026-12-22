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

## Client (`code/cgame/cg_hitreact.c`)

`CG_HitReact_State(cent)` reads the two bits. `CG_HitReact_HostEvent(entnum, event, args)`
turns HitReact's events into the commands above. The ragdoll code (branch `port/ragdolls`)
drives the bodies, as RealRTCW-VR's `CG_Ragdoll_Apply` does:

```c
int st = CG_HitReact_State(cent);
qboolean downed = st == CG_HR_DOWNED, hit = st == CG_HR_STUNNED;
// first hit on a living body: HR_BodySetSkeleton, HR_BodyBuild, HR_BodyShot (bullet speed x 0.25),
// then HR_KnockDown(&hb) if downed, else HR_Stun(&hb); later hits HR_Rehit
if (HR_Living(&hb, hit, downed)) { /* he's himself again: back to his animation, HR_BodyFree */ }
// hrHost_t.event = a callback that calls CG_HitReact_HostEvent(entityNum, event, args)
```

The living hit itself (point and direction of each bullet) comes from the new bullet-hit
message planned for the ragdoll and gore work.

## Not ported yet

- Tight hit boxes on a downed body (RealRTCW-VR's `vrcaps` capsules): his server hit boxes are
  his crouch pose, not where the ragdoll lies.
- Fighting back while reeling from a chest shot, dropping the gun when shot in the arm, bleeding
  out, and the downed "grace" against stray fire.
