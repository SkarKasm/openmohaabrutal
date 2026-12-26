/*
===========================================================================
Brutally MoHAA: the player's own arms, reaching from his body's shoulders to the view model's hands.

This file is part of the OpenMoHAA source code and is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as published by the Free
Software Foundation; either version 2 of the License, or (at your option) any later version.
===========================================================================
*/
// Bones in gore's layout (12 floats: a 3x3 matrix by rows, p = m p' + t, then t), all in the
// body's own space. The view model has the same arm bones as the soldiers, by the same names, so
// an arm is the view model's, moved: its hand stays exactly where the view model has it, its
// shoulder goes to the body's, and the elbow bends to suit (cg_playerbody.cpp).
#pragma once

#include <math.h>
#include <string.h>

#define PA_NONE     0
#define PA_CLAVICLE 1
#define PA_UPPER    2
#define PA_FOREARM  3
#define PA_HAND     4   // the hand and all it carries
#define PA_SHOULDER 5   // the helper that turns the cloth at the shoulder
#define PA_SLEEVE   6   // the others along the arm (elbow and between)
#define PA_WRIST    7


typedef struct {
    int clavicle, upper, forearm, hand;
} paArm_t;

static float PA_Dot(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static float PA_Norm(float *v)
{
    float l = sqrtf(PA_Dot(v, v));
    if (l > 1e-6f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
    return l;
}

static void PA_Mul(const float *a, const float *b, float *out)
{
    float r[9];
    int   i, j;
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
        }
    }
    memcpy(out, r, sizeof(r));
}

static void PA_MulT(const float *a, const float *b, float *out) // a * transposed b
{
    float t[9] = {b[0], b[3], b[6], b[1], b[4], b[7], b[2], b[5], b[8]};
    PA_Mul(a, t, out);
}

static void PA_Turn(const float *m, const float *v, float *out)
{
    float r[3] = {PA_Dot(m, v), PA_Dot(m + 3, v), PA_Dot(m + 6, v)};
    memcpy(out, r, sizeof(r));
}

static void PA_AxisTurn(const float *axis, float angle, float *m)
{
    float s = sinf(angle), c = cosf(angle), t = 1 - c, x = axis[0], y = axis[1], z = axis[2];
    m[0] = t * x * x + c;
    m[1] = t * x * y - s * z;
    m[2] = t * x * z + s * y;
    m[3] = t * x * y + s * z;
    m[4] = t * y * y + c;
    m[5] = t * y * z - s * x;
    m[6] = t * x * z - s * y;
    m[7] = t * y * z + s * x;
    m[8] = t * z * z + c;
}

