#include "ui_theme.h"
#include "ui_common.h"
#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "ui_theme";

static lv_theme_t *s_theme = NULL;

/* Shared static styles. Initialized once on first ui_theme_init(); never freed.
 * Apply targets:
 *   s_screen          → top-level screens (parent == NULL)
 *   s_panel           → plain lv_obj containers (chrome-free div)
 *   s_button*         → lv_button base + focused state
 *   s_list*           → list container + rows, applied by ui_theme_style_list*()
 *                       (no widget class to key on since lv_list was deprecated)
 *   s_chart*          → lv_chart main/grid/items/indicator parts
 */
static lv_style_t s_screen;
static lv_style_t s_panel;
static lv_style_t s_button;
static lv_style_t s_button_focused;
static lv_style_t s_list;
static lv_style_t s_list_row;
static lv_style_t s_list_row_focused;
static lv_style_t s_list_row_subtitle;
#if LV_USE_CHART
static lv_style_t s_chart;
static lv_style_t s_chart_grid;
static lv_style_t s_chart_items;
static lv_style_t s_chart_indicator;
#endif

static void styles_init(void)
{
    /* Screen baseline. Sets text/font defaults that every descendant inherits. */
    lv_style_init(&s_screen);
    lv_style_set_bg_color(&s_screen, UI_COLOR_BG);
    lv_style_set_bg_opa(&s_screen, LV_OPA_COVER);
    lv_style_set_text_color(&s_screen, UI_COLOR_TEXT);
    lv_style_set_text_font(&s_screen, UI_FONT_SMALL);
    lv_style_set_pad_all(&s_screen, 0);
    lv_style_set_border_width(&s_screen, 0);

    /* Plain container = transparent, borderless, padless. Most lv_obj usages
     * are layout boxes over a screen; instances that want a fill override bg. */
    lv_style_init(&s_panel);
    lv_style_set_bg_opa(&s_panel, LV_OPA_TRANSP);
    lv_style_set_border_width(&s_panel, 0);
    lv_style_set_radius(&s_panel, 0);
    lv_style_set_pad_all(&s_panel, 0);

    /* Button defaults. bg_color is intentionally left to per-instance overrides
     * because Bisque uses bg as a semantic flag (ERROR / HEATING / BUTTON_BG).
     * bg_opa is set so a freshly themed button paints its bg color — without it
     * the per-instance bg_color has nothing to render and the button appears
     * transparent over its parent. */
    lv_style_init(&s_button);
    lv_style_set_radius(&s_button, 6);
    lv_style_set_bg_opa(&s_button, LV_OPA_COVER);
    lv_style_set_text_color(&s_button, UI_COLOR_TEXT);

    lv_style_init(&s_button_focused);
    lv_style_set_outline_color(&s_button_focused, UI_COLOR_TEXT);
    lv_style_set_outline_width(&s_button_focused, 3);
    lv_style_set_outline_pad(&s_button_focused, 2);

    lv_style_init(&s_list);
    lv_style_set_bg_color(&s_list, UI_COLOR_SURFACE_1);
    lv_style_set_bg_opa(&s_list, LV_OPA_COVER);
    lv_style_set_border_color(&s_list, UI_COLOR_BORDER);
    lv_style_set_border_width(&s_list, 1);
    lv_style_set_radius(&s_list, 4);
    lv_style_set_pad_all(&s_list, 4);
    lv_style_set_pad_row(&s_list, 4);

    lv_style_init(&s_list_row);
    lv_style_set_bg_color(&s_list_row, UI_COLOR_SURFACE_2);
    lv_style_set_bg_opa(&s_list_row, LV_OPA_COVER);
    lv_style_set_text_color(&s_list_row, UI_COLOR_TEXT);
    lv_style_set_text_font(&s_list_row, UI_FONT_SMALL);
    lv_style_set_pad_hor(&s_list_row, 12);
    lv_style_set_pad_ver(&s_list_row, 6);

    lv_style_init(&s_list_row_focused);
    lv_style_set_bg_color(&s_list_row_focused, UI_COLOR_HEATING);
    lv_style_set_text_color(&s_list_row_focused, UI_COLOR_ON_ACCENT);

    /* A row's secondary line dims by opacity, not by color, so it keeps
     * inheriting the row's text color: UI_COLOR_TEXT_DIM-ish on the resting
     * row, and dark-on-orange (not gray-on-orange) on the focused one. A label
     * never enters the focused state itself, so a focused-state color on it
     * could not follow the row. */
    lv_style_init(&s_list_row_subtitle);
    lv_style_set_text_opa(&s_list_row_subtitle, LV_OPA_70);

#if LV_USE_CHART
    lv_style_init(&s_chart);
    lv_style_set_bg_color(&s_chart, UI_COLOR_SURFACE_1);
    lv_style_set_bg_opa(&s_chart, LV_OPA_COVER);
    lv_style_set_border_color(&s_chart, UI_COLOR_BORDER);
    lv_style_set_border_width(&s_chart, 1);
    lv_style_set_radius(&s_chart, 4);
    lv_style_set_pad_all(&s_chart, 0);

    lv_style_init(&s_chart_grid);
    lv_style_set_line_color(&s_chart_grid, UI_COLOR_BORDER);

    lv_style_init(&s_chart_items);
    lv_style_set_line_width(&s_chart_items, 3);

    /* Hide point markers on chart series. */
    lv_style_init(&s_chart_indicator);
    lv_style_set_width(&s_chart_indicator, 0);
    lv_style_set_height(&s_chart_indicator, 0);
#endif
}

