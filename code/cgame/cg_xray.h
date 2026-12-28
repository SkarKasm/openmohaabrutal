// cg_xray.cpp: the sniper kill cam (cg_xrayKill)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void     CG_XRay_Init(void);
void     CG_XRay_Stop(void);
qboolean CG_XRay_Active(void);
qboolean CG_XRay_Holds(void);
qboolean CG_XRay_ShowsPlayer(void);
qboolean CG_XRay_IsTarget(int entityNum);
qboolean CG_XRay_Mutes(int entityNum, dtiki_t *tiki, int anim, qboolean entry);
qboolean CG_XRay_Begin(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre);
void     CG_XRay_Frame(void);
void     CG_XRay_Add(void);
qboolean CG_XRay_Draw2D(void);
qboolean CG_XRay_Body(int entityNum, vec3_t from, vec3_t dir, float *len, vec3_t light);
void     CG_XRay_Struck(float along, qboolean bone);
void     CG_XRay_BodyDone(float len);

// cg_view.c
void CG_XRay_SetFov(float fov);

// cg_playerbody.cpp
int      CG_PlayerBody_Rifle(void);
qboolean CG_PlayerBody_Muzzle(vec3_t muzzle);
void     CG_PlayerBody_RifleSound(const vec3_t origin);

// cg_commands.cpp
void CG_EntitySoundCommands(int anim, int entnum, refEntity_t *ent, centity_t *cent);

// cg_brutalgore.cpp
qboolean CG_BrutalGore_XRayReady(int entityNum);
void     CG_BrutalGore_XRayWound(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre);
void     CG_BrutalGore_XRayCaption(int entityNum, const vec3_t hit, const vec3_t dir, int location, char *out, int size);

#ifdef __cplusplus
}
#endif
