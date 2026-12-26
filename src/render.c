/*
** render.c - 描画
**
** 勇者: 頂点ごとに変形・ライティング・投影を 1 回だけ計算し、四角形を VDP1 へ送る。
**   VDP1 には Z バッファがないので、四角形を平均の深さで並べて奥から描く (並べ替えは Jo Engine)。
**   VDP1 には UV もないので、四角形ごとに専用のテクスチャを使う。明るさはグーローシェーディングで足し引きする。
** 影: 専用の粗いモデルを床へ投影し、網目 (メッシュ) で描く。
** 床: VDP2 の回転面 (RBG0)。ポリゴンを使わずに、画面いっぱいの床を遠近付きで出せる。
*/
#include <jo/jo.h>
#include <internal/vdp1_command_pipeline.h>     // __jo_vdp1_add_command()
#include "render.h"

#define MAX_VERTICES    (1000)
#define GOURAUD_SETS    (3)             // VDP1 が描画中のフレームの表を上書きしないように、交代で使う
#define NEAR_Z          METER(0.2)
#define FLOOR_SCALE     (4)             // 床の模様は 1m = 64 テクセル
#define FLOOR_SIZE      (64)
#define LINING_BIAS     METER(0.12)     // マントの裏地は、並べ替えでこれだけ奥の扱いにする
#define KEY_ARROW       (31000)         // 並べ替えの深さ。勇者 (最大 1 万くらい) より必ず奥
#define KEY_SHADOW      (30000)

typedef struct
{
    fx                  z;
    short               x;
    short               y;
    jo_color            color;
}                       screen_vertex;

static const vec3       to_light = {FXC(-0.3245), FXC(0.7211), FXC(0.6129)};

static screen_vertex    screen[MAX_VERTICES];
static unsigned short   texture_base;   // VDP1 VRAM の住所 / 8
static unsigned short   gouraud_base;
static int              gouraud_set;
static jo_palette       floor_palette;
static jo_color         grays[32];

static bool             init_floor(void)
{
    static unsigned char    texels[FLOOR_SIZE * FLOOR_SIZE];
    jo_img_8bits        img;
    int                 x;
    int                 y;

    jo_create_palette(&floor_palette);
    if (floor_palette.data == JO_NULL)
        return (false);
    floor_palette.data[0] = BACKGROUND_COLOR;
    floor_palette.data[1] = JO_COLOR_RGB(116, 124, 132);
    for (y = 0; y < FLOOR_SIZE; ++y)
        for (x = 0; x < FLOOR_SIZE; ++x)    // 50cm ごとの線
            texels[y * FLOOR_SIZE + x] = (x % (FLOOR_SIZE / 2) == 0 || y % (FLOOR_SIZE / 2) == 0) ? 2 : 1;
    img.width = FLOOR_SIZE;
    img.height = FLOOR_SIZE;
    img.data = texels;
    jo_enable_background_3d_plane(BACKGROUND_COLOR);
    jo_background_3d_plane_a_img(&img, floor_palette.id, true, false);
    jo_background_3d_plane_far_limit(3);
    return (true);
}

bool                    render_init(void)
{
    jo_img              img;
    int                 id;
    int                 i;

    if (hero_mesh.vertex_count > MAX_VERTICES || shadow_mesh.vertex_count > MAX_VERTICES)
        return (false);
    // 全部のテクスチャを 1 枚の細長い画像として、まとめて VRAM に送る
    img.width = 8;
    img.height = (unsigned short)(hero_texel_count / 8);
    img.data = (jo_color *)hero_texels;
    id = jo_sprite_add(&img);
    if (id < 0)
        return (false);
    texture_base = __jo_sprite_def[id].adr;
    gouraud_base = jo_3d_add_gouraud_tables(JO_NULL, GOURAUD_SETS * hero_mesh.quad_count);
    if (gouraud_base == 0)
        return (false);
    for (i = 0; i < 32; ++i)
        grays[i] = JO_COLOR_SATURN_RGB(i, i, i);
    jo_3d_perspective_angle(48);
    return (init_floor());
}

