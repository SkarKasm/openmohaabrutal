/*
===========================================================================
cm_bodypart.h -- Brutal gore: which part of a man a round hits first.

The stock game tries two big balls at each of nineteen places in a fixed order (cm_trace_lbd.cpp), and
the first of the list a round touches is where he was hit, though it be behind another: the chest's
reached out past his shoulders, so most hits in the upper arm counted as the chest, and the neck's
reached down to his breastbone. Those balls still say whether he was hit at all; this says where: his
parts as capsules as thick as he is, the one the round comes to first.
===========================================================================
*/
#ifndef CM_BODYPART_H
#define CM_BODYPART_H

#include <math.h>

// the joints it wants
enum {
    BP_HEAD, BP_NECK, BP_SPINE2, BP_SPINE1, BP_SPINE, BP_PELVIS, BP_RUPPERARM, BP_LUPPERARM, BP_RTHIGH, BP_LTHIGH,
    BP_RFOREARM, BP_LFOREARM, BP_RCALF, BP_LCALF, BP_RHAND, BP_LHAND, BP_RFOOT, BP_LFOOT, BP_JOINTS
};

static const char *const bpJointNames[BP_JOINTS] = {
    "Bip01 Head", "Bip01 Neck", "Bip01 Spine2", "Bip01 Spine1", "Bip01 Spine", "Bip01 Pelvis", "Bip01 R UpperArm", "Bip01 L UpperArm",
    "Bip01 R Thigh", "Bip01 L Thigh", "Bip01 R Forearm", "Bip01 L Forearm", "Bip01 R Calf", "Bip01 L Calf", "Bip01 R Hand",
    "Bip01 L Hand", "Bip01 R Foot", "Bip01 L Foot"
};

// how far along the ray (from s, unit direction d) it goes into the capsule a-b; 1e9 if it misses,
// and then *miss is how far it passes from its skin
static float BP_Capsule(const float *s, const float *d, const float *a, const float *b, float r, float *miss)
{
    float ab[3], w[3], aa = 0, ad = 0, wa = 0, wd = 0, den, t, u, off = 0, sine;
    int   k, pass;

    for (k = 0; k < 3; k++) {
        ab[k] = b[k] - a[k];
        w[k]  = s[k] - a[k];
        aa += ab[k] * ab[k];
        ad += ab[k] * d[k];
        wa += w[k] * ab[k];
        wd += w[k] * d[k];
    }
    // the closest the two come to each other
    den = aa - ad * ad;
    u   = den > 1e-5f ? (wa - wd * ad) / den : 0;
    for (pass = 0; pass < 2; pass++) {
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        t = u * ad - wd;
        if (t < 0) {
            t = 0;
            u = aa > 1e-5f ? wa / aa : 0;
        }
    }
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    for (k = 0; k < 3; k++) {
        float q = w[k] + d[k] * t - ab[k] * u;
        off += q * q;
    }
    off = sqrtf(off);
    if (off > r) {
        *miss = off - r;
        return 1e9f;
    }
    *miss = 0;
    // (in through its side: longer in it the more along it the round goes, but no longer than it is)
    sine = aa > 1e-5f ? 1 - ad * ad / aa : 1;
    sine = sqrtf(sine > 0.05f ? sine : 0.05f);
    return t - sqrtf(r * r - off * off) / sine;
}

