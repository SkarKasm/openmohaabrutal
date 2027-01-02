# Brutal gore on OpenMoHAA (voxel gore and blood runs)

Ported from Brutally RealRTCW VR. Flatscreen, single player.

## What it does

- A bullet into a soldier carves a hole through his body: a tube along the shot, out the
  back if the round has the energy. The skin is cut away there and the wound walls (flesh,
  darker muscle deeper in, bone where it hits a bone rod) are drawn inside it. Wounds stay
  put on the body however he moves afterwards.
- Each wound starts blood runs that walk down his skin the way gravity pulls, and drip off
  where they end up hanging. Drops leave marks where they land. Exit wounds spray drops.
- Parts shot clean off come off, alive or dead, and fall, bounce and lie where they land.
- Someone killed by a blast (a grenade, a bazooka) close to it loses an arm or a leg, or two,
  cut through the body itself as Brutally RealRTCW VR does.
- Corpses take shots: the server sends each bullet's path (`CGM_BRUTAL_GORE_PATH`) and the
  client finds where it passes through a ragdoll's limbs.
- Fresh wounds pump with the heartbeat for five seconds (the neck, head, thighs and exit wounds
  jet), then seep; wounds made after death only seep.

## Credits and permissions

- Blood runs: the design and every number are KUPOkinz's, from the Dynamic Blood System of
  TTWVR (Tale of Two Wastelands VR), used in Brutally RealRTCW VR with permission.
  **Credit KUPOkinz in anything that uses this**: the permission covers all of this author's mods on
  that condition.
- No game art is shipped. `misc/brutalgore/make_brutalgore_pk3.py` builds `zz_brutalgore.pk3`
  (three shaders and one blood drop texture it draws itself). Put it in the game's `main`
  folder.
- The gore skeleton (Brutally RealRTCW VR's `models/vr_gore/skeleton.obj`, from "Lowpoly
  Skeleton" by 606tom, Extended Use License) is used when a pk3 holds it: every bone fitted
  between the Biped joints by name, the skull and jaw fitted into the head. Its file isn't in
  this repository; check its licence covers this game before a release. Without it the bones
  are rods along the skeleton and the skull a shell under the scalp. `cg_goreSkeleton 0` turns
  it off (latched).

## How it fits together

| Part | Where |
|------|-------|
| Voxels, carving, wound surface, pieces (unchanged) | `code/cgame/gore/gorecore.cpp` |
| Blood runs (unchanged) | `code/cgame/gore/bloodruns.cpp` |
| Bodies, shots, skin holes, flesh, runs (plus `Gore_SetUnits`, `Gore_LoadMesh`) | `code/cgame/cg_gore.cpp` |
| MoHAA glue: SKD loading, entities, hits, drawing, drops, pieces | `code/cgame/cg_brutalgore.cpp` |
| What the renderer draws | `code/qcommon/gore_draw.h` |
| Renderer hooks (holes, wound walls, a pose override for pieces) | `code/renderergl1/tr_model.cpp` `R_Gore_*`, `RB_SkelMesh`, `R_AddSkelSurfaces` |
| `refEntity_t.goreDraw`, `goreMode`, `goreBones` | `code/renderercommon/tr_types.h` |
| cgame imports `Gore_GetSkel`, `Gore_GetLocalChannel`, `Gore_GetPose` | `code/cgame/cg_public.h`, `code/client/cl_cgame.cpp` |
| The hit message `CGM_BRUTAL_GORE_HIT` (single player only) | `code/fgame/bg_public.h`, `code/fgame/weaputils.cpp`, `code/cgame/cg_parsemsg.cpp` |
| Test (no game) | `code/tests/test_gore_mesh.cpp`, `ctest -R gore` |

A character's voxel body is made from all the SKD meshes in its TIKI (surfaces numbered in
the order the renderer draws them), posed as the first frame of its first animation. Bones
of the first mesh are the TIKI's own; the others' go through their channels, as the renderer
does. A gored body is drawn in full detail (no LOD collapse), since its holes were worked out
on every vertex.

## Cvars

