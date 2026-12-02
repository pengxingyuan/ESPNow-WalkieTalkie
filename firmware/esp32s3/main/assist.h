/**
 * @file assist.h
 * @brief 远程台音频会话：PTT 上行（经 voice 的 sink） + 下行播放 + 状态。
 */
#ifndef ASSIST_H
#define ASSIST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ASSIST_IDLE = 0,
    ASSIST_LISTENING,   /* 正在上行（PTT 按住） */
    ASSIST_WAITING,     /* 已松手，等电脑开口 */
    ASSIST_PLAYING,     /* 正在播放回答 */
} assist_state_t;

/** 建队列/任务（开机调一次即可，不占 Wi-Fi/BLE）。 */
void assist_init(void);

/** 进入远程台模式：清状态（BLE 由 app_mode 负责起停）。 */
void assist_enter(void);

/** 离开远程台模式：停止播放与上行。 */
void assist_exit(void);

void assist_ptt_start(void);
void assist_ptt_stop(void);

assist_state_t assist_state(void);
bool assist_tx_active(void);

/** 人设：0=小不点(big) 1=小菜菜(small)，随音频帧带给电脑。 */
void assist_set_persona(uint8_t persona);
uint8_t assist_persona(void);

/** 统计：已播放帧数、收到的下行帧数。 */
uint32_t assist_played_frames(void);
uint32_t assist_rx_frames_total(void);

#ifdef __cplusplus
}
#endif

#endif /* ASSIST_H */
