#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Install the Bisque LVGL theme on the given display. Must be called once,
 * after lv_display_create() and before any widget creation. Idempotent. */
void ui_theme_init(lv_display_t *disp);

/* Styles for a list (a flex column of focusable rows). LVGL 9.6 deprecated
 * lv_list, so a list is a plain lv_obj and its rows plain lv_buttons, and the
 * theme's class-based apply_cb cannot tell them apart from any other panel or
 * button. Use ui_make_list() / ui_make_list_row() rather than calling these. */
void ui_theme_style_list(lv_obj_t *obj);
void ui_theme_style_list_row(lv_obj_t *obj);
void ui_theme_style_list_row_subtitle(lv_obj_t *obj);

#ifdef __cplusplus
}
#endif
