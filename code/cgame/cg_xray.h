// cg_xray.cpp: the sniper kill cam (cg_xrayKill)
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void     CG_XRay_Init(void);
void     CG_FreeTempModelsAwayFrom(const vec3_t org, float radius); // (cg_tempmodels.cpp)
void     CG_XRay_Stop(void);
qboolean CG_XRay_Active(void);
qboolean CG_XRay_GlowModel(int modelindex); // War Chest Restored's sniper glint: not shown in the kill cam
qboolean CG_XRay_Holds(void);
qboolean CG_XRay_ShowsPlayer(void);
qboolean CG_XRay_IsTarget(int entityNum);
qboolean CG_XRay_Mutes(int entityNum, dtiki_t *tiki, int anim, qboolean entry);
qboolean CG_XRay_Begin(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre);
void     CG_XRay_Blast(int entityNum, const vec3_t origin, int damage, qboolean grenade, float direct);
qboolean CG_XRay_Rocket(int entityNum, const vec3_t start, const vec3_t hit, int rocketEntity, int modelIndex);
qboolean CG_XRay_RocketFlies(void);
qboolean CG_XRay_HidesEntity(const entityState_t *s);
qboolean CG_XRay_HidesSmoke(const vec3_t at);
void     CG_XRay_Frame(void);
float    CG_XRay_Rate(void);
void     CG_XRay_Add(void);
qboolean CG_XRay_Draw2D(void);
qboolean CG_XRay_Body(int entityNum, vec3_t from, vec3_t dir, float *len, vec3_t light);
void     CG_XRay_Struck(float along, qboolean bone);
void     CG_XRay_BodyDone(float len);

// cg_view.c
// a man the player shot, whose fall is to be seen ("hrcam", g_hitreact.cpp HR_KillCam)
void CG_XRay_Kill(int entityNum, int scene);
void CG_XRay_SetFov(float fov);

// cg_playerbody.cpp
int      CG_PlayerBody_Rifle(void);
qboolean CG_PlayerBody_Muzzle(vec3_t muzzle);
qboolean CG_PlayerBody_Figure(refEntity_t *body); // his world model as it stands now, for the medical menu
qboolean CG_PlayerBody_FigureSpots(const refEntity_t *body, vec3_t spots[8], qboolean found[8]);
qboolean CG_PlayerBody_FigureBones(const refEntity_t *body, const char *const *want, int num, vec3_t *out, qboolean *found);
// the medical menu: the medic's hands doing a treatment step at a wound (cg_cureanim.cpp)
void     CG_CureAnim_Add(const refEntity_t *body, int part, int step, float t, float secs, const vec3_t camera, int seed);
qboolean CG_CureAnim_View(const refEntity_t *body, int part, int step, const vec3_t camera, float zoom, vec3_t org, vec3_t axis[3]);
void     CG_PlayerBody_RifleSound(const vec3_t origin);

// cg_commands.cpp
void CG_EntitySoundCommands(int anim, int entnum, refEntity_t *ent, centity_t *cent);

// cg_brutalgore.cpp
qboolean CG_BrutalGore_XRayReady(int entityNum);
qboolean CG_BrutalGore_XRayFatal(int entityNum, const vec3_t point, const vec3_t dir, int location, int calibre);
qboolean CG_BrutalGore_Head(int entityNum, vec3_t at, vec3_t fwd);
void     CG_BrutalGore_BlastsHeld(qboolean forget);
qboolean CG_BrutalGore_Where(int entityNum, vec3_t at);
qboolean CG_PlayerBody_Height(const refEntity_t *body, float *top, float *bottom);
qboolean CG_PlayerBody_TagInWorld(const refEntity_t *body, int tag, vec3_t origin, vec3_t axis[3]);
void     CG_BrutalGore_Heal(int entityNum);
qboolean CG_BrutalGore_Figure(int entityNum, refEntity_t *out);

// cg_perfLog: what the mod's newer parts take of each frame (ms), printed once a second
enum { BG_PERF_KILLCAM, BG_PERF_KILLCAM_DRAW, BG_PERF_SILHOUETTE, BG_PERF_MEDICAL, BG_PERF_BALLISTICS, BG_PERF_N };
void     CG_BrutalGore_Perf(int which, double ms);
double   CG_BrutalGore_Now(void);
#ifdef __cplusplus
// (times the block it stands in)
struct BgPerfTimer {
    int    which;
    double from;
    BgPerfTimer(int w) : which(w), from(CG_BrutalGore_Now()) {}
    ~BgPerfTimer() { CG_BrutalGore_Perf(which, CG_BrutalGore_Now() - from); }
};
#endif

// what a round meets on its way through a man (the kill cam's anatomy inspection, CG_BrutalGore_XRayStructures)
typedef struct {
    float along;            // how far past where it was looked from (units)
    char  name[40];         // "LEFT LUNG", "RIBS"
    int   organ;            // 0: a bone
    int   grave;            // 0 hurt, 1 serious, 2 life-threatening, 3 fatal
} xrStruct_t;
int      CG_BrutalGore_XRayStructures(int entityNum, const vec3_t from, const vec3_t dir, float len, xrStruct_t *out, int max);
int      CG_BrutalGore_RecentHits(int entityNum, int since, vec3_t points[], vec3_t dirs[], int calibres[], int times[], int max);
void     CG_BrutalGore_XRayWound(int entityNum, const vec3_t point, const vec3_t dir, int damage, int location, int calibre);
void     CG_BrutalGore_XRayCaption(int entityNum, const vec3_t hit, const vec3_t dir, int location, qboolean lives, char *out, int size);

#ifdef __cplusplus
}
#endif
