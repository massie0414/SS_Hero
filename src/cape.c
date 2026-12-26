/*
** cape.c - 揺れもの (マント) の物理。DX12 版 Cape.h をセガサターン向けに固定小数点で書き直したもの
**
** 布の全頂点ではなく、3 列 x 4 段のボーンの先端 12 点だけを動かす。
**   1. ベレ法で点を進める (重力・風・空気抵抗)
**   2. 制約をかける: 元の形へ戻す → 横幅を保つ → 曲がりすぎを防ぐ → 体に当てる → 長さを保つ
**   3. 点の位置に合わせてボーンを回す。布の頂点は、体と同じスキニングで付いてくる
**
** SH-2 で間に合うように、DX12 版の毎秒 90 回 x 4 反復を、毎秒 60 回 x 2 反復に減らしている。
** 1 回ごとに効く係数 (stiffness と damping) は、その分だけ強くして揺れ方をそろえてある。
*/
#include "cape.h"
#include "anim.h"

#define ITERATIONS      (2)
#define STEP            (FX1 / CAPE_STEPS_PER_SECOND)

/** 1 か所で曲がれる角度の上限。[0]: 根元 44.8 度、[1]: それより先 32 度 */
static const fx         cos_bend[2] = {FXC(0.70957), FXC(0.84805)};
static const fx         sin_bend[2] = {FXC(0.70463), FXC(0.52992)};

static void             rest_of(mat * const out, const int bone)
{
    m_inverse(out, &hero_bones[bone].inverse_bind);
}

/** "Left" + "Foot" のようなボーンを探し、番号と元の位置を返す */
static int              find_side_bone(const char * const side, const char * const part, vec3 * const pos)
{
    char                name[24];
    mat                 m;
    int                 n;
    int                 i;

    for (n = 0; side[n]; ++n)
        name[n] = side[n];
    for (i = 0; part[i]; ++i)
        name[n++] = part[i];
    name[n] = 0;
    n = find_bone(name);
    rest_of(&m, n);
    *pos = m_pos(&m);
    return (n);
}

static void             add_capsule(cape * const c, const int n, const int bone, const vec3 a, const vec3 b, const fx r)
{
    const mat           *inv = &hero_bones[bone].inverse_bind;
    vec3                ab;
    fx                  half;

    c->cap[n].bone = bone;
    c->cap[n].a = m_point(inv, a);
    c->cap[n].b = m_point(inv, b);
    c->cap[n].r = r;
    ab = v_sub(b, a);
    c->cap[n].inv_len2 = fx_div(FX1, v_dot(ab, ab));
    half = (v_len(ab) >> 1) + r;
    c->cap[n].bound2 = fx_mul(half, half);
}

void                    cape_init(cape * const c)
{
    static const char   *const sides[2] = {"Right", "Left"};
    char                name[8] = "Cape??";
    mat                 rest;
    int                 up;
    int                 k;
    int                 i;

    c->stiffness = FXC(0.36);       // DX12 版 0.12 x (90 x 4) / (60 x 2)
    c->damping = FXC(0.45);         // DX12 版 0.3 x 90 / 60
    c->gravity = FX1;
    c->air_drag = 2 * FX1;
    c->move_response = FXC(0.45);
    c->max_speed = METER(5);
    c->wind_turbulence = FXC(0.5);
    c->wind_dir = v3(0, 0, -FX1);
    c->wind_speed = 0;
    c->time = 0;
    c->ready = 0;

    c->chest = find_bone("Chest");
    for (k = 0; k < CAPE_COLS; ++k)
    {
        up = c->chest;
        for (i = 0; i < CAPE_ROWS; ++i)
        {
            const mat   *inv = &hero_bones[up].inverse_bind;

            name[4] = "LCR"[k];
            name[5] = (char)('1' + i);
            c->col[k].bone[i] = up = find_bone(name);
            rest_of(&rest, up);
            m_mul(&c->col[k].local[i], &rest, inv);
        }
        for (i = 0; i < CAPE_ROWS; ++i)     // 先端は 1 つ上と同じ長さとみなす
            c->col[k].child[i] = i + 1 < CAPE_ROWS ? m_pos(&c->col[k].local[i + 1]) : c->col[k].child[i - 1];
    }

    // 体は、線分に太さをつけた「カプセル」10 個で近似する
    for (k = 0; k < 2; ++k)
    {
        const fx        x = k ? METER(0.08) : METER(-0.08);
        vec3            hip;
        vec3            knee;
        vec3            foot;
        const int       upper = find_side_bone(sides[k], "UpperLeg", &hip);
        const int       lower = find_side_bone(sides[k], "LowerLeg", &knee);
        const int       feet = find_side_bone(sides[k], "Foot", &foot);

        add_capsule(c, k * 5 + 0, find_bone("Hips"), v3(x, METER(0.86), METER(-0.022)), v3(x, METER(1.1), METER(-0.022)), METER(0.135));
        add_capsule(c, k * 5 + 1, find_bone("Spine"), v3(x, METER(1.1), METER(-0.035)), v3(x, METER(1.3), METER(-0.075)), METER(0.125));
        add_capsule(c, k * 5 + 2, upper, hip, knee, METER(0.115));
        add_capsule(c, k * 5 + 3, lower, knee, foot, METER(0.11));
        add_capsule(c, k * 5 + 4, feet, foot, v_add(foot, v3(0, METER(-0.04), METER(-0.03))), METER(0.1));
    }
}