static void apply_cb(lv_theme_t *th, lv_obj_t *obj)
{
    LV_UNUSED(th);

    /* Screen: top-level object with no parent. */
    if (lv_obj_get_parent(obj) == NULL) {
        lv_obj_add_style(obj, &s_screen, 0);
        return;
    }

    if (lv_obj_check_type(obj, &lv_obj_class)) {
        lv_obj_add_style(obj, &s_panel, 0);
        return;
    }
#if LV_USE_BUTTON
    if (lv_obj_check_type(obj, &lv_button_class)) {
        lv_obj_add_style(obj, &s_button, 0);
        lv_obj_add_style(obj, &s_button_focused, LV_STATE_FOCUSED);
        return;
    }
#endif
#if LV_USE_CHART
    if (lv_obj_check_type(obj, &lv_chart_class)) {
        lv_obj_add_style(obj, &s_chart, 0);
        lv_obj_add_style(obj, &s_chart_grid, LV_PART_MAIN);
        lv_obj_add_style(obj, &s_chart_items, LV_PART_ITEMS);
        lv_obj_add_style(obj, &s_chart_indicator, LV_PART_INDICATOR);
        return;
    }
#endif
    /* lv_label, lv_image, lv_buttonmatrix etc. inherit text/font from the screen
     * style. No explicit theme entry needed yet; add one if a class needs its own
     * defaults later. */
}

void ui_theme_style_list(lv_obj_t *obj)
{
    /* Drop the s_panel the theme gave this lv_obj so the list paints exactly
     * s_list, as the old lv_list_class did. */
    lv_obj_remove_style_all(obj);
    lv_obj_add_style(obj, &s_list, 0);
}

void ui_theme_style_list_row(lv_obj_t *obj)
{
    /* Rows are lv_buttons, so the theme has already given them s_button's
     * radius and focus outline. List rows never had those (lv_list_button was
     * its own class); replace them with the row styles. */
    lv_obj_remove_style_all(obj);
    lv_obj_add_style(obj, &s_list_row, 0);
    lv_obj_add_style(obj, &s_list_row_focused, LV_STATE_FOCUSED);
}

void ui_theme_style_list_row_subtitle(lv_obj_t *obj)
{
    lv_obj_add_style(obj, &s_list_row_subtitle, 0);
}

void ui_theme_init(lv_display_t *disp)
{
    if (s_theme != NULL) {
        return;
    }
    styles_init();

    s_theme = lv_theme_create();
    if (!s_theme) {
        ESP_LOGE(TAG, "failed to allocate theme");
        return;
    }
    lv_theme_set_apply_cb(s_theme, apply_cb);
    lv_display_set_theme(disp, s_theme);
    ESP_LOGI(TAG, "ui theme installed");
}
