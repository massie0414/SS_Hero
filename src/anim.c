/* anim.c - 動きの再生と切り替え (DX12 版 Animation.h に対応) */
#include "anim.h"

#define CLIP_FPS        (24)
#define FADE_SECONDS    FXC(0.25)

int                 find_bone(const char * const name)
{
    int             i;
    int             k;

    for (i = 0; i < HERO_BONES; ++i)
    {
        for (k = 0; k < 16 && hero_bones[i].name[k] == name[k]; ++k)
            if (name[k] == 0)
                return (i);
    }
    return (0);
}

/** 2 つの姿勢の間をとる。長さのずれは m_quat() で打ち消すので、ここでは正規化しない */
static void         mix_frames(model_frame * const out, const model_frame * const a, const model_frame * const b, const fx t)
{
    const int       w = t >> 2;     // 14bit
    const int       u = 16384 - w;
    int             i;

    out->hip = v_mad(a->hip, v_sub(b->hip, a->hip), t);
    for (i = 0; i < HERO_BONES; ++i)
    {
        const quat16    *p = &a->rot[i];
        const quat16    *q = &b->rot[i];
        const int       s = p->x * q->x + p->y * q->y + p->z * q->z + p->w * q->w < 0 ? -w : w;

        out->rot[i].x = (short)((p->x * u + q->x * s) >> 14);
        out->rot[i].y = (short)((p->y * u + q->y * s) >> 14);
        out->rot[i].z = (short)((p->z * u + q->z * s) >> 14);
        out->rot[i].w = (short)((p->w * u + q->w * s) >> 14);
    }
}

static fx           clip_length(const anim_id clip)
{
    return ((hero_clips[clip].frame_count - 1) * (FX1 / CLIP_FPS));
}

static void         sample(const animator * const a, model_frame * const out)
{
    const model_clip    *c = &hero_clips[a->clip];
    const fx            f = a->time * CLIP_FPS;
    int                 i;

    i = fx_floor(f);
    if (i > c->frame_count - 2)
        i = c->frame_count - 2;
    mix_frames(out, &c->frames[i], &c->frames[i + 1], fx_clamp(f - (i << 16), 0, FX1));
}

void                anim_init(animator * const a)
{
    a->clip = ANIM_IDLE;
    a->time = 0;
    a->fade = FX1;
    a->walk = 0;
    a->from_walk = 0;
    sample(a, &a->current);
}

void                anim_play(animator * const a, const anim_id clip)
{
    if (clip == a->clip && clip != ANIM_WAVE)   // 手を振るだけは、途中でもやり直せる
        return;
    a->from = a->current;
    a->from_walk = a->walk;
    a->clip = clip;
    a->time = 0;
    a->fade = 0;
}

void                anim_update(animator * const a, const fx dt)
{
    const fx        to_walk = a->clip == ANIM_WALK ? FX1 : 0;
    fx              u;

    a->time += dt;
    if (a->clip == ANIM_WAVE && a->time >= clip_length(ANIM_WAVE) - FADE_SECONDS)
        anim_play(a, ANIM_IDLE);                // 1 回振ったら待機へ戻る
    while (a->time >= clip_length(a->clip))
        a->time -= clip_length(a->clip);
    a->fade += dt * 4;                          // dt / FADE_SECONDS
    if (a->fade >= FX1)
    {
        a->fade = FX1;
        a->walk = to_walk;
        sample(a, &a->current);
        return;
    }
    sample(a, &a->current);
    u = fx_mul(fx_mul(a->fade, a->fade), 3 * FX1 - 2 * a->fade);
    mix_frames(&a->current, &a->from, &a->current, u);
    a->walk = a->from_walk + fx_mul(to_walk - a->from_walk, u);
}

/** 向き + 位置を行列にする。長さが 1 でなくてもよい (2 / 長さの 2 乗 をかける) */
static void         m_quat(mat * const out, const quat16 * const q, const vec3 pos)
{
    const int       n = q->x * q->x + q->y * q->y + q->z * q->z + q->w * q->w;
    const int       k = fx_div64(1 << 17, 0, n);        // 2^49 / n。(積 * k) >> 32 で 16.16 の 2 * 積 / n になる
#define PROD(A, B)  ((fx)(((long long)((A) * (B)) * k) >> 32))
    const fx        xx = PROD(q->x, q->x), yy = PROD(q->y, q->y), zz = PROD(q->z, q->z);
    const fx        xy = PROD(q->x, q->y), xz = PROD(q->x, q->z), yz = PROD(q->y, q->z);
    const fx        wx = PROD(q->w, q->x), wy = PROD(q->w, q->y), wz = PROD(q->w, q->z);
#undef PROD
    const mat       r = {{{FX1 - yy - zz, xy - wz, xz + wy, pos.x},
                          {xy + wz, FX1 - xx - zz, yz - wx, pos.y},
                          {xz - wy, yz + wx, FX1 - xx - yy, pos.z}}};

    *out = r;
}

void                anim_bones(const animator * const a, mat * const bones)
{
    mat             local;
    int             i;

    for (i = 0; i < HERO_BONES; ++i)
    {
        m_quat(&local, &a->current.rot[i], i ? hero_bones[i].offset : a->current.hip);
        if (hero_bones[i].parent < 0)
            bones[i] = local;
        else
            m_mul(&bones[i], &local, &bones[hero_bones[i].parent]);
    }
}