void                    cape_reset(cape * const c)
{
    c->ready = 0;
}

void                    cape_shift(cape * const c, const vec3 d)
{
    int                 k;
    int                 i;

    for (k = 0; k < CAPE_COLS; ++k)
        for (i = 0; i <= CAPE_ROWS; ++i)
        {
            c->col[k].pos[i] = v_add(c->col[k].pos[i], d);
            c->col[k].prev[i] = v_add(c->col[k].prev[i], d);
        }
    m_set_pos(&c->last_root, v_add(m_pos(&c->last_root), d));
}

/** なめらかに変わる乱数 (-1〜1)。x, y は正の数 */
static fx               gradient(const int x, const int y, const fx dx, const fx dy)
{
    unsigned int        h;

    h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h &= 0xffff0000u;                       // 上の 16bit を角度として使う
    h >>= 16;
    return (fx_mul(fx_cos((int)h), dx) + fx_mul(fx_sin((int)h), dy));
}

static fx               fade_curve(const fx t)
{
    return (fx_mul(fx_mul(fx_mul(t, t), t), fx_mul(t, 6 * t - 15 * FX1) + 10 * FX1));
}

static fx               noise(const fx x, const fx y)
{
    const int           ix = fx_floor(x);
    const int           iy = fx_floor(y);
    const fx            u = x & 0xffff;
    const fx            v = y & 0xffff;
    const fx            fu = fade_curve(u);
    fx                  a;
    fx                  b;

    a = gradient(ix, iy, u, v);
    a += fx_mul(gradient(ix + 1, iy, u - FX1, v) - a, fu);
    b = gradient(ix, iy + 1, u, v - FX1);
    b += fx_mul(gradient(ix + 1, iy + 1, u - FX1, v - FX1) - b, fu);
    return (fx_clamp(fx_mul(FXC(1.4), a + fx_mul(b - a, fade_curve(v))), -FX1, FX1));
}

/** 体の中に入った点を背中側へ押し出す距離 */
static fx               push_out(const cape * const c, const vec3 p, const vec3 back)
{
    vec3                q;
    vec3                d;
    fx                  moved;
    fx                  t;
    fx                  b;
    fx                  h;
    int                 i;

    moved = 0;
    q = p;
    for (i = 0; i < CAPE_CAPSULES; ++i)
    {
        // ほとんどの組は遠いので、球で大まかに調べて先に除く
        d = v_sub(q, c->cap[i].center);
        if (v_dot(d, d) >= c->cap[i].bound2)
            continue;
        d = v_sub(q, c->cap[i].wa);
        t = fx_clamp(fx_mul(v_dot(d, c->cap[i].wab), c->cap[i].inv_len2), 0, FX1);
        d = v_mad(d, c->cap[i].wab, -t);
        h = fx_mul(c->cap[i].r, c->cap[i].r) - v_dot(d, d);
        if (h <= 0)
            continue;
        b = v_dot(d, back);
        moved += fx_sqrt(h + fx_mul(b, b)) - b;     // 半径^2 - 横のずれ^2
        q = v_mad(p, back, moved);
    }
    return (moved);
}

