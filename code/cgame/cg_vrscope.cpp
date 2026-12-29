/*
===========================================================================
Copyright (C) 2026 the OpenMoHAA team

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

/*
===============================================================================

Brutally MoHAA: picture-in-picture rifle scopes in a headset (vr_scopes)

A scoped rifle's scope shows, on its rear lens, what it sees: the world drawn again from the scope,
along the gun, at the rifle's own zoom (its tiki's "zoom": 20 or 30 degrees), into a texture
(renderer RDF_SCOPE, $scopeview), so it magnifies only inside the lens and the rest of the view stays
as it is. Where the scope sits on each rifle is found in its mesh: the highest run of the gun above
its bore, from its rear end to its front (VRS_Learn). Drawn only while an eye is near the lens.

===============================================================================
*/

#include "cg_local.h"
#include "../tiki/tiki_shared.h"

#include <math.h>
#include <string.h>

extern "C" qboolean CG_VRReload_GunPose(vec3_t o, vec3_t a[3], dtiki_t **tiki);

typedef struct {
    dtiki_t *tiki;
    qboolean ok;
    float    fov;
    // in the gun's model space, for the up being +z (0) or -z (1)
    vec3_t   rear[2], front[2];
    float    radius[2];
    float    score[2]; // how much of a scope that side has: its run along the gun by its points
} vrScope_t;

static vrScope_t vrScopes[8];
static cvar_t   *vr_scopes, *vr_scopeDebug;

static const struct {
    const char *name; // part of the model's path
    float       fov;  // its tiki's zoom
} vrScoped[] = {
    {"springfield", 20}, {"kar98sniper", 20}, {"fg42", 20}, {"g43", 30}, {"svt_rifle", 20}, {"l42a1", 20},
};

static float VRS_ScopedFov(const dtiki_t *tiki)
{
    char   lower[MAX_QPATH];
    size_t i;

    if (!tiki || !tiki->name) {
        return 0;
    }
    Q_strncpyz(lower, tiki->name, sizeof(lower));
    Q_strlwr(lower);
    for (i = 0; i < ARRAY_LEN(vrScoped); i++) {
        if (strstr(lower, vrScoped[i].name)) {
            return vrScoped[i].fov;
        }
    }
    return 0;
}

#define VRS_MAX_BONES 64
#define VRS_MAX_POINTS 12000

// the gun's mesh at rest, its points in its model space (scaled, as tags are)
static int VRS_Points(dtiki_t *tiki, vec3_t *pts, int max)
{
    static int   parents[VRS_MAX_BONES];
    static char  names[VRS_MAX_BONES * 32];
    static float bones[VRS_MAX_BONES * 12];
    int          nb, mesh, n = 0;

    nb = cgi.TIKI_GetSkeleton(tiki, ENTITYNUM_NONE, 1, VRS_MAX_BONES, parents, names, 32, bones);
    if (nb <= 0) {
        return 0;
    }
    for (mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t  *skel = cgi.Gore_GetSkel(tiki->mesh[mesh]);
        skelSurfaceGame_t *sf;
        int                s;

        if (!skel) {
            continue;
        }
        sf = skel->pSurfaces;
        for (s = 0; s < skel->numSurfaces && sf; s++, sf = sf->pNext) {
            byte *v = (byte *)sf->pVerts;
            int   j, k;
            for (j = 0; j < sf->numVerts && n < max; j++) {
                skeletorVertex_t *sv = (skeletorVertex_t *)v;
                skelWeight_t     *w  = (skelWeight_t *)(v + sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs);
                vec3_t            p  = {0, 0, 0};

                for (k = 0; k < sv->numWeights; k++, w++) {
                    int          b = w->boneIndex;
                    const float *m;
                    int          r;
                    if (mesh) {
                        b = cgi.Gore_GetLocalChannel(tiki, skel->pBones[w->boneIndex].channel);
                    }
                    if (b < 0 || b >= nb) {
                        continue;
                    }
                    m = bones + b * 12;
                    for (r = 0; r < 3; r++) {
                        p[r] += w->boneWeight * (m[9 + r] + w->offset[0] * m[0 + r] + w->offset[1] * m[3 + r] + w->offset[2] * m[6 + r]);
                    }
                }
                // (the skeleton is in the mesh's own units; tags, as the gun is placed, in the game's)
                VectorScale(p, tiki->load_scale > 0 ? tiki->load_scale : 1.0f, pts[n]);
                n++;
                v += sizeof(skeletorVertex_t) + sizeof(skeletorMorph_t) * sv->numMorphs + sizeof(skelWeight_t) * sv->numWeights;
            }
        }
    }
    return n;
}

