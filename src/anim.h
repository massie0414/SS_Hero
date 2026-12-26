/* anim.h - 動きの再生と切り替え */
#ifndef ANIM_H
# define ANIM_H
# include "hero_data.h"

typedef enum { ANIM_IDLE, ANIM_WAVE, ANIM_WALK }    anim_id;    // convert.py の CLIPS と同じ順

typedef struct
{
    anim_id         clip;
    fx              time;           // 秒
    fx              fade;           // 0〜1。1 で切り替え完了
    fx              from_walk;
    fx              walk;           // 歩いている度合い (0〜1)
    model_frame     from;
    model_frame     current;
}                   animator;

int                 find_bone(const char * const name);
void                anim_init(animator * const a);
void                anim_play(animator * const a, const anim_id clip);
void                anim_update(animator * const a, const fx dt);
/** 勇者から見た各ボーンの行列 */
void                anim_bones(const animator * const a, mat * const bones);

#endif