/** カメラの行列。Jo Engine は Y が下向きなので、世界の (x, y, z) を (x, -y, -z) として渡す */
static void             look_at(const vec3 eye, const vec3 target, const int scale)
{
    const jo_fixed      e[3] = {eye.x * scale, -eye.y * scale, -eye.z * scale};
    const jo_fixed      t[3] = {target.x * scale, -target.y * scale, -target.z * scale};

    __jo_3d_look_at(e, t, 0);
}

static void             draw_floor(const vec3 eye, const vec3 target, const vec3 position)
{
    jo_3d_push_matrix();
    {
        look_at(eye, target, FLOOR_SCALE);
        jo_3d_rotate_matrix_angle_x(0x4000);
        jo_3d_translate_matrix_fixed(-position.x * FLOOR_SCALE, position.z * FLOOR_SCALE, 0);
        jo_background_3d_plane_a_draw(true);
    }
    jo_3d_pop_matrix();
}

/** ボーンの影響を足し合わせて変形し、画面に投影する。行列はカメラから見たものなので、結果はそのまま画面の座標系 */
static void             transform(const mesh * const m, const mat * const view)
{
    const fx            focal = jo_3d_get_projection_distance();
    const mesh_influence    *inf;
    const mesh_vertex   *v;
    const mat           *b;
    fx                  x;
    fx                  y;
    fx                  z;
    fx                  k;
    int                 i;
    int                 n;

    inf = m->influences;
    v = m->vertices;
    for (i = 0; i < m->vertex_count; ++i, ++v)
    {
        b = &view[v->bone[0]];
        x = fx_dot4(b->m[0], &inf->x);
        y = fx_dot4(b->m[1], &inf->x);
        z = fx_dot4(b->m[2], &inf->x);
        ++inf;
        for (n = 1; n < v->count; ++n, ++inf)
        {
            b = &view[v->bone[n]];
            x += fx_dot4(b->m[0], &inf->x);
            y += fx_dot4(b->m[1], &inf->x);
            z += fx_dot4(b->m[2], &inf->x);
        }
        screen[i].z = z;
        if (z < NEAR_Z)
            continue;
        k = fx_div(focal, z);
        screen[i].x = (short)(JO_TV_WIDTH / 2 + jo_fixed_mult_to_int(x, k));
        screen[i].y = (short)(JO_TV_HEIGHT / 2 + jo_fixed_mult_to_int(y, k));
    }
}

/** 頂点の明るさ。法線を回す代わりに、光の向きをボーンから見た向きに直しておく (light) */
static void             shade(const vec3 * const light)
{
    const mesh_vertex   *v;
    fx                  d;
    int                 g;
    int                 i;

    v = hero_mesh.vertices;
    for (i = 0; i < hero_mesh.vertex_count; ++i, ++v)
    {
        // 16 でテクスチャのままの色。1 段で 8/255 ずつ変わる
        d = fx_dot3(&v->normal.x, &light[v->bone[0]].x);
        g = 15 + fx_floor(d > 0 ? d * 6 : d * 4);       // 陰の側は黒くつぶれないように弱める
        screen[i].color = grays[g];
    }
}

static __jo_force_inline bool   is_front(const screen_vertex * const a, const screen_vertex * const b,
                                         const screen_vertex * const c, const screen_vertex * const d)
{
    // 対角線の外積の符号で表裏を判定
    return ((c->x - a->x) * (d->y - b->y) - (c->y - a->y) * (d->x - b->x) < 0);
}

static __jo_force_inline void   set_points(jo_vdp1_command * const cmd, const screen_vertex * const a, const screen_vertex * const b,
                                           const screen_vertex * const c, const screen_vertex * const d)
{
    cmd->xa = a->x;
    cmd->ya = a->y;
    cmd->xb = b->x;
    cmd->yb = b->y;
    cmd->xc = c->x;
    cmd->yc = c->y;
    cmd->xd = d->x;
    cmd->yd = d->y;
}