/*
=================
VRS_Learn

The scope: of the gun's points, those near the top of the gun (up being +z or -z of its model) and
behind the muzzle; from their rearmost to their foremost along the bore, and the tube's middle
height a radius below the top.
=================
*/
static vrScope_t *VRS_Learn(dtiki_t *tiki)
{
    static vec3_t pts[VRS_MAX_POINTS];
    vrScope_t    *sc = NULL;
    refEntity_t   gun;
    orientation_t b;
    int           i, n, up, tag;
    float         fov = VRS_ScopedFov(tiki);

    for (i = 0; i < (int)ARRAY_LEN(vrScopes); i++) {
        if (vrScopes[i].tiki == tiki) {
            return vrScopes[i].ok ? &vrScopes[i] : NULL;
        }
        if (!vrScopes[i].tiki && !sc) {
            sc = &vrScopes[i];
        }
    }
    if (!sc) {
        sc = &vrScopes[0];
    }
    memset(sc, 0, sizeof(*sc));
    sc->tiki = tiki;
    if (fov <= 0 || (tag = cgi.Tag_NumForName(tiki, "tag_barrel")) < 0) {
        return NULL;
    }
    sc->fov = fov;
    memset(&gun, 0, sizeof(gun));
    gun.tiki                = tiki;
    gun.scale               = 1;
    gun.actionWeight        = 1;
    gun.frameInfo[0].weight = 1;
    gun.entityNumber        = ENTITYNUM_NONE;
    AxisClear(gun.axis);
    b = cgi.TIKI_Orientation(&gun, tag);
    n = VRS_Points(tiki, pts, VRS_MAX_POINTS);
    if (n < 16) {
        return NULL;
    }
    for (up = 0; up < 2; up++) {
        const float s = up ? -1.0f : 1.0f;
        float       top = -1e9f, xMin = 1e9f, xMax = -1e9f, yMin = 1e9f, yMax = -1e9f, len = 0, x0 = 1e9f;
        int         count = 0;

        // the bore runs along the model's x, through the muzzle
        for (i = 0; i < n; i++) {
            x0 = pts[i][0] < x0 ? pts[i][0] : x0;
        }
        len = b.origin[0] - x0;
        if (len < 5) {
            continue;
        }
        for (i = 0; i < n; i++) {
            const float h = s * (pts[i][2] - b.origin[2]);
            // not the muzzle's end of the barrel, not the butt
            if (pts[i][0] > b.origin[0] - 0.15f * len || pts[i][0] < x0 + 0.25f * len) {
                continue;
            }
            top = h > top ? h : top;
        }
        if (top < 0.8f) {
            continue;
        }
        for (i = 0; i < n; i++) {
            const float h = s * (pts[i][2] - b.origin[2]);
            if (pts[i][0] > b.origin[0] - 0.1f * len || pts[i][0] < x0 + 0.15f * len || h < top - 1.0f) {
                continue;
            }
            xMin = pts[i][0] < xMin ? pts[i][0] : xMin;
            xMax = pts[i][0] > xMax ? pts[i][0] : xMax;
            yMin = pts[i][1] < yMin ? pts[i][1] : yMin;
            yMax = pts[i][1] > yMax ? pts[i][1] : yMax;
            count++;
        }
        if (count < 8 || xMax - xMin < 2) {
            continue;
        }
        sc->score[up]  = (xMax - xMin) * count;
        sc->radius[up] = (yMax - yMin) * 0.5f;
        sc->radius[up] = sc->radius[up] < 0.4f ? 0.4f : sc->radius[up] > 1.2f ? 1.2f : sc->radius[up];
        VectorSet(sc->rear[up], xMin, (yMin + yMax) * 0.5f, b.origin[2] + s * (top - sc->radius[up]));
        VectorSet(sc->front[up], xMax, (yMin + yMax) * 0.5f, b.origin[2] + s * (top - sc->radius[up]));
        sc->ok = qtrue;
        if (vr_scopeDebug && vr_scopeDebug->integer) {
            cgi.Printf("VR scope %s (up %c): %d points, rear %.1f %.1f %.1f front %.1f radius %.2f, muzzle %.1f %.1f %.1f\n", tiki->name,
                       up ? '-' : '+', count, sc->rear[up][0], sc->rear[up][1], sc->rear[up][2], sc->front[up][0], sc->radius[up],
                       b.origin[0], b.origin[1], b.origin[2]);
        }
    }
    return sc->ok ? sc : NULL;
}

