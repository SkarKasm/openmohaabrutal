/*
===========================================================================
Brutally MoHAA: the map on M

A page of its own, over the game (which goes on: the map doesn't pause it), showing the level
from straight above: the level's own geometry as the renderer draws it, looked down on from high
over it with everything above the player's head cut away (the roofs and ceilings of the floor he
is on), north up. He is the arrow in the middle; the mission's objectives that the level gives a
place are marked where they are, the current one brighter, with their names in a list. Nothing
alive is drawn on it, and no entity: the world, the level's static models and its terrain.

The game's levels have no maps of their own (MoHAA has no overhead map data), so this is the
level itself, not a drawing of it: where the floor he is on is open to the sky or under a roof
cut away, it shows what is there.

M (or "brutalmap"): open or close. [ and ]: farther out, closer in ("brutalmap out" / "in").
===========================================================================
*/

#include "cg_local.h"

static qboolean mapOpen;
static float    mapExtent = 3000; // units from the top of the page to the bottom
static cvar_t  *cg_mapCut, *cg_mapFov;

qboolean CG_Map_Open(void)
{
    return mapOpen;
}

void CG_Map_f(void)
{
    const char *a = cgi.Argc() > 1 ? cgi.Argv(1) : "";


    if (!Q_stricmp(a, "in")) {
        if (mapOpen) {
            mapExtent = mapExtent / 1.4f < 600 ? 600 : mapExtent / 1.4f;
        }
        return;
    }
    if (!Q_stricmp(a, "out")) {
        if (mapOpen) {
            mapExtent = mapExtent * 1.4f > 24000 ? 24000 : mapExtent * 1.4f;
        }
        return;
    }
    if (!Q_stricmp(a, "close")) {
        mapOpen = qfalse;
        return;
    }
    if (!mapOpen && (CG_XRay_Active() || !cg.snap || cgs.gametype != GT_SINGLE_PLAYER)) {
        return; // (not in the kill cam, not in multiplayer)
    }
    mapOpen = !mapOpen;
}

void CG_Map_Init(void)
{
    cg_mapCut = cgi.Cvar_Get("cg_mapCut", "0", CVAR_ARCHIVE); // over his feet: what is above isn't drawn (0: under the ceiling over him)
    cg_mapFov = cgi.Cvar_Get("cg_mapFov", "10", CVAR_ARCHIVE);
    mapOpen   = qfalse;
}

// how high is drawn: under the roof or ceiling over him, so the room he is in is seen from above;
// under the open sky, all of it (the roofs too: from the street, a town is its roofs)
static float Map_Cut(const vec3_t at)
{
    vec3_t  from, to;
    trace_t tr;

    if (cg_mapCut && cg_mapCut->value > 0) {
        return at[2] + cg_mapCut->value;
    }
    VectorCopy(at, from);
    from[2] += 40;
    VectorCopy(from, to);
    to[2] += 2048;
    CG_Trace(&tr, from, vec3_origin, vec3_origin, to, cg.snap->ps.clientNum, MASK_SOLID, qfalse, qtrue, "Map_Cut");
    if (tr.fraction >= 1.0f || (tr.surfaceFlags & SURF_SKY)) {
        return 1e6f; // (nothing over him but the sky: nothing cut)
    }
    return tr.endpos[2] - 2;
}