static int              draw_hero(void)
{
    const screen_vertex *a;
    const screen_vertex *b;
    const screen_vertex *c;
    const screen_vertex *d;
    const mesh_quad     *q;
    volatile jo_color   *table;
    jo_vdp1_command     *cmd;
    unsigned short      grda;
    fx                  z;
    int                 drawn;
    int                 i;

    gouraud_set = (gouraud_set + 1) % GOURAUD_SETS;
    grda = (unsigned short)(gouraud_base + gouraud_set * hero_mesh.quad_count);
    drawn = 0;
    q = hero_mesh.quads;
    for (i = 0; i < hero_mesh.quad_count; ++i, ++q)
    {
        a = &screen[q->v[0]];
        b = &screen[q->v[1]];
        c = &screen[q->v[2]];
        d = &screen[q->v[3]];
        if (!is_front(a, b, c, d) || a->z < NEAR_Z || b->z < NEAR_Z || c->z < NEAR_Z || d->z < NEAR_Z)
            continue;
        z = a->z + b->z + c->z + d->z;
        if (i < hero_mesh.lining_count)     // 折れ目で、裏地が表地や体を突き抜けて見えるのを防ぐ
            z += 4 * LINING_BIAS;
        // 並べ替えに使われるのは整数部だけなので、合計を 16 倍して 1mm まで区別する
        if ((cmd = __jo_vdp1_add_command(z << 4)) == JO_NULL)
            break;
        table = (volatile jo_color *)(JO_VDP1_VRAM + JO_MULT_BY_8(grda));
        table[0] = a->color;
        table[1] = b->color;
        table[2] = c->color;
        table[3] = d->color;
        cmd->ctrl = JO_VDP1_CMD_DISTORTED_SPRITE;
        cmd->pmod = JO_VDP1_COLOR_CALC_GOURAUD | JO_VDP1_COLOR_MODE_RGB | JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE;
        cmd->colr = 0;
        cmd->srca = texture_base + q->texel;
        cmd->size = q->size;
        cmd->grda = grda;
        set_points(cmd, a, b, c, d);
        ++grda;
        ++drawn;
    }
    return (drawn);
}

static bool             add_polygon(const int key, const jo_color color, const int mode, const screen_vertex * const a,
                                    const screen_vertex * const b, const screen_vertex * const c, const screen_vertex * const d)
{
    jo_vdp1_command     *cmd;

    if ((cmd = __jo_vdp1_add_command(key << 16)) == JO_NULL)
        return (false);
    cmd->ctrl = JO_VDP1_CMD_POLYGON;
    cmd->pmod = mode | JO_VDP1_COLOR_MODE_RGB | JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE;
    cmd->colr = color;
    cmd->srca = 0;
    cmd->size = 0;
    cmd->grda = 0;
    set_points(cmd, a, b, c, d);
    return (true);
}

static void             draw_shadow(void)
{
    const screen_vertex *a;
    const screen_vertex *b;
    const screen_vertex *c;
    const screen_vertex *d;
    const mesh_quad     *q;
    int                 i;

    q = shadow_mesh.quads;
    for (i = 0; i < shadow_mesh.quad_count; ++i, ++q)
    {
        a = &screen[q->v[0]];
        b = &screen[q->v[1]];
        c = &screen[q->v[2]];
        d = &screen[q->v[3]];
        // 光に向いた面だけで影の形は埋まる
        if (!is_front(a, b, c, d) || a->z < NEAR_Z || b->z < NEAR_Z || c->z < NEAR_Z || d->z < NEAR_Z)
            continue;
        if (!add_polygon(KEY_SHADOW, JO_COLOR_RGB(64, 68, 76), JO_VDP1_MESH, a, b, c, d))
            return;
    }
}

