/*
** main.c - セガサターン 揺れもの (マント) サンプル (Jo Engine)
**
** 起動すると自動デモ。何か操作すると手動に切り替わる。
**   左 / 右 : 勇者の向き    下 : 一気に振り向く    上 : 歩く / 止まる
**   A : 手を振る    B : マントの物理 ON / OFF    X : 風の強さ    Y : 風の向き
**   L / R : カメラを回す    C / Z : 寄る / 引く    START : 自動デモに戻る
**
** 座標系: X 左 (勇者から見て), Y 上, Z 勇者の正面。角度は 1 周 = 65536
*/
#include <jo/jo.h>
#include "anim.h"
#include "cape.h"
#include "render.h"

#define ANGLE(DEGREE)       ((int)((DEGREE) * 65536 / 360))
#define PER_SECOND(X)       ((X) / 60)              // 1/60 秒あたりの量
#define COUNT_OF(X)         ((int)(sizeof(X) / sizeof((X)[0])))

static const fx             wind_speeds[] = {0, METER(5), METER(11), METER(20)};
static const char *const    wind_names[] = {"OFF ", "LOW ", "MID ", "HIGH"};
static const char *const    anim_names[] = {"IDLE", "WAVE", "WALK"};
static const camera         first_camera = {ANGLE(140), ANGLE(7), METER(4.1)};

static animator             anim;
static cape                 cloth;
static mat                  bones[HERO_BONES];
static camera               cam;
static int                  yaw;
static int                  target_yaw;
static int                  wind_angle;
static vec3                 position;
static int                  wind;
static bool                 physics = true;
static bool                 demo = true;
static fx                   demo_time;
static unsigned int         demo_next;

static int                  approach(const int x, const int to, const int step)
{
    return (x + fx_clamp(to - x, -step, step));
}

static void                 set_physics(const bool on)
{
    physics = on;
    cape_reset(&cloth);
}

static void                 start_demo(void)
{
    demo = true;
    demo_time = 0;
    demo_next = 0;
    cam = first_camera;
    wind = 0;
    wind_angle = yaw + ANGLE(180);      // 風は最初、正面から吹く
    set_physics(true);
    anim_play(&anim, ANIM_IDLE);
}

/** 自動デモ。マントの反応がわかる順に見せる */
static void                 update_demo(const int ticks)
{
    static const struct
    {
        int                 at;         // 秒
        int                 event;
    }                       script[] = {{3, 1}, {8, 2}, {11, 3}, {14, 3}, {17, 4}, {19, 5}, {22, 6}, {25, 6}, {28, 7}, {33, 8}, {36, 0}};

    cam.yaw += ticks * PER_SECOND(ANGLE(12.6));
    demo_time += ticks * PER_SECOND(FX1);
    if (demo_time < script[demo_next].at * FX1)
        return;
    switch (script[demo_next++].event)
    {
        case 0: demo_time = 0; demo_next = 0; wind_angle = yaw + ANGLE(180); break;
        case 1: wind = 2; break;
        case 2: wind = 0; anim_play(&anim, ANIM_WALK); break;
        case 3: target_yaw += ANGLE(180); break;
        case 4: anim_play(&anim, ANIM_IDLE); break;
        case 5: wind = 3; anim_play(&anim, ANIM_WAVE); break;
        case 6: wind_angle += ANGLE(45); break;
        case 7: wind = 1; set_physics(false); break;    // 見比べ用
        case 8: wind = 0; set_physics(true); break;
    }
}

static void                 read_input(const int ticks)
{
    static const jo_gamepad_keys    keys[] = {JO_KEY_UP, JO_KEY_DOWN, JO_KEY_LEFT, JO_KEY_RIGHT, JO_KEY_A, JO_KEY_B, JO_KEY_C,
                                              JO_KEY_X, JO_KEY_Y, JO_KEY_Z, JO_KEY_L, JO_KEY_R};
    int                     i;

    if (!jo_is_pad1_available())
        return;
    if (jo_is_pad1_key_down(JO_KEY_START))
        start_demo();
    for (i = 0; demo && i < COUNT_OF(keys); ++i)
        if (jo_is_pad1_key_down(keys[i]))
        {
            demo = false;
            if (!physics)
                set_physics(true);
        }
    if (demo)
        return;

    if (jo_is_pad1_key_pressed(JO_KEY_LEFT))
        target_yaw = yaw -= ticks * PER_SECOND(ANGLE(240));
    if (jo_is_pad1_key_pressed(JO_KEY_RIGHT))
        target_yaw = yaw += ticks * PER_SECOND(ANGLE(240));
    if (jo_is_pad1_key_down(JO_KEY_DOWN))
        target_yaw += ANGLE(180);
    if (jo_is_pad1_key_down(JO_KEY_UP))
        anim_play(&anim, anim.clip == ANIM_WALK ? ANIM_IDLE : ANIM_WALK);
    if (jo_is_pad1_key_down(JO_KEY_A))
        anim_play(&anim, ANIM_WAVE);
    if (jo_is_pad1_key_down(JO_KEY_B))
        set_physics(!physics);
    if (jo_is_pad1_key_down(JO_KEY_X))
        wind = (wind + 1) % COUNT_OF(wind_speeds);
    if (jo_is_pad1_key_down(JO_KEY_Y))
        wind_angle += ANGLE(45);
    if (jo_is_pad1_key_pressed(JO_KEY_L))
        cam.yaw -= ticks * PER_SECOND(ANGLE(120));
    if (jo_is_pad1_key_pressed(JO_KEY_R))
        cam.yaw += ticks * PER_SECOND(ANGLE(120));
    if (jo_is_pad1_key_pressed(JO_KEY_C))
        cam.distance = fx_clamp(cam.distance - ticks * PER_SECOND(METER(2)), METER(1.5), METER(5.5));
    if (jo_is_pad1_key_pressed(JO_KEY_Z))
        cam.distance = fx_clamp(cam.distance + ticks * PER_SECOND(METER(2)), METER(1.5), METER(5.5));
}