// the shortest turn from one direction to another (both of length 1)
static void PA_Between(const float *a, const float *b, float *m)
{
    float ax[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    float c = PA_Dot(a, b), s = PA_Norm(ax);
    if (s < 1e-5f) {
        if (c > 0) {
            static const float one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            memcpy(m, one, sizeof(one));
            return;
        }
        // straight back: about anything across it
        ax[0] = fabsf(a[0]) < 0.7f ? 1.0f : 0.0f;
        ax[1] = ax[0] > 0 ? 0.0f : 1.0f;
        ax[2] = 0;
        c     = PA_Dot(ax, a);
        ax[0] -= a[0] * c;
        ax[1] -= a[1] * c;
        ax[2] -= a[2] * c;
        PA_Norm(ax);
        PA_AxisTurn(ax, 3.14159265f, m);
        return;
    }
    PA_AxisTurn(ax, atan2f(s, c), m);
}

// part of the way from one turn to another
static void PA_Part(const float *a, const float *b, float part, float *out)
{
    float d[9], ax[3], c, s, m[9];
    PA_MulT(b, a, d);
    ax[0] = d[7] - d[5];
    ax[1] = d[2] - d[6];
    ax[2] = d[3] - d[1];
    s     = PA_Norm(ax) * 0.5f;
    c     = (d[0] + d[4] + d[8] - 1) * 0.5f;
    if (s < 1e-4f) {
        memmove(out, c > 0 || part < 0.5f ? a : b, sizeof(float) * 9);
        return;
    }
    PA_AxisTurn(ax, atan2f(s, c) * part, m);
    PA_Mul(m, a, out);
}

// what a bone below a collarbone is, by its name; hand: it hangs on the hand
static int PA_Kind(const char *name, int belowHand)
{
    if (strstr(name, "wrist")) {
        return PA_WRIST;
    }
    if (belowHand) {
        return PA_HAND;
    }
    if (strstr(name, "Clavicle")) {
        return PA_CLAVICLE;
    }
    if (strstr(name, "UpperArm")) {
        return PA_UPPER;
    }
    if (strstr(name, "Forearm")) {
        return PA_FOREARM;
    }
    if (!strcmp(name, "helper Lshoulder") || !strcmp(name, "helper Rshoulder")) {
        return PA_SHOULDER;
    }
    return PA_SLEEVE;
}

/*
=================
PA_Reach

pose: the body's, whole, its arm replaced. view: the view model's bones, in the body's space, by
the body's numbers (have: which of them it has). kind: PA_Kind of the bones of this arm, PA_NONE
for all others. side: outwards from the body, up: its up. false: no such arm, nothing changed.
=================
*/
static bool PA_Reach(
    float *pose, const float *view, const unsigned char *have, const unsigned char *kind, int numBones, const paArm_t *arm,
    const float *side, const float *up
)
{
    const float *vs, *ve, *vw;
    float        s[3], e[3], w[3], u0[3], f0[3], u1[3], f1[3], dir[3], pole[3], shift[3] = {0, 0, 0};
    float        l1, l2, d, reach, along, high, turnU[9], turnF[9], turnS[9], upper[9], clav[9], want[9], one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float        t[9], x0[3], x1[3];
    int          i, k;

    if (arm->clavicle < 0 || arm->upper < 0 || arm->forearm < 0 || arm->hand < 0 || !have[arm->upper] || !have[arm->forearm]
        || !have[arm->hand]) {
        return false;
    }
    vs = view + arm->upper * 12 + 9;
    ve = view + arm->forearm * 12 + 9;
    vw = view + arm->hand * 12 + 9;
    for (k = 0; k < 3; k++) {
        s[k]   = pose[arm->upper * 12 + 9 + k];
        w[k]   = vw[k];
        u0[k]  = ve[k] - vs[k];
        f0[k]  = vw[k] - ve[k];
        dir[k] = w[k] - s[k];
    }
    l1 = PA_Norm(u0);
    l2 = PA_Norm(f0);
    if (l1 < 1 || l2 < 1) {
        return false;
    }

    // the shoulder part of the way to where the view model has it: the arm then crosses the screen
    // much as the view model's own did
    {
        float to[3], far2;
        for (k = 0; k < 3; k++) {
            to[k] = vs[k] - s[k];
        }
        far2 = PA_Norm(to) * 0.4f;
        far2 = far2 > l1 * 0.3f ? l1 * 0.3f : far2;
        for (k = 0; k < 3; k++) {
            shift[k] = to[k] * far2;
            s[k] += shift[k];
            dir[k] = w[k] - s[k];
        }
    }
    d = PA_Norm(dir);

    // too far off: the shoulder comes forward with it, as it does, and only then the arm stretches
    reach = (l1 + l2) * 0.97f;
    if (d > reach) {
        float more = d - reach, most = l1 * 0.6f;
        more = more > most ? most : more;
        for (k = 0; k < 3; k++) {
            shift[k] += dir[k] * more;
            s[k] += dir[k] * more;
        }
        d -= more;
        if (d > reach) {
            l1 *= d / reach;
            l2 *= d / reach;
        }
    }
    if (d < (l1 + l2) * 0.2f) {
        d = (l1 + l2) * 0.2f; // (a hand at the shoulder: the elbow no sharper than this)
    }

    // the elbow: to the side the view model has it, and down and outwards as arms hang
    along = (d * d + l1 * l1 - l2 * l2) / (2 * d);
    high  = l1 * l1 - along * along;
    high  = high > 0 ? sqrtf(high) : 0;
    for (k = 0; k < 3; k++) {
        pole[k] = (ve[k] - 0.5f * (vs[k] + vw[k])) / l1 - 0.9f * up[k] + 0.15f * side[k];
    }
    {
        float c = PA_Dot(pole, dir);
        for (k = 0; k < 3; k++) {
            pole[k] -= dir[k] * c;
        }
        if (PA_Norm(pole) < 1e-3f) {
            c = PA_Dot(side, dir);
            for (k = 0; k < 3; k++) {
                pole[k] = side[k] - dir[k] * c;
            }
            PA_Norm(pole);
        }
    }
    for (k = 0; k < 3; k++) {
        e[k]  = s[k] + dir[k] * along + pole[k] * high;
        u1[k] = e[k] - s[k];
        f1[k] = w[k] - e[k];
    }
    PA_Norm(u1);
    PA_Norm(f1);
    PA_Between(u0, u1, turnU);
    PA_Between(f0, f1, turnF);
    PA_Mul(turnU, view + arm->upper * 12, upper);

    // the shoulder's helper: along the upper arm, turned about it half as the collarbone is
    // (skeletorbones.cpp skelBone_HoseRot, with the 0.54 all the soldiers have)
    memcpy(clav, pose + arm->clavicle * 12, sizeof(clav));
    for (k = 0; k < 3; k++) {
        x0[k] = clav[k * 3];
        x1[k] = upper[k * 3];
    }
    PA_Between(x0, x1, t);
    PA_Mul(t, clav, want);
    PA_Part(upper, want, 0.54f, want);

    memcpy(turnS, turnU, sizeof(turnS));
    for (i = 0; i < numBones; i++) {
        if (kind[i] == PA_SHOULDER && have[i]) {
            PA_MulT(want, view + i * 12, turnS);
        }
    }
    for (i = 0; i < numBones; i++) {
        const float *v = view + i * 12, *turn = one, *from = vw, *to = w;
        float       *p = pose + i * 12, off[3];

        if (kind[i] == PA_NONE) {
            continue;
        }
        if (kind[i] == PA_CLAVICLE) {
            for (k = 0; k < 3; k++) {
                p[9 + k] += shift[k];
            }
            continue;
        }
        if (!have[i]) {
            // (not one the view model has: shrunk into the wrist, where the view model's hand is)
            memset(p, 0, sizeof(float) * 9);
            memcpy(p + 9, w, sizeof(w));
            continue;
        }
        switch (kind[i]) {
        case PA_SHOULDER:
            turn = turnS;
            from = vs;
            to   = s;
            break;
        case PA_UPPER:
            turn = turnU;
            from = vs;
            to   = s;
            break;
        case PA_FOREARM:
            turn = turnF;
            from = ve;
            to   = e;
            break;
        case PA_SLEEVE:
            // it turns as the shoulder's or the upper arm does, by which half of it it is at
            {
                float near2 = 0;
                for (k = 0; k < 3; k++) {
                    near2 += (v[9 + k] - vs[k]) * u0[k];
                }
                if (near2 > l1 * 0.7f) {
                    turn = turnU;
                    from = ve;
                    to   = e;
                } else {
                    turn = turnS;
                    from = vs;
                    to   = s;
                }
            }
            break;
        case PA_WRIST:
            PA_Part(turnF, one, 0.5f, t);
            turn = t;
            break;
        }
        for (k = 0; k < 3; k++) {
            off[k] = v[9 + k] - from[k];
        }
        PA_Mul(turn, v, p);
        PA_Turn(turn, off, off);
        for (k = 0; k < 3; k++) {
            p[9 + k] = to[k] + off[k];
        }
    }
    return true;
}

// a soldier's sleeve is cut to be seen from afar: a little slimmer and shorter as he sees it
// himself, or it hides the hand (only as it is drawn)
static void PA_Slim(float *pose, const unsigned char *kind, int numBones)
{
    int i, k;
    for (i = 0; i < numBones; i++) {
        if (kind[i] == PA_FOREARM) {
            for (k = 0; k < 3; k++) {
                pose[i * 12 + k * 3] *= 0.94f;
                pose[i * 12 + k * 3 + 1] *= 0.84f;
                pose[i * 12 + k * 3 + 2] *= 0.84f;
            }
        }
    }
}
