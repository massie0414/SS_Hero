/* fx.c - 固定小数点の計算 (fx.h を参照) */
#include "fx.h"

/** 整数の平方根。最初の見当を桁数から決め、ニュートン法で詰める */
fx                  fx_sqrt(const fx x)
{
    unsigned int    v;
    int             shift;
    int             y;
    int             i;

    if (x <= 0)
        return (0);
    // v を [2^28, 2^30) に入れる。平方根は shift / 2 桁ずれる
    v = (unsigned int)x;
    shift = 0;
    if (v >= (1u << 30))
    {
        v >>= 2;
        shift = -2;
    }
    if (v < (1u << 14)) { v <<= 16; shift += 16; }
    if (v < (1u << 22)) { v <<= 8; shift += 8; }
    if (v < (1u << 26)) { v <<= 4; shift += 4; }
    if (v < (1u << 28)) { v <<= 2; shift += 2; }
    // y = sqrt(v * 2^16)。直線で近似 (誤差 5% 以内) してから 2 回で 20bit の精度になる
    y = (int)((v >> 8) + (v >> 9) - (v >> 11)) + 0x2B8000;
    for (i = 0; i < 2; ++i)
        y = (y + fx_div64((int)(v >> 16), v << 16, y)) >> 1;
    shift >>= 1;
    if (shift < 0)
        return (y << 1);
    if (shift & 8) y >>= 8;
    if (shift & 4) y >>= 4;
    if (shift & 2) y >>= 2;
    if (shift & 1) y >>= 1;
    return (y);
}

vec3                v_norm(const vec3 a)
{
    vec3            b;
    fx              l;
    int             m;

    // 短いベクトルは 2 乗すると桁が足りなくなるので、先に大きくする
    b = a;
    m = (a.x < 0 ? -a.x : a.x) | (a.y < 0 ? -a.y : a.y) | (a.z < 0 ? -a.z : a.z);
    if (m < FX1 / 4)
    {
        if (m < 4)
            return (v3(0, 0, 0));
        if (m < FX1 / 64)
            b = v3(a.x * 256, a.y * 256, a.z * 256);
        else
            b = v3(a.x * 16, a.y * 16, a.z * 16);
    }
    l = v_len(b);
    if (l < 16)
        return (v3(0, 0, 0));
    return (v3(fx_div(b.x, l), fx_div(b.y, l), fx_div(b.z, l)));
}

vec3                v_limit(const vec3 a, const fx max)
{
    fx              l;

    if (a.x < max / 2 && a.x > -max / 2 && a.y < max / 2 && a.y > -max / 2 && a.z < max / 2 && a.z > -max / 2)
        return (a);
    l = v_len(a);
    return (l > max ? v_mul(a, fx_div(max, l)) : a);
}

void                m_mul(mat * const out, const mat * const a, const mat * const b)
{
    fx              col[4][3];
    int             r;
    int             c;

    for (c = 0; c < 4; ++c)
        for (r = 0; r < 3; ++r)
            col[c][r] = a->m[r][c];
    for (r = 0; r < 3; ++r)
    {
        const fx    t = b->m[r][3];
        const fx    x = fx_dot3(b->m[r], col[0]);
        const fx    y = fx_dot3(b->m[r], col[1]);
        const fx    z = fx_dot3(b->m[r], col[2]);
        const fx    p = fx_dot3(b->m[r], col[3]) + t;

        out->m[r][0] = x;
        out->m[r][1] = y;
        out->m[r][2] = z;
        out->m[r][3] = p;
    }
}

void                m_inverse(mat * const out, const mat * const m)
{
    const vec3      p = m_pos(m);
    mat             r;
    int             i;
    int             j;

    for (i = 0; i < 3; ++i)
    {
        for (j = 0; j < 3; ++j)
            r.m[i][j] = m->m[j][i];
        r.m[i][3] = -fx_dot3(r.m[i], &p.x);
    }
    *out = r;
}

void                m_yaw(mat * const out, const int angle, const vec3 pos)
{
    const fx        s = fx_sin(angle);
    const fx        c = fx_cos(angle);
    const mat       r = {{{c, 0, s, pos.x}, {0, FX1, 0, pos.y}, {-s, 0, c, pos.z}}};

    *out = r;
}

void                m_from_to(mat * const out, const vec3 a, const vec3 b)
{
    fx              c;
    vec3            v;
    vec3            s;
    vec3            k;

    c = v_dot(a, b);
    v = v_cross(a, b);
    s = v;
    if (c < FXC(-0.999))    // 真逆のときは、直交する軸で半回転
    {
        v = v_norm(a.x < FXC(0.7) && a.x > FXC(-0.7) ? v_cross(a, v3(FX1, 0, 0)) : v_cross(a, v3(0, FX1, 0)));
        k = v3(v.x * 2, v.y * 2, v.z * 2);
        s = v3(0, 0, 0);
        c = -FX1;
    }
    else
        k = v_mul(v, fx_div(FX1, FX1 + c));
    out->m[0][0] = c + fx_mul(k.x, v.x);
    out->m[1][0] = fx_mul(k.x, v.y) + s.z;
    out->m[2][0] = fx_mul(k.x, v.z) - s.y;
    out->m[0][1] = fx_mul(k.x, v.y) - s.z;
    out->m[1][1] = c + fx_mul(k.y, v.y);
    out->m[2][1] = fx_mul(k.y, v.z) + s.x;
    out->m[0][2] = fx_mul(k.x, v.z) + s.y;
    out->m[1][2] = fx_mul(k.y, v.z) - s.x;
    out->m[2][2] = c + fx_mul(k.z, v.z);
    m_set_pos(out, v3(0, 0, 0));
}
