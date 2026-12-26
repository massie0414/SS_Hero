/* cape.h - 揺れもの (マント) の物理 */
#ifndef CAPE_H
# define CAPE_H
# include "hero_data.h"

# define CAPE_COLS          (3)         // 左・中央・右の 3 列
# define CAPE_ROWS          (4)         // 1 列にボーン 4 本 (点は根元を入れて 5 個)
# define CAPE_CAPSULES      (10)
# define CAPE_STEPS_PER_SECOND  (60)

typedef struct
{
    // ---- 揺れ方 (好みで変えてよい。初期値は cape_init) ----
    fx              stiffness;          // 元の形に戻ろうとする強さ。大きいほど硬い布
    fx              damping;            // 揺れの収まりやすさ
    fx              gravity;            // 重力の強さ (1.0 = 地球)
    fx              air_drag;           // 空気の抵抗。大きいほど移動や風でなびく
    fx              move_response;      // 移動・回転にどれだけ反応するか (0〜1)
    fx              max_speed;          // 速さの上限 (m/秒 x UNIT)
    fx              wind_turbulence;    // 風の強弱のばらつき
    // ---- 風 ----
    vec3            wind_dir;           // 風が吹いていく向き (長さ 1)
    fx              wind_speed;         // m/秒 x UNIT

    // ---- 内部 ----
    struct
    {
        int         bone[CAPE_ROWS];
        mat         local[CAPE_ROWS];   // 親から見た元の姿勢
        vec3        child[CAPE_ROWS];   // ボーンから見た次の点
        fx          len[CAPE_ROWS];
        vec3        pos[CAPE_ROWS + 1];
        vec3        prev[CAPE_ROWS + 1];
        vec3        target[CAPE_ROWS + 1];
        vec3        rest[CAPE_ROWS + 1];    // target の 1 つ上の点からの差
    }               col[CAPE_COLS];
    struct
    {
        int         bone;
        vec3        a;                  // ボーンから見た両端
        vec3        b;
        fx          r;
        vec3        wa;                 // 今の位置と、b - a
        vec3        wab;
        fx          inv_len2;           // 1 / |b - a|^2
        fx          bound2;             // この距離 (の 2 乗) より遠い点は当たらない
        vec3        center;
    }               cap[CAPE_CAPSULES];
    fx              across[CAPE_COLS][CAPE_ROWS + 1];
    int             chest;
    int             ready;
    fx              time;
    mat             last_root;
}                   cape;

void                cape_init(cape * const c);
void                cape_reset(cape * const c);     // 次の計算で元の形に戻す
/** steps: 進める時間 (1 = 1/60 秒) / bones: 勇者から見た各ボーンの行列 (マントの分を書き換える) / root: 勇者の位置と向き */
void                cape_update(cape * const c, const int steps, mat * const bones, const mat * const root);
/** 位置の数字が大きくなりすぎないように、全体をずらす */
void                cape_shift(cape * const c, const vec3 d);

#endif
