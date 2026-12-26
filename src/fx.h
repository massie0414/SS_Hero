/*
** fx.h - 固定小数点 (16.16) の計算と、ベクトル・行列
**
** SH-2 には FPU がないので、小数はすべて固定小数点で扱う。
** 長さの単位は 1m = 16.0 (UNIT)。2 乗しても桁があふれず、細かい動きの精度も足りる大きさにしてある。
** Jo Engine に依存しないので、PC の gcc でもコンパイルできる (tests/cape_test.c)。
*/
#ifndef FX_H
# define FX_H

typedef int                 fx;

# define FX1                (65536)
# define FXC(X)             ((fx)((X) * 65536.0 + ((X) < 0 ? -0.5 : 0.5)))   // 定数専用
# define UNIT               (16)
# define METER(X)           FXC((X) * UNIT)
# define FX_INLINE          static inline __attribute__((always_inline))

extern const int            sine_table[1024 + 256];

typedef struct { fx x, y, z; }      vec3;
/** 回転 + 移動。m[行][列]、4 列目が位置。拡大縮小は扱わない */
typedef struct { fx m[3][4]; }      mat;

FX_INLINE fx        fx_mul(const fx a, const fx b) { return ((fx)(((long long)a * b) >> 16)); }
FX_INLINE fx        fx_clamp(const fx x, const fx lo, const fx hi) { return (x < lo ? lo : (x > hi ? hi : x)); }
FX_INLINE int       fx_floor(const fx x) { return (x >> 16); }
/** 角度は 1 周 = 65536 */
FX_INLINE fx        fx_sin(const int angle) { return (sine_table[(angle & 0xffff) >> 6]); }
FX_INLINE fx        fx_cos(const int angle) { return (sine_table[((angle & 0xffff) >> 6) + 256]); }

/** (high * 2^32 + low) / d。SH-2 の除算器なら 39 サイクル。商は 32bit に収まること */
FX_INLINE int       fx_div64(const int high, const unsigned int low, const int d)
{
# ifdef __sh__
    *(volatile int *)0xFFFFFF00 = d;
    *(volatile int *)0xFFFFFF10 = high;
    *(volatile int *)0xFFFFFF14 = (int)low;
    return (*(volatile int *)0xFFFFFF14);
# else
    return ((int)((long long)(((unsigned long long)(unsigned int)high << 32) | low) / d));
# endif
}
FX_INLINE fx        fx_div(const fx a, const fx b) { return (fx_div64(a >> 16, (unsigned int)a << 16, b)); }

/** 3 要素の内積。積和命令 (mac.l) を使い、64bit で足してから桁をそろえる */
FX_INLINE fx        fx_dot3(const fx * a, const fx * b)
{
# ifdef __sh__
    fx              high;
    fx              low;

    __asm__ ("clrmac\n\tmac.l @%2+, @%3+\n\tmac.l @%2+, @%3+\n\tmac.l @%2+, @%3+\n\t"
             "sts mach, %0\n\tsts macl, %1\n\txtrct %0, %1"
             : "=&r" (high), "=&r" (low), "+r" (a), "+r" (b)
             : "m" (*(const fx (*)[3])a), "m" (*(const fx (*)[3])b) : "mach", "macl");
    return (low);
# else
    return ((fx)(((long long)a[0] * b[0] + (long long)a[1] * b[1] + (long long)a[2] * b[2]) >> 16));
# endif
}
/** 4 要素の内積 */
FX_INLINE fx        fx_dot4(const fx * a, const fx * b)
{
# ifdef __sh__
    fx              high;
    fx              low;

    __asm__ ("clrmac\n\tmac.l @%2+, @%3+\n\tmac.l @%2+, @%3+\n\tmac.l @%2+, @%3+\n\tmac.l @%2+, @%3+\n\t"
             "sts mach, %0\n\tsts macl, %1\n\txtrct %0, %1"
             : "=&r" (high), "=&r" (low), "+r" (a), "+r" (b)
             : "m" (*(const fx (*)[4])a), "m" (*(const fx (*)[4])b) : "mach", "macl");
    return (low);
# else
    return ((fx)(((long long)a[0] * b[0] + (long long)a[1] * b[1] + (long long)a[2] * b[2] + (long long)a[3] * b[3]) >> 16));
# endif
}

fx                  fx_sqrt(const fx x);
vec3                v_norm(const vec3 a);
/** 長さが max を超えていたら max に縮める */
vec3                v_limit(const vec3 a, const fx max);

FX_INLINE vec3      v3(const fx x, const fx y, const fx z) { const vec3 v = {x, y, z}; return (v); }
FX_INLINE vec3      v_add(const vec3 a, const vec3 b) { return (v3(a.x + b.x, a.y + b.y, a.z + b.z)); }
FX_INLINE vec3      v_sub(const vec3 a, const vec3 b) { return (v3(a.x - b.x, a.y - b.y, a.z - b.z)); }
FX_INLINE vec3      v_mul(const vec3 a, const fx s) { return (v3(fx_mul(a.x, s), fx_mul(a.y, s), fx_mul(a.z, s))); }
/** a + b * s */
FX_INLINE vec3      v_mad(const vec3 a, const vec3 b, const fx s) { return (v_add(a, v_mul(b, s))); }
FX_INLINE vec3      v_half(const vec3 a) { return (v3(a.x >> 1, a.y >> 1, a.z >> 1)); }
FX_INLINE fx        v_dot(const vec3 a, const vec3 b) { return (fx_dot3(&a.x, &b.x)); }
FX_INLINE vec3      v_cross(const vec3 a, const vec3 b)
{
    return (v3((fx)(((long long)a.y * b.z - (long long)a.z * b.y) >> 16),
               (fx)(((long long)a.z * b.x - (long long)a.x * b.z) >> 16),
               (fx)(((long long)a.x * b.y - (long long)a.y * b.x) >> 16)));
}
FX_INLINE fx        v_len(const vec3 a) { return (fx_sqrt(v_dot(a, a))); }

/** 向きだけ変える / 位置も変える */
FX_INLINE vec3      m_dir(const mat * const m, const vec3 v)
{
    return (v3(fx_dot3(m->m[0], &v.x), fx_dot3(m->m[1], &v.x), fx_dot3(m->m[2], &v.x)));
}
FX_INLINE vec3      m_pos(const mat * const m) { return (v3(m->m[0][3], m->m[1][3], m->m[2][3])); }
FX_INLINE vec3      m_point(const mat * const m, const vec3 v) { return (v_add(m_dir(m, v), m_pos(m))); }
FX_INLINE void      m_set_pos(mat * const m, const vec3 p) { m->m[0][3] = p.x; m->m[1][3] = p.y; m->m[2][3] = p.z; }

/** 先に a、次に b を適用する行列 */
void                m_mul(mat * const out, const mat * const a, const mat * const b);
/** 回転 + 移動の逆 */
void                m_inverse(mat * const out, const mat * const m);
/** 縦軸まわりの回転 */
void                m_yaw(mat * const out, const int angle, const vec3 pos);
/** 向き a を向き b に重ねる最短の回転 (a, b は長さ 1)。三角関数はいらない */
void                m_from_to(mat * const out, const vec3 a, const vec3 b);

#endif
