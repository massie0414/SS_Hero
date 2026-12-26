/*
** cape_test.c - マントの物理を PC で確かめる (Jo Engine は不要)
**
**   gcc -O2 -Isrc tests/cape_test.c src/fx.c src/anim.c src/cape.c src/hero_data.c -o build/cape_test.exe -lm
*/
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "anim.h"
#include "cape.h"

static animator     anim;
static cape         cloth;
static mat          bones[HERO_BONES];
static int          yaw;
static vec3         at;
static int          failed;
static double       worst_length;       // 布の伸び (mm)
static double       worst_inside;       // 体へのめり込み (mm)
static double       worst_speed;        // 点の速さ (m/s)

static double       f(const fx x) { return (x / 65536.0 / UNIT); }
static double       dist(const vec3 a, const vec3 b) { return (sqrt(pow(f(a.x - b.x), 2) + pow(f(a.y - b.y), 2) + pow(f(a.z - b.z), 2))); }
static void         check(const char * const what, const double value, const double lo, const double hi)
{
    const int       ok = value >= lo && value <= hi;

    printf("%-4s %-44s %9.3f  (%g .. %g)\n", ok ? "ok" : "FAIL", what, value, lo, hi);
    failed += !ok;
}

static double       inside(const vec3 p)
{
    double          worst = 0;
    int             i;

    for (i = 0; i < CAPE_CAPSULES; ++i)
    {
        const vec3  a = cloth.cap[i].wa, b = cloth.cap[i].wab;
        const double abx = f(b.x), aby = f(b.y), abz = f(b.z), px = f(p.x - a.x), py = f(p.y - a.y), pz = f(p.z - a.z);
        double      t = (px * abx + py * aby + pz * abz) / (abx * abx + aby * aby + abz * abz);
        double      d;

        t = t < 0 ? 0 : t > 1 ? 1 : t;
        d = f(cloth.cap[i].r) - sqrt(pow(px - abx * t, 2) + pow(py - aby * t, 2) + pow(pz - abz * t, 2));
        worst = d > worst ? d : worst;
    }
    return (worst);
}

/** 1/30 秒ずつ進める */
static void         run(const double seconds, const int turn)
{
    vec3            last[CAPE_COLS];
    mat             root;
    int             n;
    int             k;
    int             i;

    for (n = 0; n < (int)(seconds * 30); ++n)
    {
        anim_update(&anim, FX1 / 30);
        anim_bones(&anim, bones);
        yaw += turn;
        at = v_mad(at, v3(fx_sin(yaw), 0, fx_cos(yaw)), fx_mul(METER(1.1) / 30, anim.walk));
        m_yaw(&root, yaw, at);
        for (k = 0; k < CAPE_COLS; ++k)
            last[k] = cloth.col[k].pos[CAPE_ROWS];
        cape_update(&cloth, 2, bones, &root);
        for (k = 0; k < CAPE_COLS; ++k)
        {
            if (n)
                worst_speed = fmax(worst_speed, dist(last[k], cloth.col[k].pos[CAPE_ROWS]) * 30);
            for (i = 1; i <= CAPE_ROWS; ++i)
            {
                worst_length = fmax(worst_length, 1000 * fabs(dist(cloth.col[k].pos[i], cloth.col[k].pos[i - 1]) - f(cloth.col[k].len[i - 1])));
                worst_inside = fmax(worst_inside, 1000 * inside(cloth.col[k].pos[i]));
            }
        }
    }
}

/** すその中央が、根元からどれだけ後ろ (背中側) にあるか (m) */
static double       tail_back(void)
{
    const vec3      d = v_sub(cloth.col[1].pos[CAPE_ROWS], cloth.col[1].pos[0]);

    return (-(f(d.x) * fx_sin(yaw) + f(d.z) * fx_cos(yaw)) / 65536.0);
}

int                 main(void)
{
    double          worst = 0;
    double          still;
    vec3            before;
    unsigned int    x;

    for (x = 1; x < 0x7fffffffu - x / 97; x += 1 + x / 97)
        worst = fmax(worst, fabs(fx_sqrt((fx)x) - sqrt(x * 65536.0)) / fmax(1, sqrt(x * 65536.0) / 65536));
    check("sqrt error (LSB)", worst, 0, 2);

    anim_init(&anim);
    cape_init(&cloth);
    run(4, 0);
    before = cloth.col[1].pos[CAPE_ROWS];
    run(0.5, 0);
    still = tail_back();
    check("idle: movement in 0.5 s (m)", dist(before, cloth.col[1].pos[CAPE_ROWS]), 0, 0.03);
    check("idle: tail behind the neck (m)", still, 0, 0.6);

    anim_play(&anim, ANIM_WALK);
    run(4, 0);
    check("walk: tail trails more than idle (m)", tail_back() - still, 0.02, 1);
    run(1, 65536 / 2 / 30);
    check("turn 180: fastest point (m/s)", worst_speed, 0.5, 8);
    anim_play(&anim, ANIM_IDLE);
    run(4, 0);

    cloth.wind_dir = v3(-fx_sin(yaw), 0, -fx_cos(yaw));     // 正面からの風
    cloth.wind_speed = METER(20);
    run(4, 0);
    check("strong wind: tail blown back (m)", tail_back() - still, 0.2, 1.3);
    cloth.wind_dir = v3(fx_sin(yaw), 0, fx_cos(yaw));       // 背中からの風。体に押しつけられる
    run(4, 0);
    check("wind from the back: tail (m)", tail_back() - still, -0.6, 0);
    cloth.wind_speed = 0;
    run(5, 0);
    check("back to rest (m)", tail_back() - still, -0.05, 0.05);

    check("cloth stretch (mm)", worst_length, 0, 1);
    check("cloth inside the body (mm)", worst_inside, 0, 40);
    printf(failed ? "%d FAILED\n" : "all passed\n", failed);
    return (failed != 0);
}