static void             collide(cape * const c, const vec3 back, const vec3 origin)
{
    vec3                *p;
    vec3                *q;
    fx                  m;
    int                 i;
    int                 k;

    for (i = 1; i <= CAPE_ROWS; ++i)
        for (k = 0; k < CAPE_COLS; ++k)
        {
            p = c->col[k].pos;
            m = push_out(c, p[i], back);
            if (m)
                p[i] = v_mad(p[i], back, m);
            // 点と点の間でも体に当てる
            m = push_out(c, v_half(v_add(p[i], p[i - 1])), back);
            if (m)
            {
                p[i] = v_mad(p[i], back, i > 1 ? m : 2 * m);
                if (i > 1)
                    p[i - 1] = v_mad(p[i - 1], back, m);
            }
            if (k + 1 < CAPE_COLS)
            {
                q = c->col[k + 1].pos;
                m = push_out(c, v_half(v_add(p[i], q[i])), back);
                if (m)
                {
                    p[i] = v_mad(p[i], back, m);
                    q[i] = v_mad(q[i], back, m);
                }
            }
            m = -v_dot(v_sub(p[i], origin), back);      // 体の前へは回り込ませない
            if (m > 0)
                p[i] = v_mad(p[i], back, m);
        }
}

static void             integrate(cape * const c, const vec3 back)
{
    const vec3          side = v3(c->wind_dir.z, 0, -c->wind_dir.x);    // 上向き x 風向き
    const fx            tb = c->wind_turbulence;
    const fx            keep = FX1 - fx_mul(c->damping, FXC(0.12));
    vec3                vel;
    vec3                wind;
    vec3                n;
    vec3                rel;
    vec3                acc;
    fx                  g1;
    fx                  g2;
    int                 k;
    int                 i;

    for (k = 0; k < CAPE_COLS; ++k)
    {
        vec3            *p = c->col[k].pos;
        const vec3      *l = c->col[k ? k - 1 : 0].pos;
        const vec3      *r = c->col[k + 1 < CAPE_COLS ? k + 1 : k].pos;

        for (i = 1; i <= CAPE_ROWS; ++i)
        {
            vel = v_sub(p[i], c->col[k].prev[i]);
            vel = v_limit(v3(vel.x * CAPE_STEPS_PER_SECOND, vel.y * CAPE_STEPS_PER_SECOND, vel.z * CAPE_STEPS_PER_SECOND), c->max_speed);
            wind = v3(0, 0, 0);
            if (c->wind_speed > METER(0.01))
            {
                g1 = noise(fx_mul(c->time, FXC(1.3)) + k * FXC(0.35), FXC(3.1) + i * FXC(0.25));
                g2 = fx_mul(noise(fx_mul(c->time, FXC(2.1)) + k * FXC(0.6), FXC(17.7) + i * FXC(0.4)), tb);
                wind = v_mul(c->wind_dir, FX1 + fx_mul(fx_mul(tb, g1), FXC(1.2)));
                wind = v_mad(wind, side, g2 >> 1);
                wind.y += fx_mul(g2, FXC(0.15));
                wind = v_mul(wind, c->wind_speed);
            }
            // 布の面に正面から当たる空気ほど、強く押す
            n = v_norm(v_cross(v_sub(r[i], l[i]), v_sub(p[i < CAPE_ROWS ? i + 1 : i], p[i - 1])));
            if (n.x == 0 && n.y == 0 && n.z == 0)
                n = back;
            rel = v_sub(wind, vel);
            acc = v_mad(v_mul(rel, FXC(0.3)), n, fx_mul(FXC(0.7), v_dot(rel, n)));
            acc = v_mul(acc, c->air_drag);
            acc.y -= fx_mul(METER(9.81), c->gravity);
            acc = v_limit(acc, METER(60));
            vel = v_mad(v_mul(vel, keep), acc, STEP);
            c->col[k].prev[i] = p[i];
            p[i] = v_mad(p[i], vel, STEP);
        }
    }
}