/** 風の向きの矢印。いつも画面の左側、勇者の斜め後ろの床に出す */
static void             draw_arrow(const mat * const view, const vec3 dir, const fx level, const int camera_yaw)
{
    static const signed char    shape[7][2] = {{-1, 1}, {-1, -1}, {1, -1}, {1, 1}, {1, 4}, {1, -4}, {0, 0}};
    const fx            focal = jo_3d_get_projection_distance();
    const fx            length = METER(0.18) + fx_mul(METER(0.22), level);
    const vec3          left = v_mul(v3(-fx_cos(camera_yaw), 0, fx_sin(camera_yaw)), METER(1.1));
    const vec3          center = v_mad(left, v3(fx_sin(camera_yaw), 0, fx_cos(camera_yaw)), -METER(0.8));    // 下の説明文に重ならない所まで奥へ
    const vec3          side = v3(-dir.z, 0, dir.x);
    screen_vertex       p[7];
    vec3                w;
    fx                  k;
    int                 i;

    for (i = 0; i < 7; ++i)
    {
        w = v_mad(center, dir, i == 6 ? length + METER(0.2) : shape[i][0] * length);
        w = m_point(view, v_mad(w, side, shape[i][1] * METER(0.035)));
        if (w.z < NEAR_Z)
            return;
        k = fx_div(focal, w.z);
        p[i].x = (short)(JO_TV_WIDTH / 2 + jo_fixed_mult_to_int(w.x, k));
        p[i].y = (short)(JO_TV_HEIGHT / 2 + jo_fixed_mult_to_int(w.y, k));
    }
    add_polygon(KEY_ARROW, JO_COLOR_RGB(232, 240, 248), 0, &p[0], &p[1], &p[2], &p[3]);
    add_polygon(KEY_ARROW, JO_COLOR_RGB(232, 240, 248), 0, &p[4], &p[5], &p[6], &p[6]);
}

int                     render_draw(const camera * const cam, const mat * const bones, const int yaw, const vec3 position,
                                    const vec3 wind_dir, const fx wind_level)
{
    // 高さを光の向きに沿って 0 へつぶす行列
    static const mat    flatten = {{{FX1, FXC(0.3245 / 0.7211), 0, 0}, {0, 0, 0, 0}, {0, FXC(-0.6129 / 0.7211), FX1, 0}}};
    static mat          bone_view[HERO_BONES];
    static vec3         light[HERO_BONES];
    const fx            near = fx_clamp(fx_div(METER(3.4) - cam->distance, METER(2.1)), 0, FX1);
    const vec3          to_eye = v3(fx_mul(fx_sin(cam->yaw), fx_cos(cam->pitch)), fx_sin(cam->pitch), fx_mul(fx_cos(cam->yaw), fx_cos(cam->pitch)));
    const vec3          target = v3(0, METER(0.92) + fx_mul(METER(0.62), near), 0);     // 近づくほど顔のあたりを見る
    const vec3          eye = v_mad(target, to_eye, cam->distance);
    jo_fixed            j[12];
    mat                 view;
    mat                 root;
    mat                 root_view;
    vec3                l;
    int                 drawn;
    int                 i;

    draw_floor(eye, target, position);
    jo_3d_push_matrix();
    look_at(eye, target, 1);
    jo_3d_get_matrix(j);
    jo_3d_pop_matrix();
    for (i = 0; i < 3; ++i)     // Y と Z の向きを戻す
    {
        view.m[i][0] = j[i];
        view.m[i][1] = -j[3 + i];
        view.m[i][2] = -j[6 + i];
        view.m[i][3] = j[9 + i];
    }

    // 影
    m_yaw(&root, yaw, v3(0, 0, 0));
    m_mul(&root_view, &root, &flatten);
    m_mul(&root_view, &root_view, &view);
    for (i = 0; i < HERO_BONES; ++i)
        m_mul(&bone_view[i], &bones[i], &root_view);
    transform(&shadow_mesh, bone_view);
    draw_shadow();

    // 勇者。どこから見ても暗くなりすぎないように、光をカメラの側へ少し寄せる
    m_mul(&root_view, &root, &view);
    l = v_norm(v_mad(v_mul(to_light, FXC(0.75)), to_eye, FXC(0.5)));
    l = v3(v_dot(l, v3(root.m[0][0], root.m[1][0], root.m[2][0])), l.y, v_dot(l, v3(root.m[0][2], root.m[1][2], root.m[2][2])));
    for (i = 0; i < HERO_BONES; ++i)
    {
        const mat       *b = &bones[i];

        m_mul(&bone_view[i], b, &root_view);
        light[i] = v3(v_dot(l, v3(b->m[0][0], b->m[1][0], b->m[2][0])),
                      v_dot(l, v3(b->m[0][1], b->m[1][1], b->m[2][1])),
                      v_dot(l, v3(b->m[0][2], b->m[1][2], b->m[2][2])));
    }
    transform(&hero_mesh, bone_view);
    shade(light);
    drawn = draw_hero();
    if (wind_level > FXC(0.01))
        draw_arrow(&view, wind_dir, wind_level, cam->yaw);
    return (drawn);
}
