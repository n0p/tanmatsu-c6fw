/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef UI_H_
#define UI_H_

#include <stdbool.h>
#include "images.h"
#include "net.h"

bool ui_init(void);
void ui_draw_manager(const struct c6_image *imgs, int n, int sel, bool sd_ok, const char *sd_err);
void ui_draw_picker(const char *title, const char *subtitle, char tags[][16], int n, int sel);
void ui_draw_message(const char *title, const char *l1, const char *l2, const char *l3, const char *keys);
void ui_draw_progress(const char *title, const char *msg, int pct);

#endif