// the view from above, north up (screen up is +y, screen right is +x)
static void Map_View(refdef_t *rd, const vec3_t at)
{
    const float fovY = cg_mapFov && cg_mapFov->value >= 2 && cg_mapFov->value <= 90 ? cg_mapFov->value : 10.0f;
    float       h, aspect;

    *rd = cg.refdef;
    aspect      = (float)rd->width / (rd->height > 0 ? rd->height : 1);
    rd->fov_y   = fovY;
    rd->fov_x   = RAD2DEG(2.0f * atanf(tanf(DEG2RAD(fovY * 0.5f)) * aspect));
    h           = mapExtent * 0.5f / tanf(DEG2RAD(fovY * 0.5f));
    rd->vieworg[0] = at[0];
    rd->vieworg[1] = at[1];
    rd->vieworg[2] = at[2] + h; // (far over the level, out of it: the whole of it is in view, none hidden by where the eye is)
    VectorSet(rd->viewaxis[0], 0, 0, -1);
    VectorSet(rd->viewaxis[1], -1, 0, 0);
    VectorSet(rd->viewaxis[2], 0, 1, 0);
    rd->rdflags |= RDF_NOFLARES;
    rd->rdflags &= ~RDF_HUD;
    memset(rd->areamask, 0, sizeof(rd->areamask)); // (every room, behind shut doors too)
    rd->farplane_distance       = 0;
    rd->farplane_cull           = qfalse;
    rd->farclipOverride         = -1;
    rd->skybox_farplane         = qfalse;
    rd->sky_portal              = qfalse;
    rd->farplaneColorOverride[0] = -1;
    rd->farplaneColorOverride[1] = -1;
    rd->farplaneColorOverride[2] = -1;
    rd->cutAbove                = Map_Cut(at);
}

// in place of the 3D view: the level from above, and nothing else in the scene
qboolean CG_Map_Render(void)
{
    refdef_t rd;

    if (!mapOpen) {
        return qfalse;
    }
    if (CG_XRay_Active() || !cg.snap) {
        mapOpen = qfalse;
        return qfalse;
    }
    Map_View(&rd, cg.predicted_player_state.origin);
    cgi.R_ClearScene();
    cgi.R_RenderScene(&rd);
    return qtrue;
}

static void Map_Box(float x, float y, float w, float h, const float *c)
{
    cgi.R_SetColor(c);
    cgi.R_DrawBox(x, y, w, h);
}

// a world point on the page, in pixels (false: off it)
static qboolean Map_ToScreen(const vec3_t p, float *x, float *y)
{
    float upp = mapExtent / cgs.glconfig.vidHeight; // units a pixel
    float cx = cgs.glconfig.vidWidth * 0.5f, cy = cgs.glconfig.vidHeight * 0.5f;

    *x = cx + (p[0] - cg.predicted_player_state.origin[0]) / upp;
    *y = cy - (p[1] - cg.predicted_player_state.origin[1]) / upp;
    return *x >= 0 && *y >= 0 && *x < cgs.glconfig.vidWidth && *y < cgs.glconfig.vidHeight;
}

