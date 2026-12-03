#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Convenience constructors built on top of the Bisque LVGL theme. Themed
 * widget defaults (font, text color, button focus ring, list-row colors, chart
 * frame) come from the theme — these helpers add the small per-instance
 * settings that don't generalize: explicit font/color overrides, button size
 * and bg color, separator dimensions. */

/* Label with explicit font + color override. Pass UI_FONT_* and UI_COLOR_*
 * tokens. The theme already provides UI_FONT_SMALL + UI_COLOR_TEXT inherited
 * from the screen, so a default label with those values doesn't strictly need
 * this helper — but using it keeps call sites uniform. */
lv_obj_t *ui_make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text);

/* Button with centered child label. bg/fg are per-instance because Bisque
 * uses bg as a semantic color (ERROR / HEATING / BUTTON_BG). The focus
 * outline is provided automatically by the theme. */
lv_obj_t *ui_make_button(lv_obj_t *parent, int32_t w, int32_t h, const char *text, lv_color_t bg, lv_color_t fg);

/* Scrollable list: a w x h flex column on the list surface. Replaces the
 * deprecated lv_list_create(). */
lv_obj_t *ui_make_list(lv_obj_t *parent, int32_t w, int32_t h);

/* Focusable full-width row appended to a ui_make_list() list, with the list-row
 * colors and the warm-accent focused state: a title line and, if subtitle is
 * non-NULL, a dimmed secondary line under it. Both inherit the row's text
 * color, so they stay legible when the row is focused. Joins the default input
 * group and scrolls into view on focus, like any lv_button. Replaces the
 * deprecated lv_list_add_button(). */
lv_obj_t *ui_make_list_row(lv_obj_t *list, const char *title, const char *subtitle);

/* 1px horizontal hairline filled with UI_COLOR_BORDER. */
lv_obj_t *ui_make_separator(lv_obj_t *parent, int32_t w);

#ifdef __cplusplus
}
#endif
