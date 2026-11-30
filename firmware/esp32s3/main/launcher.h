/**
 * @file launcher.h
 * @brief Mode selection screen shown after the boot animation.
 */
#ifndef LAUNCHER_H
#define LAUNCHER_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Build the launcher screen once (call before boot_anim_run). */
void launcher_build(void);

/** Load the launcher screen and restart the auto-select countdown. */
void launcher_show(void);

/** The launcher screen object (used as toolbox "back" target). */
lv_obj_t *launcher_screen(void);

/** True while the launcher screen is the active screen. */
bool launcher_active(void);

/** Auto-select delay in ms (default 10000, 0 disables). */
void launcher_set_timeout(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* LAUNCHER_H */
