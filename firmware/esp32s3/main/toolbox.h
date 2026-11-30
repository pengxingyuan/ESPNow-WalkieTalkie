/**
 * @file toolbox.h
 * @brief On-device analysis toolbox: spectrum, packet counters, suspicious APs,
 *        log viewer and system info. All tools are passive — nothing here
 *        transmits 802.11 frames.
 */
#ifndef TOOLBOX_H
#define TOOLBOX_H

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Build all toolbox screens. `return_screen` is shown when leaving the menu. */
void toolbox_build(lv_obj_t *return_screen);

/** Build on first call only (lazy: keeps walkie-mode memory untouched). */
void toolbox_build_once(lv_obj_t *return_screen);

/** Load the toolbox main menu. */
void toolbox_open(void);

/** Handle a swipe-back gesture. Returns true when a toolbox screen consumed it. */
bool toolbox_gesture_back(void);

#ifdef __cplusplus
}
#endif

#endif /* TOOLBOX_H */