// over the page: him, the objectives, their names, the keys. True: the map is up (no HUD)
qboolean CG_Map_Draw2D(void)
{
    float       k, cx, cy, s, yaw;
    vec2_t      sc;
    int         i, n = 0, cur;
    char        line[256];
    const float back[4] = {0, 0, 0, 0.6f}, me[4] = {0.3f, 1, 0.4f, 1}, edge[4] = {0, 0, 0, 1};

    if (!mapOpen) {
        return qfalse;
    }
    k = cgs.glconfig.vidHeight / 720.0f;
    if (k < 1) {
        k = 1;
    }
    sc[0] = sc[1] = k;
    cx    = cgs.glconfig.vidWidth * 0.5f;
    cy    = cgs.glconfig.vidHeight * 0.5f;

    // the objectives the level gives a place, numbered as in the list
    cur = atoi(CG_ConfigString(CS_CURRENT_OBJECTIVE));
    for (i = 0; i < MAX_OBJECTIVES; i++) {
        const char *cs    = CG_ConfigString(CS_OBJECTIVES + i);
        int         flags = atoi(Info_ValueForKey(cs, "flags"));
        vec3_t      at;
        float       x, y;
        qboolean    done, now;

        if (!cs[0] || flags == OBJ_FLAG_NONE || (flags & OBJ_FLAG_HIDDEN)) {
            continue;
        }
        n++;
        if (sscanf(Info_ValueForKey(cs, "loc"), "%f %f %f", &at[0], &at[1], &at[2]) != 3
            || (!at[0] && !at[1] && !at[2])) {
            continue;
        }
        done = (flags & OBJ_FLAG_COMPLETED) != 0;
        now  = (i == cur || (flags & OBJ_FLAG_CURRENT)) && !done;
        {
            float c[4] = {done ? 0.55f : 1.0f, done ? 0.55f : now ? 0.85f : 0.75f, done ? 0.55f : now ? 0.2f : 0.45f, 1};
            float w     = (now ? 16 : 11) * k;
            qboolean on = Map_ToScreen(at, &x, &y);

            if (!on) {
                // off the page: at its edge, the way it lies
                float m = 20 * k;
                x = x < m ? m : x > cgs.glconfig.vidWidth - m ? cgs.glconfig.vidWidth - m : x;
                y = y < m ? m : y > cgs.glconfig.vidHeight - m ? cgs.glconfig.vidHeight - m : y;
            }
            Map_Box(x - w * 0.5f - k, y - w * 0.5f - k, w + 2 * k, w + 2 * k, edge);
            Map_Box(x - w * 0.5f, y - w * 0.5f, w, w, c);
            cgi.R_SetColor(c);
            Com_sprintf(line, sizeof(line), "%d", n);
            // (its number beside it, on the page's side: inward at the right edge)
            cgi.R_DrawString(cgs.media.objectiveFont, line,
                             (x > cgs.glconfig.vidWidth - 60 * k ? x - w - 14 * k : x + w) / k,
                             (y < 30 * k ? y + w * 0.5f : y - w) / k, -1, sc);
        }
    }

    // him: a dot, and a line of dots the way he faces
    yaw = DEG2RAD(cg.predicted_player_state.viewangles[YAW]);
    s   = 4 * k;
    Map_Box(cx - s - k, cy - s - k, 2 * s + 2 * k, 2 * s + 2 * k, edge);
    Map_Box(cx - s, cy - s, 2 * s, 2 * s, me);
    for (i = 1; i <= 5; i++) {
        float d = (6 + i * 4) * k, w = (6 - i * 0.7f) * k;
        float x = cx + cosf(yaw) * d, y = cy - sinf(yaw) * d;
        Map_Box(x - w * 0.5f, y - w * 0.5f, w, w, me);
    }

    // the list, and the keys
    {
        // (under the compass)
        float x = 20, y = 140, lh = 18;
        int   m = 0;
        float c[4] = {1, 0.85f, 0.4f, 1};

        Map_Box(10 * k, (y - 10) * k, 560 * k, (lh * (n + 2.5f) + 16) * k, back);
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, "MAP (north up)", x, y, -1, sc);
        for (i = 0; i < MAX_OBJECTIVES; i++) {
            const char *cs    = CG_ConfigString(CS_OBJECTIVES + i);
            int         flags = atoi(Info_ValueForKey(cs, "flags"));
            const char *text;
            vec3_t      at;

            if (!cs[0] || flags == OBJ_FLAG_NONE || (flags & OBJ_FLAG_HIDDEN)) {
                continue;
            }
            m++;
            text = cgi.LV_ConvertString(Info_ValueForKey(cs, "text"));
            Com_sprintf(line, sizeof(line), "%d  %s%s%s", m, text,
                        flags & OBJ_FLAG_COMPLETED ? "  (done)" : "",
                        sscanf(Info_ValueForKey(cs, "loc"), "%f %f %f", &at[0], &at[1], &at[2]) == 3
                                && (at[0] || at[1] || at[2])
                            ? ""
                            : "  (no place given)");
            for (char *p = line; *p; p++) {
                if (*p == '\n') {
                    *p = ' ';
                }
            }
            c[0] = c[1] = c[2] = flags & OBJ_FLAG_COMPLETED ? 0.6f : 0.95f;
            cgi.R_SetColor(c);
            cgi.R_DrawString(cgs.media.objectiveFont, line, x, y + lh * m, -1, sc);
        }
        c[0] = c[1] = c[2] = 0.8f;
        cgi.R_SetColor(c);
        cgi.R_DrawString(cgs.media.objectiveFont, "M: close     [ and ]: farther out, closer in", x, y + lh * (m + 1.5f), -1, sc);
    }
    cgi.R_SetColor(NULL);
    return qtrue;
}
