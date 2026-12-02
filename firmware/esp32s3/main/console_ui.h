/**
 * @file console_ui.h
 * @brief 远程台界面：状态条 + 消息区 + PTT + 命令按钮。
 */
#ifndef CONSOLE_UI_H
#define CONSOLE_UI_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 建界面（只建一次）。 */
void console_ui_build(void);

/** 切到远程台界面。 */
void console_ui_show(void);

/** 电脑回传的回答文本（可能被屏幕字体限制成 ASCII 摘要）。 */
void console_ui_set_peer_text(const char *text);

/** 电脑回传的运行状态串（"model=...;paused=0"）。 */
void console_ui_set_remote_status(const char *text);

#ifdef __cplusplus
}
#endif

#endif /* CONSOLE_UI_H */