static void                 update_hero(const int ticks)
{
    mat                     root;
    fx                      go;

    anim_update(&anim, ticks * PER_SECOND(FX1));
    anim_bones(&anim, bones);

    yaw = approach(yaw, target_yaw, ticks * PER_SECOND(ANGLE(540)));
    go = fx_mul(anim.walk, ticks * PER_SECOND(METER(1.1)));
    position = v_mad(position, v3(fx_sin(yaw), 0, fx_cos(yaw)), go);
    if (JO_ABS(position.x) > METER(50) || JO_ABS(position.z) > METER(50))
    {
        // 床の模様は 50cm ごとなので、50m ずらしても見た目は同じ
        const vec3          d = v3(position.x > METER(50) ? -METER(50) : (position.x < -METER(50) ? METER(50) : 0), 0,
                                   position.z > METER(50) ? -METER(50) : (position.z < -METER(50) ? METER(50) : 0));

        cape_shift(&cloth, d);
        position = v_add(position, d);
    }

    cloth.wind_dir = v3(fx_sin(wind_angle), 0, fx_cos(wind_angle));
    cloth.wind_speed = approach(cloth.wind_speed, wind_speeds[wind], ticks * PER_SECOND(METER(14)));    // 風は少しずつ変わる
    if (physics)
    {
        m_yaw(&root, yaw, position);
        cape_update(&cloth, ticks, bones, &root);
    }
}

static void                 draw_hud(const int drawn)
{
    static int              wait;
    unsigned int            hero_us = 0;
    unsigned int            render_us = 0;
    unsigned int            max;

    if (--wait > 0)         // 文字の描き直しは重いので、ときどきでよい
        return;
    wait = 8;
    jo_profile_get(JO_PROFILE_USER(0), &hero_us, &max);
    jo_profile_get(JO_PROFILE_USER(1), &render_us, &max);
    jo_printf(1, 1, "%s  WIND:%s  CAPE PHYSICS:%s", anim_names[anim.clip], wind_names[wind], physics ? "ON " : "OFF");
    // CPU 時間は「揺れもの + アニメーション」+「描画」
    jo_printf(1, 3, "%d/%d QUADS  %2dFPS  CPU%2d.%d+%2d.%dMS ", drawn, hero_mesh.quad_count, jo_core_get_fps(),
              hero_us / 1000, hero_us / 100 % 10, render_us / 1000, render_us / 100 % 10);
    jo_printf(1, 24, demo ? "                                      " : "A:WAVE B:PHYSICS X:WIND Y:WIND DIR    ");
    jo_printf(1, 26, demo ? "PRESS ANY BUTTON TO PLAY              " : "D-PAD:WALK/TURN L/R/C/Z:CAM START:DEMO");
}

static void                 frame(void)
{
    static unsigned int     last;
    const unsigned int      now = jo_core_get_vblank_count();
    const int               ticks = JO_MIN((int)(now - last), 6);   // 前のフレームからの時間 (1/60 秒単位)
    int                     drawn;

    last = now;
    read_input(ticks);
    if (demo)
        update_demo(ticks);
    jo_profile_begin(JO_PROFILE_USER(0));
    update_hero(ticks);
    jo_profile_end(JO_PROFILE_USER(0));
    jo_profile_begin(JO_PROFILE_USER(1));
    drawn = render_draw(&cam, bones, yaw, position, cloth.wind_dir, fx_div(cloth.wind_speed, wind_speeds[3]));
    jo_profile_end(JO_PROFILE_USER(1));
    draw_hud(drawn);
}

void                        jo_main(void)
{
    jo_core_init(BACKGROUND_COLOR);
    if (!render_init())
    {
        jo_core_error("Out of memory");
        return;
    }
    anim_init(&anim);
    cape_init(&cloth);
    start_demo();
    jo_core_add_callback(frame);
    jo_core_run();
}
