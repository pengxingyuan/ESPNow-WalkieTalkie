/**
 * @file boot_anim.h
 * @brief Boot logo animation (fade/zoom + loading bar).
 */
#ifndef BOOT_ANIM_H
#define BOOT_ANIM_H

#ifdef __cplusplus
extern "C" {
#endif

/** Run the boot animation and return with the main UI visible. */
void boot_anim_run(const char *node_name);

#ifdef __cplusplus
}
#endif

#endif /* BOOT_ANIM_H */