static void             constrain(cape * const c, const vec3 back, const vec3 origin)
{
    vec3                before[CAPE_COLS][CAPE_ROWS + 1];
    const fx            pull = fx_mul(c->stiffness, FXC(0.06));
    int                 k;
    int                 i;

    // 元の形へ戻ろうとする力。根元ほど強い
    for (k = 0; k < CAPE_COLS; ++k)
    {
        vec3            *p = c->col[k].pos;

        for (i = 1; i <= CAPE_ROWS; ++i)
        {
            const vec3  want = v_add(p[i - 1], c->col[k].rest[i]);

            p[i] = v_mad(p[i], v_sub(want, p[i]), fx_mul(pull, FXC(1.6) - i * (FX1 / CAPE_ROWS)));
        }
    }
    // 横の広がりを保つ
    for (k = 0; k + 1 < CAPE_COLS; ++k)
        for (i = 1; i <= CAPE_ROWS; ++i)
        {
            vec3        *a = &c->col[k].pos[i];
            vec3        *b = &c->col[k + 1].pos[i];
            vec3        d = v_sub(*b, *a);
            const fx    l = v_len(d);
            const fx    w = c->across[k][i];
            const fx    over = l - fx_clamp(l, fx_mul(w, FXC(0.8)), fx_mul(w, FXC(1.04)));

            if (over == 0 || l < 64)
                continue;
            d = v_mul(d, fx_div(over, l) >> 1);
            *a = v_add(*a, d);
            *b = v_sub(*b, d);
        }
    // 折れ曲がりすぎを防ぐ
    for (k = 0; k < CAPE_COLS; ++k)
    {
        vec3            *p = c->col[k].pos;
        mat             carried;
        mat             turn;

        for (i = 1; i <= CAPE_ROWS; ++i)
        {
            const int   lim = i > 1;
            const vec3  rest = v_norm(i > 1 ? m_dir(&carried, c->col[k].rest[i]) : c->col[k].rest[i]);
            vec3        d = v_norm(v_sub(p[i], p[i - 1]));
            const fx    cs = v_dot(rest, d);

            if (d.x == 0 && d.y == 0 && d.z == 0)
                d = rest;
            else if (cs < cos_bend[lim])        // 上限の角度まで戻す
                d = v_mad(v_mul(rest, cos_bend[lim]), v_norm(v_mad(d, rest, -cs)), sin_bend[lim]);
            p[i] = v_mad(p[i - 1], d, c->col[k].len[i - 1]);
            if (i == CAPE_ROWS)
                break;
            m_from_to(&turn, rest, d);
            if (i > 1)
                m_mul(&carried, &carried, &turn);
            else
                carried = turn;
        }
        for (i = 1; i <= CAPE_ROWS; ++i)
            before[k][i] = p[i];
    }
    collide(c, back, origin);
    for (k = 0; k < CAPE_COLS; ++k)
    {
        vec3            *p = c->col[k].pos;

        for (i = 1; i <= CAPE_ROWS; ++i)        // 体に押された分は勢いにしない
            c->col[k].prev[i] = v_mad(c->col[k].prev[i], v_sub(p[i], before[k][i]), FXC(0.9));
        for (i = 1; i <= CAPE_ROWS; ++i)
            p[i] = v_mad(p[i - 1], v_norm(v_sub(p[i], p[i - 1])), c->col[k].len[i - 1]);
    }
}

