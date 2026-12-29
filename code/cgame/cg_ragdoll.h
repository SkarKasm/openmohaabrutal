/*
===========================================================================
Copyright (C) 2026 Brutally MoHAA contributors

This file is part of OpenMoHAA source code.

OpenMoHAA source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

OpenMoHAA source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with OpenMoHAA source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// cg_ragdoll.h -- Brutally MoHAA: the dead fall as Jolt active ragdolls (HitReact)
//
// Combined with HitReact (GPL v3 or later, code/hitreact) and Jolt Physics (MIT), so the client
// game as built here is distributed under the GPL v3 or later.
//
// The physics world (cg_physworld.cpp) is the map's own geometry, from the same BSP loader the
// server's navigation uses. Each body that dies (EF_DEAD) gets a HitReact body built from its
// Biped skeleton, and the pose the physics gives is handed to the engine's skeletor
// (cgi.TIKI_SetRagdollPose), so the renderer, tags and attached models all follow it.
//
// The API below is what other parts of the client game call. It stays stable: the hit
// reactions build on it.

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

    //
    // cg_physworld.cpp: the Jolt world, stepped once a frame
    //
    void     CG_Physics_Frame(void);     // before the entities are added
    void     CG_Physics_Shutdown(void);  // map change, cgame shutdown
    qboolean CG_Physics_Ready(void);     // the world is built and Jolt is running
    float    CG_Physics_UnitsPerInch(void);
    qboolean CG_Physics_OnMover(const vec3_t point); // on or by a truck or a lift on the move
    qboolean CG_Physics_LiftNear(const vec3_t point, float reach); // a lift (big enough to stand in) going down, this near
    // a lift going down, with one of these two points in it, the other not, and something of it just
    // over the line between them: which (entity number, 0 none), and where that line crosses its side
    int      CG_Physics_LiftShears(const vec3_t a, const vec3_t b, vec3_t at);

    //
    // cg_ragdoll.cpp
    //
    void CG_Ragdoll_Init(void);
    void CG_Ragdoll_Shutdown(void);
    void CG_Ragdoll_Frame(void);         // per frame, before the physics steps (time, purging)
    void CG_Ragdoll_Think(void);         // per frame, after it: muscles, and the bones skinned
    void CG_Ragdoll_FreeAll(void);       // every body let go (the physics is going away)

    // In CG_ModelAnim, once the model's animation is set and before it's attached or drawn:
    // the dead are taken over by their ragdoll. Returns qtrue if the model is a ragdoll now.
    qboolean CG_Ragdoll_Apply(centity_t *cent, refEntity_t *model);

    // this entity is drawn as a ragdoll
    qboolean CG_Ragdoll_Has(int entityNum);

    // A bullet at point, travelling along dir at speed (units/s), knocks the body about (if it
    // is a ragdoll); before the body becomes one (the shot that kills), the hit is kept for a
    // moment and used when it does. Host (MoHAA) space.
    void CG_Ragdoll_Hit(int entityNum, const vec3_t point, const vec3_t dir, float speed);
    // g_organDamage: what a round went through (cg_brutalgore.cpp BG_Organs, bits as there): his
    // body shows it (a neck that locks up, a lung coughing blood, a man who can't get up)
    void CG_Ragdoll_Organ(int entityNum, int kinds);
    int  CG_Ragdoll_DownedSince(int entityNum);
    void CG_Ragdoll_OrganDown(int entityNum, int kinds, float secs); // "hrdown"
    void CG_Ragdoll_SetPose(int entityNum, int pose);
    // taken in two by a lift: his own model is now the half with this segment in it (-1: as it was)...
    void CG_Ragdoll_TornMain(int entityNum, int seg);
    // ...and the half with this one, for a piece of its own: his bones round at (world), unscaled, columns
    qboolean CG_Ragdoll_TornPose(int entityNum, int seg, float scale, float *pose, int maxBones, vec3_t at);
    int  CG_Ragdoll_BorrowPose(dtiki_t *tiki, float *raw, int n, const char *anim, float secs); // the player prone                 // "hrpose": 1 mirrored, 2 surrendering // down for good of an organ wound since then (0: not)

    // An explosion throws every ragdoll within radius (strength: the speed at its centre)
    void CG_Ragdoll_Explosion(const vec3_t origin, float radius, float strength);

    // a body within radius of a brush model (wake: those at rest there are woken; else in sight only)
    qboolean CG_Ragdoll_MoverNear(const vec3_t origin, float radius, qboolean wake);

    // Brutally MoHAA: a bullet the server told of (CGM_BRUTAL_GORE_HIT), its push by its damage
    void CG_Ragdoll_BulletHit(int entityNum, const vec3_t point, const vec3_t dir, int damage);

    // Brutally MoHAA: a server explosion effect (kind 0 grenade, 1 rocket, 2 heavy shell, 3 tank)
    void CG_Ragdoll_ExplosionEffect(const vec3_t origin, int kind);

    // Brutally MoHAA: a blast the server says hurt or killed him: kept until his body is a ragdoll's
    // (he is hurt first and falls after), then he is thrown by it. radius in game units, speed in inches/s.
    void CG_Ragdoll_Blasted(int entityNum, const vec3_t origin, float radius, float speed);

    //
    // cg_physitem.cpp: what the dead drop, as loose things in the same world
    //
    void     CG_PhysItem_Attached(centity_t *cent, const refEntity_t *model); // drawn in someone's hands: where
    void     CG_PhysItem_Apply(centity_t *cent, refEntity_t *model);          // dropped: drawn where the physics has it
    void     CG_PhysItem_Frame(void);                                         // after the steps: the server told where
    void     CG_PhysItem_FreeAll(void);
    void     CG_PhysItem_Explosion(const vec3_t origin, float radius, float strength);
    qboolean CG_PhysItem_MoverNear(const vec3_t origin, float radius, qboolean wake);

    // where the killer was, for the fall away from him (otherwise away from the local player)
    void CG_Ragdoll_SetKiller(int entityNum, const vec3_t killerOrigin);

#ifdef __cplusplus
}
#endif