| Cvar | Default | |
|------|---------|--|
| `cg_gore` | 1 | 0 turns it all off |
| `cg_goreMetres` | 0.01 | a model unit in metres (MoHAA's characters are modelled in centimetres); changing it makes the bodies again |
| `cg_goreVoxel` | 0.4 | voxel size in inches (0.3 to 2) |
| `cg_goreBloodRuns` | 1 | blood running down bodies |
| `cg_goreSever` | 1 | parts shot off dead bodies fall off |
| `cg_goreBlastLimbs` | 1 | a blast close enough also takes limbs off, beside the wounds it tears (0: wounds only) |
| `cg_gorePlayer` | 1 | the player's own body (seen looking down) is wounded as the enemies are, and whole again at full health |
| `cg_bloodSpray` | 1 | the burst of blood out of whoever is hit, in place of the game's grey dust: how much (0 none, up to 3) |
| `cg_goreDebug` | 0 | prints what each shot did |

`goretest [n]` shoots n rifle rounds from your eye into the character you're looking at.

## Not ported yet

- Wall runs and pools of blood (Brutally RealRTCW VR's `cg_vrblood.c`): drops only leave marks.
- Blood decals soaking round the holes on the skin (`R_VRX_Decals`), knife cuts.
- Multiplayer: the hit message is only sent in single player (stock clients don't know it).

## Not checked

Built and the gore test passes on Linux. It has not been run in the game: the SKD loading,
the pose read, the renderer hooks and the unit factor are untested against real MoHAA models.
Soldiers with surfaces hidden per entity (alternative gear) have those surfaces in their
voxel body too.

## Round two (gear, calibres, blasts, limbs, the player's body)

- **Gear is not flesh.** Meshes under `models/gear`, `equipment`, `items` or `weapons` (helmets, packs, pouches) get no voxels and no holes, and go with the bone they hang on.
- **Skeleton size.** The proportion check compared inches with centimetres and left most limbs out; it now compares metres, and limb bones are drawn a little over life size.
- **Calibres.** The byte after a hit's damage, and after a path's, is `BG_CALIBRE_*`. Pistol and SMG rounds and shot stop at the first bone and stay in, except through a hand or a head with no helmet.
- **Limbs.** Arms, legs and the neck are cut into slices; hits add up per slice (`Gore_WeakLimbs`), and the limb comes off once he is dead.
- **Blasts.** The server sends `CGM_BRUTAL_GORE_BLAST` (62) from `RadiusDamage` in single player: the blast, then each one it hurt. `Gore_Blast` tears the side facing it, worst on the nearest limb, never bone, and adds splinter wounds; the nearest limb comes off a man it killed; his ragdoll is thrown.
- **Threads.** Voxel bodies and wounds are worked out on worker threads (`cg_goreThread 0`: in the frame).
- **The player's body.** `cg_playerbody.cpp`: `cg_playerBody 0` turns it off, `cg_playerBodyBehind` (15) is how far behind the eyes its neck is kept.

The server and client messages changed: both sides must be this version.
- **The skeleton is drawn as the model it is.** The voxels only say what stops a round. `skeleton.obj` is fitted to each man, bent along his own bones, whole inside him; a limb that comes off takes its bones with it. The skull keeps its proportions and is turned the way he faces.
- **Organs** (`cg_goreOrgans`, needs the skeleton): lungs, heart, liver, stomach, spleen, kidneys, both intestines and the brain, from `models/brutalgore/organs.obj` in `zz_brutalgore.pk3` (made by `misc/brutalgore/organs/make_organs.py`; credits in its `SOURCES.txt`). They go in as the skeleton does. A blast lays them bare; a round leaves a hole in them.
- `cg_goreSkullOpens` (1): a round that goes through a skull leaves a hole in it, with the brain behind. 0: the skull is always whole.
- **Movers.** Lifts, doors and the collision models trucks drive about with are in the ragdolls' physics (`cg_physworld.cpp`, `PW_Movers`): bodies lie on them and go with them. A truck that is only a model, with no brush model to collide with, still has nothing to lie on.
- **In nobody's way.** A dying man's game body stops being solid as he dies, not when the stock death animation ends, and the client no longer takes a box only bullets hit (a soldier lying down) for one that stops the player.
- **Head shots kill** (`g_headshotKills` 1; single player, the other side only, not those the level keeps alive). The server scores the head and the helmet; the client also tells it when a round went through the head as drawn (`hrhead`), which on a reeling man isn't where the server's copy of him has it.
- **Organs decide the wound** (`g_organDamage` 1; 0 turns it all off; single player, the other side only). The round's path through the voxel body as drawn is checked against the organs in it (organs.obj) and the neck; the client tells the server what it went through (`hrorgan`) and the server decides (g_hitreact.cpp `HR_OrganShot`):
  - brain, or the spine in the neck: dead at once;
  - heart: a moment of shock, the weapon dropped, dead in `g_organHeartMin` to `g_organHeartMax` seconds (0.5 to 1.5);
  - an artery in the neck (the spine missed): the weapon dropped, he locks up, head thrown back, twitches, then folds, legs first, and goes limp; it pumps out of his neck with each beat, and he dies within `g_organNeckTime` (20) seconds;
  - both lungs: down for good, the weapon dropped, fighting for air, trying to get up and failing; dead within `g_organLungsTime` (45);
  - the liver: down for good, the weapon dropped, bleeding out within `g_organLiverTime` (75);
  - one lung: fights on, coughing blood, his aim times `g_organLungAim` (0.5) and his pace times `g_organLungSpeed` (0.75), worse as he tires over `g_organLungTire` (60) seconds.
  A man down for good is counted dead by the game at once (`g_organKillDowned` 1; 0 leaves him alive till his wound kills him): the mission's scripts, kill count and death triggers go on as for any kill, while his body goes on bleeding, gasping and trying to rise till the wound's time is up. He sounds hurt, in the game's own German voices (`cg_organVoices` 1): drawn-out groans and now and then a frightened shout for the liver, short gasps for both lungs, a cry as the neck locks him up and then choked gasps, weaker and further apart, and a last dying sound at the end.
- **Pistol or rifle round, kidneys, spleen, gut** (on the organ outcomes above; `g_organRifleBleed` 0.5, `g_organAdrenalineMin`/`Max` 3 and 8, `g_organKidneyTime` 45). A rifle or machine gun round counts as a rifle round, a pistol, SMG or shotgun pellet as a pistol round. The liver or spleen: a rifle round puts him down at once and he bleeds out in half the time; a pistol round lets him fight on 3 to 8 seconds before he goes down. A kidney: the shock buckles his legs; a rifle round puts him down for good, dead within 15 to 45 s; a pistol round knocks him down, then he fights on hurt, slower and worse, and lives. One lung from a rifle round tires him twice as fast. The gut doubles him over, then he fights on slower.
- **Hands** (`g_handDisarm` 1, `g_surrender` 1, `cg_handMirror` 1, `cg_surrenderPose` 1). A round through one hand: he drops his weapon and fights on with his pistol (Walther P38, Beretta for the Italians, Colt for Americans); his right hand gone, the client draws his whole animation mirrored so the pistol's in his left. Both hands: he gives up. The game counts him dead at once (scripts, kill counts, death triggers) and a man just like him stands in his place, out of the fight (no AI, nobody's target), hands up in the game's one surrender animation (the scientist's, put onto the soldier's own skeleton). Killing him once the grace time (`cg_warCrimeGrace`) has passed since he gave up is a war crime. A few seconds later he makes a run for it (`g_surrenderFlee` 1, `G_HitReact_Captive`), when the player isn't aiming at him or after six more: away from him, in the panic run the game has for grenades. Cornered or far off he puts his hands up again; out of sight for four seconds he's gone. Shooting him as he runs is no war crime.
- **The neck makes no voice.** A man shot through the neck says nothing, no German pain or death line from the stock scripts (`G_HitReact_Mute`): only wet gurgles from his throat (`sound/brutalgore/neck_gurgle1-2.wav`, made from CC0 sounds, misc/brutalgore/sounds/SOURCES.txt), weaker and further apart as he bleeds out. The other wounds keep the game's own German voices.
- **One cry at a time.** A man has one voice, and a new cry cuts off the last: a pain cry is let finish for 1.5 s whoever asks for another, our code or the stock pain script (`G_HitReact_CriesAlready`); a dying cry always comes through. His groans of an organ wound wait till the cry for the shot is over (`RD_FirstSound`).
- **Prone** (`g_prone` 1, Z; `g_proneSpeed` 0.3). The prone key lays him on his belly and takes him back up; jump stands him up, crouch takes him to a crouch, and he gets up only where there's room. Lying down he's 20 units high with his eyes at 16, crawls at 0.3 of his pace and can't jump. The scripts are told he is "crouching" (`getposition`): Omaha's guns hit whoever isn't. The player models have no prone animations, so his body, first person and third, takes the soldiers' (rifle_prone_*), crawling the way he moves; models/brutalgore/prone_donor.tik names those stock animations so they're there on every map.
- **War crimes** (`cg_warCrimes` 1, 0 off): a round of the player's into an enemy who is dead, or down and dying, counts once for each body, and not before `cg_warCrimeGrace` seconds (2) since he went down, so the rest of the burst that dropped him isn't one. A red line comes up like a new objective with the mission's count, and the mission's end screen has a War Crimes row under the kills (`ui_WarCrimes`; the count starts again on a mission's first level).
- **Blasts throw bodies less high** (`cg_ragdollBlastThrow` 0.4 of the old throw, 1 as before), and away along the ground more than up: a grenade at his feet no longer sends him straight up.
- **What the dead drop is loose** (`cg_itemPhysics` 1, `cg_physitem.cpp`): weapons, items and helmets are rigid boxes in the ragdolls' physics, marked by the server with `EF_LOOSE_ITEM`. The client tells the server where they lie (`hritem`), so they are picked up there.

## Files read ahead (`fs_readAhead`, 1)

The game reads a sound, model or texture the first time it is needed, in the middle of a frame. On a
hard disk that wait is 5 to 200 ms, felt as a stutter at the first few kills. A background thread now
reads the pk3s and loose sounds through once at start, and again after each map loads, so they are in
memory by then (`FS_ReadAhead`, qcommon/files.cpp). `cg_goreSlowLog` notes frames over 25 ms, with the
files opened, the time spent waiting for them and the slowest.

## Guts

- A dead man whose belly is torn open loses up to three loops of gut out of it (`cg_brutalguts.cpp`), and the organs behind
  the hole push out through it. Behind the ribs nothing comes out until ribs are gone. `cg_goreGuts 0` turns it off.
- A blast that kills from close by breaks ribs away where it caught his chest, never the backbone: `cg_goreBlastRibs 0`
  turns that off. Other bones still hold against blasts.
- It needs the organs (`cg_goreOrgans`), so there is none of it where they are off (Quest).

## Aiming, leaning and keys (flat screen, single player)

- **Aiming down the sights.** Hold the secondary attack button (right mouse). `cg_ads.cpp` moves the arms and the gun until the
  gun's rear and front sight line up with the eye: the game has no animations for it, so the sights of 22 guns were measured on
  their meshes (`adsGuns`). The view narrows (`cg_adsZoom`, 0.25), the crosshair goes, shots spread to 35% (a shotgun's pellets
  80%) and he walks at 60% (`Player::UpdateAds`). Reloading and changing guns bring it down. Guns with a scope keep the scope.
  `g_ads 0` turns it off. Nothing sways the gun while it is up, and firing kicks it a tenth of what it does at the hip
  (`cg_adsRecoil` 0.1).
- **No bashing.** That button used to bash with the pistols (and in the expansions with most guns). `g_gunbash 1` brings it back.
  Grenades still use it for the short throw.
- **Leaning**, as multiplayer has it, on the move too. `g_lean 0` turns it off.
- **Keys.** F uses, Q and E lean, X holsters (`brutal_keys` in `cl_keys.cpp`): set after `default.cfg`, and once over an existing
  config, only where the keys still have the game's defaults. Z and C still lean.
- **Arms while staggering:** a man shot on his feet no longer holds one arm stiff out to the side, wobbling, while the other is on his wound. His free arm comes in over his belly or hangs, and it's thrown out only to catch himself when he's really going over. `cg_ragdollArmCalm 0` brings back the old arms.

### With Warchest Restored (1.2.0)

Both can be installed together for Allied Assault and Spearhead: none of its files take the place of ours, the
guns keep their names and models, and all its new pouches, caps and belts are known as gear, not flesh. Leave out
`Restoration_AA_Pak2-Bash.pk3`: that button aims the sights here. Its two sets of keys in the controls menu keep
lean, use and prone on our keys, and prone has a line of its own in the menu. A co-op pack that sorts after it
(`zzzzzz_co-op_hzm_mod_mohaa.pk3`) hides nearly all of its Breakthrough part.

## The sniper kill cam (flat screen, single player)

- A kill with a scoped rifle from at least `cg_xrayMinDist` (250) units stops the clock (`com_killCam`, common.c) and is
  shown in cuts (`cg_xray.cpp`): the player from in front of his rifle as it fires, the bullet from its side, from behind it, then
  from beside the man as it comes in. He is seen through, and it goes through his skeleton and organs, boring its hole (`Gore_XRay`),
  while the camera goes round from where it went in to where it came out. Then the wound is cut as any other and he falls in slow
  motion. Use or jump skips it (not fire: he shoots on). With no room in front of the rifle the first shot is left out.
- One bullet, several kills (up to `XR_MEN`, 4): a scoped round that kills goes on into whoever is behind (`bKilledScoped`, `BulletAttack`),
  and the kill cam follows it out of each into the next. All the hits of a shot come in one message, before its first frame (`XR_Another`).
- Blasts (`cg_blastCam`: 1 drums and rockets, 2 grenades too, 0 none; `CG_XRay_Blast`, `XB_*`): the game goes on at 0.12-0.5 of its speed;
  the whole of it, then close by up to two of the dead, then back. The server marks the kills (`BG_BLAST_CAM`, `BrutalGore_BlastCam`):
  the player's rockets, and drums he shot within 2.5 s or that another blast of his set off. The physics takes shorter steps meanwhile
  (`CG_XRay_Rate`).
- A rocket that hits a man itself (`BG_BLAST_DIRECT`, `CG_XRay_Rocket`) is shown on its way first, with the sniper's shots up to `XR_NEAR`:
  the clock stands still, the real rocket and its smoke are hidden, and the blast's messages wait (`CG_BrutalGore_BlastsHeld`) till it arrives.
- Where a round hit (`sv_bodyParts`, `qcommon/cm_bodypart.h`): the enemy's parts as capsules of his real size, the first one the round comes to. The
  stock balls, tried in a fixed order, called over half the hits in the upper arm the chest and the top of the chest the neck or the head.
  One into an arm or a leg that goes on into the skull or the spine in the neck counts as there (`BP_Behind`): he dies of it.
- Arms and legs (`g_limbShots`, `G_HitReact_Limb`): the player's first round into each doesn't kill. A rifle's in the arm disarms him as a hand
  shot does (both arms: he gives up), in the leg it drops and lames him; through a scope it has the kill cam too (`BG_CALIBRE_LIVES`).
- **Testicles and bladder** are organs too (`organs.obj`, with the ducts that join them): a round through the testicles drops him for good. They are
  looked up where they are drawn (`Gore_OrgansOnPath`): between the legs, the nearest bone's cells as often as not aren't the pelvis's.
- **Dogs** have a dog's skeleton and organs, testicles too (`Gore_SetDog`, `SkelDog`; `models/brutalgore/dog.obj`, made by
  `misc/brutalgore/dog/make_dog.py` from a CC0 model, fitted to the game's German shepherd as he stands idle). A model with a
  `Bip01 Tail` is a dog; his lower jaw is a piece of its own (`jaw`) on `helper jawbone`, and opens with his mouth; without the file it gets plain rods, never a man's bones.
- Seen through, his skin is torn as his bones are (`Gore_XRay`, `XRaySkin`): dented and holed where the round goes in, bulged and burst outward where it comes out, the flesh torn open along its way between. The skin round the holes is drawn by itself (`glass`); the voxel wound is only cut when the camera leaves him.
- The clock stops before the rifle's fire animation has been seen, so its sound is played by the kill cam (`CG_EntitySoundCommands`),
  and what that animation does is left out when the clock goes on (`CG_XRay_Mutes`).
- The player's model and rifle in the first shot: `PB_Stand`, cg_playerbody.cpp.
- A skull breaks in it (`Gore_XRay`, `Shard`): driven in a little where the round goes in, burst outward in shards where it comes out; one that only clips it, or passes within 4 cm of the bone, tears a furrow.
- Which kills (`cg_xrayBest` 1): headshots, testicle shots, double kills, 75 m and over (`XR_LONGSHOT`), the last of a fight (three kills or more,
  nobody left who is after the player: `G_HitReact_LastOfFight`), and `cg_xrayRest` (0.25) of the others. `cg_xrayBest` 0: all of them.
  `cg_xrayChance` thins out whatever is left, blasts too.
- The server marks the shot (`BG_CALIBRE_XRAY`, `BrutalGore_XRay` in weaputils.cpp); the caption names the organ on the bullet's path.
- The bullet is the lead of the game's own Springfield round, read from the player's files when it is first needed and rounded off.
  None of it is in this repository; without the model a plain round takes its place. Its copper
  is made by `make_brutalgore_pk3.py`.
- In a shader, `rgbGen const r g b` takes no brackets: with them the renderer drops the whole shader.
- `cg_xrayKill 0` turns it off, `cg_xrayChance` (0 to 1) is how many kills have it, `cg_xraySpeed` how fast it goes.
- **The organs lie inside the ribs.** They came from other models than the skeleton, and some stuck out between the ribs. As they are
  loaded they are drawn in to what the ribs leave free (`HoldInRibs`, cg_gore.cpp).

- **Eyes** (`FindEyes`, `AddEyes`): a head model's own two eyeballs (small mirrored pieces of its mesh) are found, and the skull is fitted
  round them: its sockets go where the eyes are, its crown under the scalp, its jaw to the chin (`SkelHead`). They are organs (`eye_l`, `eye_r`).
- **Sounds with the clock stopped**: what an animation does on its first frame (`first` in a .tik) was done in every frame of its first
  hundredth of a second, so all through the kill cam: a dying man's cry was begun anew each time, at another pitch. Now once (cg_modelanim.c).

## Kill cams of the other guns (`CG_XRay_Kill`, `HR_KillCam`)

- Every sixth or seventh man the player shoots with a gun with no scope (`g_killCam` 1, `g_killCamKills` 6: this many or one more) is seen
  from close by as he falls, at a fifth of the speed. The game goes on: the player's aim stays where it was and he can shoot on.
  No bullet is shown. The server counts and says so (`hrcam <entity> <scene>`).
- Some men a mission has in a scene of their own always have it, with a caption (`g_sceneCam` 1; `hrScenes` in g_hitreact.cpp, by level and
  name; and whoever a `cardgame`, `cabinet` or, in m4l2, `sit` entity targets). One scene no more than once in ten seconds.

## Organs only (`g_organsOnly` 1)

- A bullet doesn't take an enemy soldier's health any more: what it went through decides. The damage is held back (`G_HitReact_ByOrgans`) till the
  client says what it carved (`hrorgan`, 0 for flesh alone, -1 for no body to carve); with no word in half a second it comes off his health.
- Every wound costs blood: a rifle's 3, a pistol's 1.5, a pellet's 0.6, a heavy gun's 10. At `g_organBleedOut` (9) he is down for good. 0: never.
- The spine in his back (`HR_ORG_BACK`) puts him down for good. Blasts, blows and falls still take health, more from one who has bled. Dogs, and
  men a script gave 5 health or less (at a card table, asleep), are as before.
- Through a scope the server can't know yet whether he dies: it says so (`BG_HIT_MAYBE`) and the client works it out (`CG_BrutalGore_XRayFatal`).
- **Through an arm into the chest** (`Gore_ShotOn`): a round is carved into the part of him it met, as that lies in the rest pose, and so never got
  from an arm to what is behind it. The next part on its way as he is posed is now carved too, and the organs of both count ("ARM + LUNG SHOT").
  Through a hand or an arm into the throat counts as the neck (`Gore_FromNeck`, "HAND + THROAT SHOT"). And his hands wait for the client's word on
  what else the round did (`wordAt`): a man shot dead or down for good through his hand doesn't surrender.
- **A cry that never ended**: a man who gave up doesn't think, so the `setsay` of a cry of pain stayed at its first moment, and the client
  played what an animation does first in every frame of its first hundredth of a second: the cry begun over and over, with another voice and
  pitch each time. He cries out with a plain sound now, and the client does an animation's first commands once (`CG_ModelAnim`).

## What is drawn is what is hit (`sv_meshHits` 1)

The stock game tests a round against two balls for each of 19 parts, up to nine units across the radius: nearly a third of its hits, for shots aimed around a man's outline, touch nothing of him. In single player the player's own rounds are tested against the model's triangles instead (`SV_MeshTrace`, `qcommon/cm_trace_lbd.cpp`), 0.4 units of a round's thickness allowed.

- Where he was seen: the client draws everybody between the last two server frames, so the server keeps the last four (`SV_DeepRemember`, after each `RunFrame`) and puts him back to the time of the player's last command (`SV_DeepShown`). A living ragdoll is hit in the ragdoll's pose.
- The hit message carries the bone and the point on it (`gi.DeepHit`), and the client puts the wound there on him as he is by then.
- Which part it was: the triangle's bone for a limb, `cm_bodypart.h` for the rest. The helmet and dogs' parts by the balls, as before.
- Everybody else's rounds still go by the balls, so the enemies' aim is as it was. `gi.DeepShooter` says whose round it is, also after it has gone through someone.

## Getting up (`cg_getUpAnim` 1)

A man knocked down gets up with the game's own animations (`RD_GetUpAnimBegin`, `cgame/cg_ragdoll.cpp`) instead of HitReact's physics: on his back `<weapon>_pain_floortoknees` and `<weapon>_pain_kneestostand`, on his front `<weapon>_pronetocrouch`. They play where he lies, turned the way he lies, blended at the joints out of the ragdoll's pose and at the end into what the server has him doing. The client says how long it takes (`hrgetupyaw`), and the server holds him that long. Shot on the way up, the physics takes him over from the pose he's drawn in (`HR_BodyFromBones`). A model without these animations gets up as physics.

## Saves and changed level scripts

A save keeps the place each level script had got to in its code. Loading one after a mod changed that script went on from
somewhere in the middle of another, and crashed. A save now has a sum of each running script's text, and is refused, with a message,
if one is different (`ScriptMaster::ArchiveScriptSums`). Older saves (version 80) still load, unchecked.


## Many wounded in sight

- A man's voxel body takes about a fifteenth of a second to make, on another thread. Nothing in a fight waits for it:
  a shot at someone whose body isn't there yet waits in the queue (`BG_ShotLater`), and men of the same meshes and
  skeleton share one (`bgModel_t.sameAs`).
- Blasts, tearing open and severing are done on another thread too, to a copy of the body (`Gore_CutBegin`); what the
  copy lost is taken off the body a frame or few later (`BG_CutsDone`), and the blood and the parts fly then. Shots
  into him meanwhile are kept. One is begun in a frame. `cg_goreSlowLog` says how long each step took.
- Four details (`GORE_DETAILS`, `BG_Detail`), by distance and by how many wounded are nearer. From the second on the
  cut skin and the soaked cloth are coarser too (`SkinViews`, `SoakViews`), not only the walls and bones; the furthest
  has no soak, no runs and no inside. A badly blasted man is about 80000, 35000, 16000 and 7000 triangles.
- `MAX_BODIES` (48) wounded and pieces are kept. Out of room, the one longest unseen, then the furthest, loses his
  wounds; the medic's patient goes last, and is opened again if he does.

## Omaha, and other scenes the scripts play

- **Men a script shoots.** `global/bullethit.scr` sends damage with no shooter and from no place, so the men on the
  ramp fell over with nothing on them. `BrutalGore_ScriptHit` (fgame) now sends two rounds for each, three if it kills
  him, and the client puts them in his chest or belly (`BG_ScriptShot`), with a tracer. Those wounds pump for 14
  seconds and seep for 40, whether he is dead or not.
- **Blood in water.** A drop that falls in water, or a wound under it, colours it: patches that spread, join and thin
  out in `cg_bloodTime` (cg_brutalblood.cpp). The renderer says how high the water is drawn there, waves with it
  (`R_WaterHeight`): the water brush is often higher than what is seen. A sheet that a script has hidden doesn't
  count (Omaha has a calm sea and a rough one), and what reaches the bottom through the water is in the water.
- **Our own men are wounded** like anyone, alive too. `g_allyWounds 0`: only once they are dead, as before. What kills
  them has not changed: the organ and head rules are still for the enemy only.
- **The medics' patient** (`*_patient` models) has his belly torn open and his guts out (`BG_Patient`). Only that: `Gore_Open`
  cuts his trunk and nothing further round the place than it is told.
- **Shot by the script** (`global/bullethit.scr`): the damage says 17, `MOD_IMPACT`, and means a bullet. The burst
  that kills him (`BG_HIT_SCRIPTKILL`) tears his chest and his belly open.
- **Riding with others** (cg_playerbody.cpp, `cg_playerRide 1`). In the landing craft and in Spearhead's C-47 the
  player's body does as the man beside him does, in that man's animation as it plays, with a copy of what he holds (on the boat his own
  Thompson, which the script only gives him as the ramp goes down). His view ducks with that man's.
- **The player's rounds always count** (v0.41), and organs still decide what they do. A round that misses his drawn shape is still tested against the stock hit balls (`SV_TraceDeep`), so it no longer goes through him to the wall behind. The client carves every round the server says hit him: a little before where it met him, else into the nearest of him, so far off his organs count too. And the server waits up to 2.5 s (`HR_WORD_WAIT`) for the client's word of what it went through, as a man far off, or one of many new men, has his body made first: at half a second his round came off his health as plain damage instead.
- **A neck round disables him the moment it lands** (v0.42), whatever the gun. The server's own hit test of the throat locks him up that frame (an artery: `G_HitReact_Think`, `neckDue`), and the client's word can still make it the spine. The client also finds the neck along the round's whole path (under the jaw, into the collar), and calls it the spine only near its middle (`BG_NECK_SPINE`): a round that clips the bone at the side is through his arteries. Through the spine or the brain he is dead there and then, no lock-up and no fight. Through an artery his rifle goes, his left hand goes up for his throat for under 0.4 s and gets nowhere (`cg_ragdollNeckReach`, ms, 0 none), he stays locked on his feet about a second, then folds and bleeds out.
- **The dying fight on** (v0.42). Counted dead at once (`g_organKillDowned`), a man down for good of a wound kept no fight: his body went limp the moment the game called him dead. Now he writhes and tries to rise till his wound kills him (`cg_ragdollDyingFight`, 0: the old way).
- **Every run leaves its game log** (v0.42): `logfile 2` by default, written as it goes so a crash keeps it (qconsole.log in the home folder's main).
- **Lee-Enfield sights** (v0.42): its rear aperture sat a little low.
- **Sights on the hole, not the ring** (v0.43). The aperture sights were lined up on the top of their rear ring, so the hole sat below the middle of the screen. Measured on each gun's own model as the game holds it (`adsdump`: every point of the guns he carries, in the gun's own space; `cg_adsNudge "y z [rear z] [distance]"` tries a gun's sights elsewhere): the Sten's rear is its hole's middle and its front the post's top, not the guards beside it; the Lee-Enfield the same; the DeLisle's post now stands in its notch.
- **A neck round locks his upper body, not his legs** (v0.45). From the waist up he is held stiff in the pose the round found him in, his head thrown back (`HRP_RagdollLock`: chosen joints held at a pose's turns over whatever the body's own drive asks of them), while his legs stay on the active ragdoll: they stagger and buckle under him, he goes down to his knees and over, and they kick on the ground before he lies still. His upper body slackens once he is down (`RD_NECK_SLACK`). He no longer gets back up.
- **Getting up from prone while moving** (v0.46). Standing up while crawling left his size at the prone height, which the player's flags read as the stock low view (`PMF_VIEW_PRONE`) and kept, frame after frame, so he ran upright with his eyes on the ground until the legs state next set a height. `G_HitReact_Prone` now gives him his standing (or crouching) size and eyes the moment he gets up.
- **War crimes at the top left, kept in the save** (v0.46). The line comes up with the pick-ups (`cg_warCrimeNotice` 1; 2 puts it back in the middle, 0 the console only). The tally lives in the game's variables on the server (`brutal_warcrimes`; the client sends `hrwarcrimes`, asks with `hrwarcrimes ?` once a level is up, and gets `hrwarcount`), so a save keeps it through a reload or a restart. A mission's first level starts it again once, not when a save of it is loaded (`brutal_warcrimes_from`). `warcrimetest` (with `cg_goreDebug 1`) counts one.
- **Mod Features menu** (v0.46). Options has a Mod Features button (added to `ui/options_main.urc` as it is read) that opens `ui/brutal_features.urc` (in `zz_brutalgore.pk3`): switches for gore, blood, blood runs, ragdolls, active ragdolls, dying men fighting, the first-person body, the kill cam, organ damage, wounded voices, downed men counted as killed, hand disarming, surrender, prone and war crimes, and choices for hit reactions (`g_hitreact` 0, 1, 2) and the war crime notice. The client knows these settings from the start (`CL_BrutalFeatures_Init`), so the menu shows them right before a level loads.
- **Thompson, MP40 and BAR sights** (v0.46). The Thompson's line ran over its rear block (the flip-up leaf in the mesh is not drawn); it now runs from just over the block to the front post. The MP40's eye sat inside the gun's back (12 units: the receiver crossed the near plane); it is 20 units back now. The BAR's eye was against the back of the right hand, which isn't modelled from behind; at 12 units the hand shows whole, below the sights.
- **Blood loss** (v0.47, `g_bleed`, `g_bleedScale`). Every round the player puts into an enemy now bleeds by what it tore (the client's word, `hrorgan <ent> <organs> <vessels> <voxels>`). The vessels are where anatomy puts them beside the bones (`BG_VesselsOn`, `Gore_FromBone`): the subclavian and axillary arteries under each collarbone and the great vessels at the root of the neck, the brachial artery along the upper arm, the femoral down the upper two thirds of the thigh and the popliteal behind the knee, the small arteries of the forearm and calf; a pass within reach of the bone's line has torn the vessel more often than not. Torn flesh bleeds 0.04 to 0.06 mL/s a voxel and clots (two thirds less in 90 s); the brachial artery about 9 mL/s and the femoral about 13 (500 to 800 mL a minute, uncontrolled: an untreated limb artery can kill in three to five minutes, Kelly et al., J Trauma 2008; TCCC guidelines); the subclavian and the root of the neck: a few seconds on his feet, then down, dead within the minute (most die before help: Demetriades et al., J Am Coll Surg 1999). Of his 5 litres: past 30% (ATLS class III) he aims at 45% and moves at 70%; past 40% (class IV) he collapses and dies of it. A broken thigh bone (four or more bone voxels in the thigh): he can't stand. A broken upper arm: he drops his weapon. `g_bleedScale` speeds all of it up or slows it. The arm-through-the-neck round of v0.46 tore the root of the neck's vessels, which no organ covered.
- **Rockets** (v0.47). The rocket itself, when it kills (`BG_BLAST_DIRECT`): his trunk is gone, chest, belly, ribs, spine and organs (`Gore_BlowTrunk`), torn ragged at the shoulders, hips and the root of the neck, and his head, arms and legs are thrown off as pieces (up to six: `goreCut_t` holds six). Splash he lives through tears off less (depth 0.006 + 0.022 x power, from 0.010 + 0.045), and what it took bleeds (`hrblastwound`); torn wide open (over 900 voxels) he's down by chance, surely past 1800.
- **A round through the head or heart of a man dying on the ground** (v0.47) ends his fight there and then (`CG_Ragdoll_Organ` with the brain or the heart).
- **No aim punch** (v0.47, `g_aimPunch 0`): a hit no longer knocks the player's view, nor (Spearhead and Breakthrough) plays his pain flinch on the gun. The red flash and the damage direction stay.
- **Dogs** (v0.47) no longer get the German soldiers' pain and dying voices (`RD_Voice`: "german_shepherd" had "german" in it).
- **A surrendered man keeps his wounds** (v0.47): his body, carved as it was, goes onto the stand-in that holds his hands up (`hrpose <stand-in> 2 <him>`, `CG_BrutalGore_Transfer`).
- **Wall blood** (v0.47): stains 1.8 times the drop physics' size (`cg_bloodStainScale`), the stain and pool textures 128 pixels with torn fractal edges, a dark dried rim, mottling, specks and spines.
- **The sniper scope lens** (v0.47): the stock `lens` shader's mirror shine at half strength (`scripts/weapons_allied.shader`) read as a lens flare that never went out, and filled the kill cam white at a German sniper; `brutalgore.shader` has it at 0.12.
- **Quick grenade on G** (v0.47, `quickgrenade`, server `brgrenade`, `G_HitReact_QuickGrenade`): out comes his grenade, the fire button is held 220 ms and let go (the game's own throw and fuse), and back comes the gun he had. On G where G was free (`cl_brutalKeys 4`), and in the controls menu.
- **Sight tool** (v0.47, `sighttool`, also Options > Mod Features > Sight Tool). The gun held at the eye; arrows move the rear sight, I J K L the front, U O both, PgUp PgDn the eye's distance, comma and full stop the lean, [ ] the step; Enter keeps it for that gun (`cg_adsFix_<gun>`, archived), Backspace puts it back, F10 leaves. `sighttool_print` writes each fixed gun as a table line (`SIGHTFIX`) into the console and the log.
- **v0.48.** No lens flares in the sniper kill cam (`RDF_NOFLARES` on the kill cam's view; the renderer then draws neither the sun's flare and its white fade, nor any light's, nor the flares of `r_flares`): a German sniper's glare blinded it where the round got to him. G throws at once: the held fire button is now set at the top of `Player::ClientThink`, before the buttons are read (in `ClientMove` it came after them, and counted only where a slow frame ran the same command again). The sight tool's panel is bigger with every key explained, on a dark backing (`brutalgore/white2d` maps `*white`: MoHAA has no `$whiteimage`), and the Mod Features page says the tool closes the menu. Tick-box labels in a menu scaled to the screen (`virtualres 1`) sat above their boxes, cut off, at high resolutions: `UICheckBox::Draw` took a height in screen pixels from one in virtual units.
- **v0.49.** The German snipers' glare (all over the sniper missions, wherever they stand and raise their rifles) is the scope lens of their KAR98: the `lens` surface of `models/weapons/KAR98sniper.tik` and `springfield.tik`, a mirror (`tcgen environmentmodel`) that read as a flare. In the sniper kill cam it's no longer drawn on anyone's rifle but the player's (`cg_modelanim.c`, `MDL_SURFACE_NODRAW` on the surface named `lens`).
- **v0.50.** The glare at the German snipers is War Chest Restored's sniper glint (its `global/sniperglint.scr`): a searchlight's glow (`fx/searchlight.tik`) attached to the sniper's left hand while he aims at the player, scaled up to thirty times by his distance from the player so it shows from far off. The kill cam's camera goes right up to him, and there it filled the view white. While the kill cam runs, a searchlight model attached to anyone but the player isn't drawn (`CG_XRay_GlowModel`, by the model's name, looked at once a level); outside it the glint shows as that mod means it to. (v0.49's hidden scope lens is drawn again.)
- **v0.54. The advanced medical menu on N** (`fgame/g_cure.cpp`, `cgame/cg_cure.cpp`; MGS3's CURE as the model). Off unless the game is started with `g_cure 1` (the "advanced medical" .bat launchers; not kept in the config). His wounds are kept on the server from the damage he takes (gunshot, shrapnel, burn, fracture, by hit location and means of death) with what each does until treated: bleeding (an artery in the neck or thigh about a hit point a second), infection two minutes after a wound with no sulfa in it, a broken leg at 60% speed, pain (three or more slows him until morphine). What he carries is a 1944 US Army company aidman's kit (the Medical Department pouches, Kit, Medical Private's 9712000 after med-dept.com, with morphine, sulfa and splints, and a suture set and dried plasma from the aid station): 18 supplies and the tools. Each wound's steps (extract, iodine, sulfa powder, stop the bleeding with a tourniquet or a pressure dressing, suture, dress, splint, burn dressing) take seconds and need what they use; morphine, sulfa tablets with water and plasma are for the whole man. Health pickups still heal and also give supplies: the canteen the liquids, the first-aid box the dressings and sulfa, the surgeon's pack some of everything. State is kept in `game.Vars()` (`brutal_cure`), so it's in saves and goes on to the next level; the client gets `curestate`, asks with `cure <wound> <step>`. The menu doesn't pause the game: his own body (his world model this moment) turns in a window, each wound a mark on its bone, the list and the kit beside it. Blasts no longer tear the player's own body: they leave one or two small fragments in him instead.
- **v0.55. Where each round went in him** (`cgame/cg_cure.cpp`, `CG_BrutalGore_PlayerXRay` and `CG_Cure_PlayerShot` in `cgame/cg_brutalgore.cpp`). Every round that hits the player is carved through his own voxel body as it is through an enemy's, and the medical menu keeps each round's way (in the rest pose, by bone, up to 16): drawn through his body in the menu's window, which now shows him seen through as the kill cam shows a man (skin as glass, his bones and organs inside it; X toggles it). Pistol and SMG rounds are yellow, rifle red, shotgun orange, mounted guns purple; where a round stayed in, the round is drawn where it stopped, bigger if it stopped in bone. The client tells the server (`curehit`) what the round did, and the wound follows it: still in or gone through, in the bone (twice as long to get out, and a broken bone if it's in an arm or leg), and what it went through (named in the wound's line; a heart, lung, liver, spleen or neck vessel makes it a heavy bleed). `goretestme <location> <calibre> <damage>` (cheats) shoots him from in front, for tests.
- **v0.56. Kill cam rifle rounds go as real ones; options in the launcher.** The sniper kill cam's round is a 7.92 mm ball round (12.8 g at 760 m/s, about 3,700 J): some 0.8 m of flesh before it stops, as in ballistic gelatin, less over a long range, a little different each shot (`BG_RealRoundOn`). Through flesh it goes point first for 12 cm, then turned side on at 1.8 times the cost; every bone it breaks into costs it 12 cm of flesh besides the bone itself (six times flesh), and after two it is bent out of shape, flesh costing 1.5 times more (`gore::RealRound`, `VoxelBody::carve`). Through an arm it goes on into his body with only what it has left. The kill cam looks ahead (`CG_BrutalGore_XRayReach`, a dry carve, nothing cut): a round that stops in him slows and stays where it stopped, its caption says "STOPPED BY n BONES" (or "ROUND STAYED IN"), and the kill cam follows it into no one behind him. `cg_xrayRealRound 0`: as before. The launchers (`code/Launcher`) open a window first on Windows with a box for each of the mod's features (the Mod Features menu's, rounds through your own body, kill cam rounds stopped by bone, and the advanced medical system), kept in `brutal_launcher.cfg` beside them and passed to the game as `+set`; `-nooptions` starts it as last time without the window. The "advanced medical" .bat launchers are gone.
- **v0.57. His silhouette in place of the health bar** (`cgame/cg_hudbody.cpp`, `models/brutalgore/powell_hud.tik`). The stock American soldier (the player's own third person model: usarmy body, head, hands, helmet), holding his rifle (an M1 Garand on his right hand's tag) at the low ready (the soldiers' nervous rifle idle; `cg_hudBodyPose` 1-6 picks another of six rifle poses), drawn flat from in front in the bottom left, pale when he is well and redder as his health goes. Each part a round hit (head, neck, chest, belly, arms, legs, from his own voxel body's hits) has a soft spot over it, green to yellow to red by what it has left; beside him his health and each hurt part's condition in per cent, with the organs and bones its rounds went through, a little larger than the HUD's own lettering, on a faint backing. Health coming back heals the parts as much, and full health clears them. The client leaves out the stock health bar while it's on (`cg_hudBody`, also in the launcher's options).
- **v0.58. The silhouette as asked; the gun kill cam as Max Payne has it.** The silhouette now holds his rifle across his body, muzzle down (the soldiers' nervous rifle idle, turned 30 degrees, `cg_hudBodyYaw`, so his chest faces us square; `cg_hudBodyStance` 1-6 picks another), sized from his posed bones so his helmet and boots always fit, with no words beside it: only the hurt parts' colours and his health in his colour. The kill cam of guns without a scope (`g_killCam`, `XP_*` in `cgame/cg_xray.cpp`): before he is seen falling, the player's rounds into him of the last second and a half (kept per man, in the rest pose by bone, `CG_BrutalGore_RecentHits`) are shown on their way from the muzzle, the clock stopped: the camera after the first from a little way out of the barrel, the others behind it a sixth of a second apart, pistol and submachine gun rounds drawn smaller than a rifle's, each striking him where it did with blood and bits of him (their wounds were cut already). Then his fall as before.
- **v0.59. Wound inspection; the killing round; the cost.** The sniper kill cam inspects the wound (`cg_xrayInspect`, a launcher option): `CG_BrutalGore_XRayStructures` lists the organs and bones on the round's way through his posed voxel body (`Gore_XRay`'s hits, bones named from `Gore_NearBone`); the camera all but stops at each (0.55 s, and 0.25 s more for each grade of how grave it is) and a WOUND PATH list builds up, with any major artery torn (`BG_VesselsOn` on the dry look-ahead). The gun kill cam rides the killing round; behind it only the rest of the same burst (hits 200 ms apart or less with an automatic) or a shell's other pellets (20 ms). `cg_perfLog 1` prints the frame time and what the kill cams, the silhouette, the medical menu and the ballistics took of it, once a second. The medical kit keeps the 11 items that treat something.
- **v0.60. The medic saves the allies.** The advanced medical system (`g_cure`, `fgame/g_cure.cpp`) treats allies instead of the player. Each ally keeps his own wounds (`G_Cure_ActorDamage`, from `Sentient::ArmorDamage`); one who would die of anything but a head hit goes down instead (`G_Cure_SaveAlly`, health 1, no target, held down by the hit reactions as a man down for good, `G_HitReact_Casualty`) and bleeds out over a minute to three, slower as his bleeding is stopped, paused while he's being treated. The menu (N, within 170 units) shows him and his wounds; once no wound needs a step, he gets up (`G_HitReact_Revive`) at full health and the client clears his gore body (`cureheal`). The player takes no menu wounds: he heals by the health pickups. The launcher's options window is two columns; `g_cure` is in Options > Mod Features too and archived. Casualties aren't kept in saves yet.
- **v0.61. Z-Anatomy inside.** The bones and organs inside the bodies are Z-Anatomy's (CC BY-SA 4.0, from BodyParts3D), made by `misc/brutalgore/zanatomy/za_export.py` (Blender's bpy reads Startup.blend) and `make_za.py`: each group of bones is turned about its length and scaled into the space the old skeleton's same group took, the organs with the bones round them, then remeshed by `organs_mesh`. They ship as `models/brutalgore/za_skeleton.obj` and `za_organs.obj` (`cg_goreAnatomy 0`, a launcher option: the old skeleton and organs); `#socket` in the skeleton gives the skull's eye socket. A whole mission's first level (m1l1, m3l1a...) fills the medical kit, once (`brutal_cure_from`); the war crime tally now also restarts on a first level in parts (m3l1a). ADS: a fire animation that poses only some bones (the StG 44's) no longer throws the gun off the sight.
- **v0.62. Muscles and vessels.** Z-Anatomy's big vessels (aorta, vena cava, carotid, jugular, subclavian, brachial, forearm, iliac, femoral, popliteal, shin) and muscles (shoulder, chest, arms, belly, back, neck, buttocks, hip flexors, thighs, calves, shin, diaphragm, between the ribs) are "tissue" pieces at the end of `za_organs.obj` (`#seg <from>|<to>|tissue vessel|muscle <name>`, `_l`/`_r` sides). `make_za.py` cuts each group where its bones meet (every triangle goes with the nearest bone segment) and fits each piece as its bone's group was. In the game a tissue is a mesh like a bone (`AddBoneMesh`, organ numbers shared with the organs, `organKind`), with no voxels of its own, so the flesh stays flesh. Wounds show the vessels; the X-ray kill cam draws the vessels all along and the muscles within 4 cm of the round's way, cuts both, and names them (`BG_PlainOrgan`: SEVERED / TORN). `Gore_TissuesOnPath` takes the round's way into each bone's rest pose and tests the tissue triangles there (a vessel counts within 1.5 cm); with tissues in him the vessel bits (`BG_VesselsOn`) come from it instead of the bone-line guess, and the torn muscles go to the server as `hrorgan`'s fifth word (`BG_MUS_*`, `HR_Muscles`: arm aim, leg speed, breath; taken off on treatment). `cg_goreTissue 0` (launcher and Mod Features) turns them off.
- **v0.63. Treatment animations.** Each step of the medical menu (`cg_cure.cpp`) plays at the wound on the menu's figure, the view coming in close while it runs (`cg_cureanim.cpp`: `CG_CureAnim_View`, `CG_CureAnim_Add`). The medic's hands, forceps, needle holder, swab, sulfa envelope, tourniquet, dressings, wire splint, burn ointment, morphine syrette, tablets and canteen, and the plasma bottle are polys (`R_AddPolyToScene`, shader `brutalgore/xraybone`, lit on the CPU). `FindSite` takes the part's bones (`CG_PlayerBody_FigureBones`), skins the figure's own mesh in its pose (as the renderer does) and casts from the bone out to his clothes, so a wound on the back is treated at the nearest spot you can reach. The scene is made at a size of its own about that spot and scaled up to him (`caPS`), so a bandage round a limb of radius r/caPS lies on his. Patches and pads bend to lie on him (`Conform`). `cg_cureAnim 0` (launcher and Mod Features) turns them off; `cureanimtest <step> <part> [t] [entity]` and `cureanimtest tour <entity>` show them without treating anyone.
- **v0.64. The game's own hands.** The treatment animations use your first-person arms (the player's `_fps` model, the arms and sleeves that hold your weapons) instead of hands made of polys. Each step still works its hands out as before (`DrawHand` records them, `caHands`); `FpsArms` poses the model for them with `goreBones`: the arm reaches the hand's spot (two-bone reach, the elbow out and down), the hand turns as the step has it (its frame from the fingers and thumb in the game's pose), the fingers blend from the unarmed pose to the rifle grip by how far they curl, a tool hand lands with the pinch between thumb and forefinger on its tool, and the helper bones (wrist, elbow, shoulder) go along with the bone they serve. The shoulders sit below the picture. `cg_cureAnimHands 1` brings back the v0.63 hands.
- **v0.65. Sleeves.** The sleeve texture's pale edges lie on the upper arm and the shoulder end, never meant to be seen. `FpsArms` now builds each arm back from the hand: the forearm back along the hand and down toward you, the elbow below the picture, the upper arm on from there out of sight (each shoulder placed where that leaves it), from the rifle pose, whose sleeves' seams are underneath.
- **v0.66. Your men.** With the medical system on, one of ours dies only of a round through the head, one through the heart (`G_HitReact_HeartShot`) or a blast right on him (`g_brutalBlastShare`, set by `RadiusDamage` for the one it hurts: at or over `g_cureBlastDirect`, 0.8 of its full force); a death the level's script deals (no shooter: the world), Grillo's and the Arzew squad's among them, puts him down to be saved like any other. `G_Squad_LevelEnd` (from `G_BeginIntermission`) writes those of ours on their feet within 2000 units into the game's variables (`brutal_squad`, `brutal_squad_to`), unless the level carried its own (`friendly1model` changed); `G_Squad_LevelStart` reads them on the level they were for, and `G_Squad_Think` has them come (`global/brutal_squad.scr`: spawned behind you, following at a distance) once you're on your feet, free, for two seconds (`brutal_squad_arrived`: a save made after, or a restart after you die, goes by it). B (`brutalorder`) holds the fire of all of ours (`m_bDesiredEnableEnemy`), and lets them fire at will again. `g_squadCarry` and `g_squadOrders` (launcher, Mod Features) turn them off.
- **v0.67. The aidman's kit.** The treatment animations' tools are models now (`misc/brutalgore/kit/make_kit.py`, made here from the real 1944 items' measurements, their print drawn there too; `models/brutalgore/kit_meshes.txt` and `textures/brutalgore/kit/` in the gore pak): a Kelly hemostat and a needle holder (rings, ratchet, box joint, jaws that open on the joint), the morphine syrette (tin tube with its print, hub, needle in its glassine cover taken off before the jab, squeezed flat as it empties), the M1910 canteen in its canvas cover (flaps, snaps, cap off on its chain), the Army-Navy plasma bottle with its label and stopper (the plasma going down in it), the burn ointment tube (squeezed), the sulfanilamide envelope (torn open, its print), the iodine swab, the tourniquet's buckle and windlass; gauze and the khaki dressing woven. `Kit()` in `cg_cureanim.cpp` draws each part with its own shader, lit corner by corner. `cg_cureKit 0` (launcher, Mod Features) brings back the simpler tools. No model was downloaded: the free model sites are closed to the cloud build.
- **v0.53. The map on M** (`cg_map.cpp`, `brutalmap`). A page of its own over the live game (nothing pauses): the level drawn from straight above, north up, far over it with a narrow view so it reads like a plan, the whole level at once (`cutAbove` in `refdef_t` makes the GL1 renderer see every leaf and shut door, clear to black, and clip everything above a height with `GL_CLIP_PLANE0`). Under a roof or ceiling, the cut is just under it, so the room he is in is seen from above; under the open sky nothing is cut (`cg_mapCut` > 0: a fixed height over his feet instead). Nothing alive and no entity is drawn, only the world, its static models and terrain. He is a green dot with a line the way he faces; each objective the level gives a place (`loc` in `CS_OBJECTIVES`) is a numbered square, the current one bigger and brighter, done ones grey, held at the page's edge when off it, with the list under the compass. `[` and `]` zoom (600 to 24000 units top to bottom). M, `[` and `]` are bound where free (`cl_brutalKeys` 5), and Map is in the controls menu. The game's levels have no overhead maps of their own, so this is the level itself; building tops that were never meant to be seen are left out by the level and show black.
- **v0.52.** Bodies no longer slide along the ground after a load or when they come back into sight. A body that has lain dead a while is made again from his death animation's pose, which the game draws about his body's spot; but his body's spot is where his ragdoll's hips came to rest (`HR_PlaceBody`), so the new ragdoll lay a stride off, often on the man beside him, was shoved out of him along the ground, and his body was carried there again, a stride further at every load. The server now marks a dead man laid at his hips (`EF_HR_DOWNED` on the dead, kept in saves), and such a body is made again with his hips on his spot, asleep until something touches him. `cg_ragdollDebug 1` says how far each one moved in his first 3 s.
- **v0.51.** A round through a hand or an arm is followed on into whatever of him is behind it. Before, the follow-on (`Gore_ShotOn`) went by the one bone nearest each step of the round's way, and a round running along a raised arm stays nearest that arm while it passes his face or his collar, so nothing behind the arm was ever found; it now looks, at each step, at every bone of the rest of him within 14 units, nearest first, and goes into the first whose flesh the round is in (a cell no one bone owns counts too). His head can be a model of its own, with none of it in his body's voxels: so a round that goes on past the hand or arm within 4 units of his skull's line (`Gore_PassesBone`, head bone to the one above it, as he is posed) is through his head: the brain, and the server's head kill (`hrhead`). `goretest along <ent> <boneA> <boneB> [lift]` (bone names with `_` for spaces) shoots a rifle round through bone A towards bone B, for testing.
- **Where he was shot no longer blocks** (v0.44). A downed man was made passable on the server without being linked again, so the client's own prediction still met his box there. The game now also follows a body that lies dead or dying, a man getting up goes from where he lies, and his ragdoll isn't given up while he is out of sight (`RD_DOWN_LOST_MS`) or when his model changes.
- **Shot arms** (v0.44). Any round through an arm takes it: it hangs limp, and he can't use a two-handed gun any more. Right arm: his pistol goes to his left hand (the pistol animations, mirrored, `hrpose`). Left arm: the usual right-handed pistol stance. The pistol is given without changing his model (`GiveWeaponAsHeIs`), and human_pistol.tik is added to soldiers on maps that leave it out (`TIKI_WantsPistol`).
- **Taken in two by a lift** (v0.44). A body lying across the edge of a lift going down is cut where the lintel meets him: at the waist across his hips, else the leg (`CG_Physics_LiftShears`, `RD_LiftOn`). Each half keeps its own part of the ragdoll. A living downed man dies of it (`hrcrush`).