/** 物理がないときの点の位置と、今の体の位置を求める */
static void             follow_body(cape * const c, const mat * const bones, const mat * const chest, const mat * const root)
{
    mat                 m;
    int                 k;
    int                 i;

    for (k = 0; k < CAPE_COLS; ++k)
    {
        m = *chest;
        for (i = 0; i < CAPE_ROWS; ++i)
        {
            m_mul(&m, &c->col[k].local[i], &m);
            c->col[k].target[i] = m_pos(&m);
        }
        c->col[k].target[CAPE_ROWS] = m_point(&m, c->col[k].child[CAPE_ROWS - 1]);
        for (i = 1; i <= CAPE_ROWS; ++i)
            c->col[k].rest[i] = v_sub(c->col[k].target[i], c->col[k].target[i - 1]);
    }
    for (i = 0; i < CAPE_CAPSULES; ++i)
    {
        vec3            b;

        m_mul(&m, &bones[c->cap[i].bone], root);
        c->cap[i].wa = m_point(&m, c->cap[i].a);
        b = m_point(&m, c->cap[i].b);
        c->cap[i].wab = v_sub(b, c->cap[i].wa);
        c->cap[i].center = v_add(c->cap[i].wa, v_half(c->cap[i].wab));
    }
}

static void             start(cape * const c, const mat * const root)
{
    int                 k;
    int                 i;

    for (k = 0; k < CAPE_COLS; ++k)
        for (i = 0; i <= CAPE_ROWS; ++i)
        {
            c->col[k].pos[i] = c->col[k].prev[i] = c->col[k].target[i];
            if (i < CAPE_ROWS)
                c->col[k].len[i] = v_len(c->col[k].rest[i + 1]);
            if (k + 1 < CAPE_COLS)
                c->across[k][i] = v_len(v_sub(c->col[k + 1].target[i], c->col[k].target[i]));
        }
    c->last_root = *root;
    c->ready = 1;
}

void                    cape_update(cape * const c, const int steps, mat * const bones, const mat * const root)
{
    const vec3          back = v3(-root->m[0][2], -root->m[1][2], -root->m[2][2]);
    const vec3          origin = m_pos(root);
    vec3                from[CAPE_COLS];
    mat                 chest;
    mat                 inv;
    mat                 moved;
    int                 k;
    int                 i;
    int                 s;

    m_mul(&chest, &bones[c->chest], root);
    follow_body(c, bones, &chest, root);
    if (!c->ready)
        start(c, root);

    // move_response が 1 未満のときは、その分だけマントを体と一緒に運ぶ
    m_inverse(&inv, &c->last_root);
    m_mul(&moved, &inv, root);
    for (k = 0; k < CAPE_COLS; ++k)
        for (i = 1; i <= CAPE_ROWS; ++i)
        {
            vec3        *p = &c->col[k].pos[i];
            const vec3  d = v_mul(v_sub(m_point(&moved, *p), *p), FX1 - c->move_response);

            *p = v_add(*p, d);
            c->col[k].prev[i] = v_add(c->col[k].prev[i], d);
        }
    c->last_root = *root;

    for (k = 0; k < CAPE_COLS; ++k)
        from[k] = c->col[k].pos[0];
    for (s = 1; s <= steps; ++s)
    {
        for (k = 0; k < CAPE_COLS; ++k)         // 根元は体にくっついて動く
            c->col[k].pos[0] = v_mad(from[k], v_sub(c->col[k].target[0], from[k]), fx_div(s, steps));
        c->time += STEP;
        if (c->time >= 3600 * FX1)
            c->time -= 3600 * FX1;
        integrate(c, back);
        for (i = 0; i < ITERATIONS; ++i)
            constrain(c, back, origin);
    }

    // 計算した点の位置に合わせて、ボーンを回す
    m_inverse(&inv, root);
    for (k = 0; k < CAPE_COLS; ++k)
    {
        const vec3      shift = v_sub(c->col[k].target[0], c->col[k].pos[0]);
        mat             up = chest;

        for (i = 0; i < CAPE_ROWS; ++i)
        {
            mat         b;
            mat         turn;
            vec3        at;

            m_mul(&b, &c->col[k].local[i], &up);
            at = m_pos(&b);
            m_from_to(&turn, v_norm(m_dir(&b, c->col[k].child[i])), v_norm(v_sub(v_add(c->col[k].pos[i + 1], shift), at)));
            m_mul(&up, &b, &turn);
            m_set_pos(&up, at);
            m_mul(&bones[c->col[k].bone[i]], &up, &inv);
        }
    }
}