static void VRS_ToWorld(const vec3_t o, const vec3_t a[3], const vec3_t local, vec3_t out)
{
    int k;
    VectorCopy(o, out);
    for (k = 0; k < 3; k++) {
        VectorMA(out, local[k], a[k], out);
    }
}

/*
=================
CG_VRScope_Frame

Before the eye's own scene: the scope's view into its texture, then its lens over the scope's rear.
=================
*/
extern "C" void CG_VRScope_Frame(void)
{
    static qhandle_t lens;
    static int       lastRendered;
    vrScope_t       *sc;
    dtiki_t         *tiki;
    vec3_t           o, a[3], rear, front, head, headOff, fwd, upv, left, ang;
    float            baseYaw = 0;
    int              up, k;
    refdef_t         rd;
    polyVert_t       verts[24];

    if (!vr_scopes) {
        vr_scopes     = cgi.Cvar_Get("vr_scopes", "1", CVAR_ARCHIVE);
        vr_scopeDebug = cgi.Cvar_Get("vr_scopeDebug", "0", 0);
    }
    if (!vr_scopes->integer || !CG_VRReload_GunPose(o, a, &tiki) || !(sc = VRS_Learn(tiki))) {
        return;
    }
    // the side of the gun its scope is on: the one with the longer run of points above the bore
    up = sc->score[1] > sc->score[0] ? 1 : 0;
    VRS_ToWorld(o, a, sc->rear[up], rear);
    VRS_ToWorld(o, a, sc->front[up], front);
    VectorSubtract(front, rear, fwd);
    if (VectorNormalize(fwd) < 1) {
        return;
    }
    VectorScale(a[2], up ? -1.0f : 1.0f, upv);
    CrossProduct(upv, fwd, left);
    VectorNormalize(left);
    CrossProduct(fwd, left, upv);

    // only with an eye at the scope
    VectorCopy(cg.refdef.vieworg, head);
    if (cgi.VR_GetHeadOffset && cgi.VR_GetHeadOffset(headOff, &baseYaw)) {
        vec3_t yawAxis[3];
        VectorSet(ang, 0, cg.refdefViewAngles[YAW] - baseYaw, 0);
        AnglesToAxis(ang, yawAxis);
        for (k = 0; k < 3; k++) {
            VectorMA(head, headOff[k], yawAxis[k], head);
        }
    }
    if (Distance(head, rear) > (vr_scopeDebug->integer > 1 ? 200 : 16)) {
        return;
    }

    // what it sees: from just ahead of its front lens, at the rifle's zoom (once a frame, the
    // first eye; the second shows the same picture)
    if (lastRendered != cg.time || vr_scopeDebug->integer > 2) {
        lastRendered = cg.time;
        rd = cg.refdef;
        rd.x = rd.y = 0;
        rd.width = rd.height = 256 < cgs.glconfig.vidHeight ? 256 : cgs.glconfig.vidHeight;
        rd.fov_x = rd.fov_y = sc->fov;
        VectorMA(front, 2.0f, fwd, rd.vieworg);
        VectorCopy(fwd, rd.viewaxis[0]);
        VectorCopy(left, rd.viewaxis[1]);
        VectorCopy(upv, rd.viewaxis[2]);
        rd.rdflags |= RDF_SCOPE;
        cgi.R_RenderScene(&rd);
    }

    // the lens: a disc over the scope's rear end, the picture on it upright
    if (!lens) {
        lens = cgi.R_RegisterShader("brutalgore/scopelens");
    }
    for (k = 0; k < 20; k++) {
        const float t = k * (2.0f * M_PI / 20.0f), r = sc->radius[up] * 0.92f;
        vec3_t      at;
        VectorMA(rear, -0.15f, fwd, at);
        VectorMA(at, cosf(t) * r, left, at);
        VectorMA(at, sinf(t) * r, upv, at);
        VectorCopy(at, verts[k].xyz);
        // its right is the picture's right: the lens is seen from behind
        verts[k].st[0]       = 0.5f - 0.5f * cosf(t);
        verts[k].st[1]       = 0.5f + 0.5f * sinf(t);
        verts[k].modulate[0] = verts[k].modulate[1] = verts[k].modulate[2] = verts[k].modulate[3] = 255;
    }
    cgi.R_AddPolyToScene(lens, 20, verts, 0);
}