// from: outside him; dir: a unit vector. up: the way the head's bone points (to the crown), face: the way he faces.
// Returns the hit location (HITLOC_*, 1 for the helmet's), -1 if it passes further than slack from all of them.
// limbs 0: his arms and legs left out.
static int BP_Find(const float *from, const float *dir, const float j[BP_JOINTS][3], const float *up, const float *face,
                   float slack = 6, int limbs = 1)
{
    float side[3], hips[3], toes[3], best = 1e9f, near_ = 1e9f, l;
    int   k, found = -1, nearest = -1;

// (what follows the radius: the capsule's two ends)
#define BP_TRY(loc, rad, ...)                                 \
    {                                                         \
        float e_[6] = {__VA_ARGS__}, m_, t_;                  \
        t_ = BP_Capsule(from, dir, e_, e_ + 3, rad, &m_);     \
        if (t_ < best) {                                      \
            best  = t_;                                       \
            found = loc;                                      \
        }                                                     \
        if (m_ < near_) {                                     \
            near_   = m_;                                     \
            nearest = loc;                                    \
        }                                                     \
    }
#define BP_AT(p, u, s, f) j[p][0] + up[0] * (u) + side[0] * (s) + face[0] * (f), j[p][1] + up[1] * (u) + side[1] * (s) + face[1] * (f), \
                          j[p][2] + up[2] * (u) + side[2] * (s) + face[2] * (f)
#define BP_ON(p, v, s) j[p][0] + v[0] * (s), j[p][1] + v[1] * (s), j[p][2] + v[2] * (s)
#define BP_MIX(p, q, f, v, s) j[p][0] + (j[q][0] - j[p][0]) * (f) + v[0] * (s), j[p][1] + (j[q][1] - j[p][1]) * (f) + v[1] * (s), \
                              j[p][2] + (j[q][2] - j[p][2]) * (f) + v[2] * (s)

    for (k = 0, l = 0; k < 3; k++) {
        side[k] = j[BP_LUPPERARM][k] - j[BP_RUPPERARM][k];
        l += side[k] * side[k];
    }
    l = l > 1e-4f ? 1 / sqrtf(l) : 0;
    for (k = 0; k < 3; k++) {
        side[k] *= l;
    }
    for (k = 0, l = 0; k < 3; k++) {
        hips[k] = j[BP_LTHIGH][k] - j[BP_RTHIGH][k];
        l += hips[k] * hips[k];
    }
    l = l > 1e-4f ? 1 / sqrtf(l) : 0;
    for (k = 0; k < 3; k++) {
        hips[k] *= l;
    }
    // (the way he faces, level: across his hips, turned a quarter)
    toes[0] = hips[1];
    toes[1] = -hips[0];
    toes[2] = 0;

    BP_TRY(0, 4.4f, BP_AT(BP_HEAD, 4.9f, 0, 1.2f), BP_AT(BP_HEAD, 6.4f, 0, 0.8f))
    BP_TRY(2, 2.8f, BP_MIX(BP_NECK, BP_HEAD, 0.7f, side, 0), BP_MIX(BP_NECK, BP_HEAD, 1.0f, side, 0))
    for (k = -1; k <= 1; k++) {
        BP_TRY(3, k ? 4.5f : 5.4f, BP_MIX(BP_SPINE2, BP_NECK, 0.62f, side, k * 4.2f), BP_ON(BP_SPINE2, side, k * 3.6f))
        BP_TRY(4, k ? 4.6f : 5.4f, BP_ON(BP_SPINE2, side, k * 3.6f), BP_ON(BP_SPINE1, side, k * 3.4f))
        BP_TRY(5, k ? 4.6f : 5.4f, BP_ON(BP_SPINE1, side, k * 3.4f), BP_ON(BP_SPINE, hips, k * 3.4f))
        BP_TRY(6, k ? 4.8f : 5.4f, BP_ON(BP_SPINE, hips, k * 3.4f), BP_ON(BP_PELVIS, hips, k * 3.6f))
    }
    for (k = 0; k < 2 && limbs; k++) {
        BP_TRY(7 + k, 2.8f, BP_MIX(BP_RUPPERARM + k, BP_RFOREARM + k, 0.12f, side, 0), BP_AT(BP_RFOREARM + k, 0, 0, 0))
        BP_TRY(9 + k, 4.0f, BP_AT(BP_RTHIGH + k, 0, 0, 0), BP_AT(BP_RCALF + k, 0, 0, 0))
        BP_TRY(11 + k, 2.2f, BP_AT(BP_RFOREARM + k, 0, 0, 0), BP_AT(BP_RHAND + k, 0, 0, 0))
        BP_TRY(13 + k, 3.2f, BP_AT(BP_RCALF + k, 0, 0, 0), BP_AT(BP_RFOOT + k, 0, 0, 0))
        BP_TRY(15 + k, 2.2f, BP_AT(BP_RHAND + k, 0, 0, 0), BP_MIX(BP_RFOREARM + k, BP_RHAND + k, 1.42f, side, 0))
        BP_TRY(17 + k, 3.4f, BP_AT(BP_RFOOT + k, 0, 0, 0), BP_ON(BP_RFOOT + k, toes, 6.0f))
    }
    if (found >= 0) {
        return found;
    }
    return near_ < slack ? nearest : -1;
#undef BP_TRY
#undef BP_AT
#undef BP_ON
#undef BP_MIX
}

// A round into an arm, a hand or a leg that goes on into his skull or the spine in his neck: HITLOC_HEAD or HITLOC_NECK,
// else -1. Through the middle of them only, not the flesh round it.
static int BP_Behind(const float *from, const float *dir, const float j[BP_JOINTS][3], const float *up, const float *face)
{
    float a[3], b[3], miss, head, neck;
    int   k;

    for (k = 0; k < 3; k++) {
        a[k] = j[BP_HEAD][k] + up[k] * 4.0f + face[k] * 0.8f;
        b[k] = j[BP_HEAD][k] + up[k] * 6.4f + face[k] * 0.8f;
    }
    head = BP_Capsule(from, dir, a, b, 3.6f, &miss);
    for (k = 0; k < 3; k++) {
        a[k] = j[BP_NECK][k] + (j[BP_HEAD][k] - j[BP_NECK][k]) * 0.15f;
        b[k] = j[BP_HEAD][k];
    }
    neck = BP_Capsule(from, dir, a, b, 1.8f, &miss);
    if (head >= 1e8f && neck >= 1e8f) {
        return -1;
    }
    return head <= neck ? 0 : 2;
}

#endif
