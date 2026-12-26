/* render.h - 描画 (勇者と影: VDP1、床: VDP2 の回転面) */
#ifndef RENDER_H
# define RENDER_H
# include "hero_data.h"

typedef struct
{
    int             yaw;            // 1 周 = 65536
    int             pitch;
    fx              distance;       // m x UNIT
}                   camera;

# define BACKGROUND_COLOR   JO_COLOR_RGB(148, 156, 164)

/** 戻り値: false = メモリ不足 */
bool                render_init(void);
/** bones: 勇者から見た各ボーンの行列 / yaw: 勇者の向き / position: 床の模様をずらす量
**  wind_level: 0〜1。0 なら矢印を出さない / 戻り値: 描いた四角形の数 */
int                 render_draw(const camera * const cam, const mat * const bones, const int yaw, const vec3 position,
                                const vec3 wind_dir, const fx wind_level);

#endif
