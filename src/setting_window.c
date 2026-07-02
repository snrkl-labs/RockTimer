/*******************************************************************************
 * FILENAME :        setting_window.c
 *
 * DESCRIPTION :
 *      Setting screen to select a time duration
 *
 * PUBLIC FUNCTIONS :
 *      SettingWindow   *setting_window_create(SettingWindowCallbacks
 *                          setting_window_callbacks);
 *      void            setting_window_destroy(SettingWindow *setting_window);
 *      void            setting_window_push(SettingWindow *setting_window,
 *                          bool animated);
 *      void            setting_window_pop(SettingWindow *setting_window,
 *                          bool animated);
 *      bool            setting_window_get_topmost_window(SettingWindow
 *                          *setting_window);
 *      void            setting_window_set_timer(SettingWindow *setting_window,
 *                          CountdownTimer *countdown_timer);
 *      CountdownTimer  *setting_window_get_timer(SettingWindow
 *                          *setting_window);
 *      void            setting_window_set_highlight_color(SettingWindow
 *                          *setting_window, GColor color);
 *
 * AUTHOR :         Eric Phillips        START DATE :    07/12/15
 *
 */

#include <pebble.h>
#include "setting_window.h"
#include "countdown_timer.h"
#include "selection_layer.h"

#define MSEC_IN_SEC 1000
#define MSEC_IN_MIN 60000
#define MSEC_IN_HR 3600000
#define MIN_IN_HR 60
#define HR_IN_DAY 24

#define REPEATING_CLICK_THRESHOLD 10

#define TIMER_MINIMUM_DURATION 5000 // milliseconds
#define TIMELINE_MINIMUM_DURATION 900000 // milliseconds

// Pre-fab presets, offered in the new-timer flow (feature 1 redesign).
#define PRESET_COUNT 5
static const uint8_t s_preset_minutes[PRESET_COUNT] = {5, 10, 15, 30, 45};



/*******************************************************************************
 * STRUCTURE DEFINITION
 */

/*
 * the structure of a SettingWindow
 */

struct SettingWindow {
  Window          *window;            //< main window
  TextLayer       *main_text;         //< title text at top of screen
  TextLayer       *sub_text;          //< sub text at bottom for messages
  Layer           *selection;         //< SelectionLayer for input
  GColor          highlight_color;    //< color for selection highlights
  StatusBarLayer  *status;            //< status bar for Basalt
  SettingWindowCallbacks callbacks;   //< callbacks

  CountdownTimer  *countdown_timer;   //< timer associated being set
  int32_t         field_values[3];    //< values of selection fields
  char            field_buffs[3][3];  //< buffers to draw field contents
  int8_t          field_selection;    //< index of selected field

  Layer          *preset_layer;       //< pre-fab preset chip below the minute cell
  int8_t          preset_index;       //< 0 = none ("Preset"), 1..PRESET_COUNT = chosen
  bool            preset_focused;     //< Flint: SELECT cycle has landed on the chip
};



/*******************************************************************************
 * PRIVATE FUNCTIONS
 */

/*
 * update the sub text
 *
 * updates whether the end time is shown in the setting sub text
 */

static void update_sub_text(SettingWindow *setting_window) {
  int64_t duration = (int64_t)setting_window->field_values[0] * MSEC_IN_HR +
    (int64_t)setting_window->field_values[1] * MSEC_IN_MIN +
    (int64_t)setting_window->field_values[2] * MSEC_IN_SEC;
  // check duration
  if (duration < TIMER_MINIMUM_DURATION) {
    text_layer_set_text(setting_window->sub_text, "");
    layer_set_hidden(text_layer_get_layer(setting_window->sub_text), false);
    return;
  } else if (duration < TIMELINE_MINIMUM_DURATION) {
    layer_set_hidden(text_layer_get_layer(setting_window->sub_text), true);
    return;
  } else {
    layer_set_hidden(text_layer_get_layer(setting_window->sub_text), false);
  }

  // format into time parts
  time_t end = ((int64_t)time(NULL) * 1000 + (int64_t)time_ms(NULL, NULL) + duration) / 1000;
  static char buff[] = "End: 00:00 AM";
  struct tm *tick_time = localtime(&end);
  if (clock_is_24h_style()) {
    strftime(buff, sizeof(buff), "End: %k:%M", tick_time);
  } else {
    strftime(buff, sizeof(buff), "End: %l:%M %p", tick_time);
  }
  // set text
  text_layer_set_text(setting_window->sub_text, buff);
}


/*******************************************************************************
 * PRE-FAB PRESET SELECTOR (feature 1 redesign)
 */

// Label for the preset chip: "Presets" when none chosen, else just the number.
static void prv_preset_label(SettingWindow *sw, char *buf, size_t n) {
  if (sw->preset_index <= 0) {
    snprintf(buf, n, "Presets");
  } else {
    snprintf(buf, n, "%d", (int)s_preset_minutes[sw->preset_index - 1]);
  }
}

// Draw the preset chip. Highlighted while it holds focus (Flint SELECT cycle).
static void prv_preset_update_proc(Layer *layer, GContext *ctx) {
  SettingWindow *sw = *(SettingWindow**)layer_get_data(layer);
  GRect b = layer_get_bounds(layer);
  bool hl = sw->preset_focused;
  graphics_context_set_fill_color(ctx, hl ? sw->highlight_color : GColorDarkGray);
  graphics_fill_rect(ctx, b, 4, GCornersAll);
  char buf[16];
  prv_preset_label(sw, buf, sizeof(buf));
  graphics_context_set_text_color(ctx,
    hl ? gcolor_legible_over(sw->highlight_color) : GColorWhite);
  GFont f = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  // rough vertical centre for an 18px font in the chip
  GRect tr = GRect(0, (b.size.h - 20) / 2, b.size.w, 20);
  graphics_draw_text(ctx, buf, f, tr, GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

static int64_t prv_manual_duration(SettingWindow *sw) {
  return (int64_t)sw->field_values[0] * MSEC_IN_HR +
         (int64_t)sw->field_values[1] * MSEC_IN_MIN +
         (int64_t)sw->field_values[2] * MSEC_IN_SEC;
}

// Finish timer creation using either the chosen preset (whole duration) or the
// manually entered H/M/S when no preset is selected.
static void prv_complete(SettingWindow *sw) {
  int64_t duration = (sw->preset_index > 0)
    ? (int64_t)s_preset_minutes[sw->preset_index - 1] * MSEC_IN_MIN
    : prv_manual_duration(sw);
  sw->callbacks.setting_complete(duration, sw);
}

// ---- Preset picker modal: a looping, centre-selected scrolling list driven by
// BOTH touch (tap upper/lower to scroll, centre to choose) and buttons
// (up/down/select). The list is a large virtual row count over the 5 presets so
// it loops effectively forever; presets increase going down. ----
#define PICKER_VIRTUAL_ROWS 1000
#define PICKER_CELL_H 44

static Window       *s_picker_window = NULL;
static MenuLayer    *s_picker_menu = NULL;
static SettingWindow *s_picker_owner = NULL;

#if defined(PBL_PLATFORM_EMERY)
static void prv_touch_handler(const TouchEvent *event, void *context);  // fwd decl
#endif

static uint16_t prv_picker_num_rows(MenuLayer *ml, uint16_t section, void *ctx) {
  return PICKER_VIRTUAL_ROWS;
}

static int16_t prv_picker_cell_height(MenuLayer *ml, MenuIndex *ci, void *ctx) {
  return PICKER_CELL_H;
}

static void prv_picker_draw_row(GContext *ctx, const Layer *cell, MenuIndex *ci, void *c) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%d", (int)s_preset_minutes[ci->row % PRESET_COUNT]);
  GRect b = layer_get_bounds(cell);
  b.origin.y += (b.size.h - 30) / 2;
  graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD), b,
    GTextOverflowModeFill, GTextAlignmentCenter, NULL);
}

static void prv_picker_choose(uint16_t row) {
  SettingWindow *sw = s_picker_owner;
  if (sw == NULL) {
    return;
  }
  sw->preset_index = (row % PRESET_COUNT) + 1;  // maps to s_preset_minutes[index-1]
  window_stack_remove(s_picker_window, false);
  prv_complete(sw);
}

static void prv_picker_select_click(MenuLayer *ml, MenuIndex *ci, void *ctx) {
  prv_picker_choose(ci->row);
}

#if defined(PBL_PLATFORM_EMERY)
// Touch: tap the upper/lower third to scroll one step; LONG-PRESS to choose the
// centred value (so scrolling never accidentally selects). Buttons also work.
#define PICKER_LONG_PRESS_MS 400
#define PICKER_TAP_SLOP 8
static AppTimer *s_picker_lp_timer = NULL;
static int  s_picker_press_y = 0;
static bool s_picker_moved = false;
static bool s_picker_pressing = false;

static void prv_picker_lp_fire(void *data) {
  s_picker_lp_timer = NULL;
  if (s_picker_pressing && !s_picker_moved && s_picker_menu != NULL) {
    prv_picker_choose(menu_layer_get_selected_index(s_picker_menu).row);
  }
  s_picker_pressing = false;
}

static void prv_picker_touch(const TouchEvent *event, void *context) {
  if (s_picker_menu == NULL) {
    return;
  }
  int16_t h = layer_get_bounds(window_get_root_layer(s_picker_window)).size.h;
  switch (event->type) {
    case TouchEvent_Touchdown:
      s_picker_press_y = event->y;
      s_picker_moved = false;
      s_picker_pressing = true;
      if (s_picker_lp_timer) {
        app_timer_cancel(s_picker_lp_timer);
      }
      s_picker_lp_timer = app_timer_register(PICKER_LONG_PRESS_MS, prv_picker_lp_fire, NULL);
      break;
    case TouchEvent_PositionUpdate:
      if (event->y - s_picker_press_y > PICKER_TAP_SLOP ||
          s_picker_press_y - event->y > PICKER_TAP_SLOP) {
        s_picker_moved = true;
        if (s_picker_lp_timer) {
          app_timer_cancel(s_picker_lp_timer);
          s_picker_lp_timer = NULL;
        }
      }
      break;
    case TouchEvent_Liftoff:
      if (s_picker_lp_timer) {
        app_timer_cancel(s_picker_lp_timer);
        s_picker_lp_timer = NULL;
      }
      // short tap (not held to long-press, not a drag): upper/lower scrolls one
      if (s_picker_pressing && !s_picker_moved) {
        if (s_picker_press_y < h / 3) {
          menu_layer_set_selected_next(s_picker_menu, true, MenuRowAlignCenter, true);
        } else if (s_picker_press_y > 2 * h / 3) {
          menu_layer_set_selected_next(s_picker_menu, false, MenuRowAlignCenter, true);
        }
        // a centre short tap does nothing — long-press to choose
      }
      s_picker_pressing = false;
      break;
  }
}
#endif

static void prv_picker_appear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_picker_touch, NULL);
#endif
}

static void prv_picker_disappear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
  if (s_picker_owner != NULL) {
    touch_service_subscribe(prv_touch_handler, s_picker_owner);  // resume chip taps
  }
#endif
}

static void prv_picker_load(Window *window) {
  GRect b = layer_get_bounds(window_get_root_layer(window));
  s_picker_menu = menu_layer_create(b);
  menu_layer_set_center_focused(s_picker_menu, true);   // middle item is the selection
  menu_layer_set_callbacks(s_picker_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = prv_picker_num_rows,
    .get_cell_height = prv_picker_cell_height,
    .draw_row = prv_picker_draw_row,
    .select_click = prv_picker_select_click,
  });
  menu_layer_set_highlight_colors(s_picker_menu,
    PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorBlack),
    PBL_IF_COLOR_ELSE(GColorBlack, GColorWhite));
  menu_layer_set_click_config_onto_window(s_picker_menu, window);
  layer_add_child(window_get_root_layer(window), menu_layer_get_layer(s_picker_menu));
  // start mid-list on a multiple of PRESET_COUNT so the centred item is "5"
  uint16_t start = PICKER_VIRTUAL_ROWS / 2;
  start -= start % PRESET_COUNT;
  menu_layer_set_selected_index(s_picker_menu, MenuIndex(0, start), MenuRowAlignCenter, false);
}

static void prv_picker_unload(Window *window) {
  menu_layer_destroy(s_picker_menu);
  s_picker_menu = NULL;
  window_destroy(s_picker_window);
  s_picker_window = NULL;
}

static void prv_open_picker(SettingWindow *sw) {
  s_picker_owner = sw;
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();  // chip handler off; the picker subscribes on appear
#endif
  s_picker_window = window_create();
  window_set_window_handlers(s_picker_window, (WindowHandlers){
    .load = prv_picker_load,
    .unload = prv_picker_unload,
    .appear = prv_picker_appear,
    .disappear = prv_picker_disappear,
  });
  window_stack_push(s_picker_window, true);
}

#if defined(PBL_PLATFORM_EMERY)
// Emery: tapping the chip opens the picker.
static void prv_touch_handler(const TouchEvent *event, void *context) {
  SettingWindow *sw = (SettingWindow*)context;
  if (event->type != TouchEvent_Liftoff || sw->preset_layer == NULL) {
    return;
  }
  GRect f = layer_get_frame(sw->preset_layer);
  GPoint pt = GPoint(event->x, event->y);
  if (grect_contains_point(&f, &pt)) {
    prv_open_picker(sw);
  }
}
#endif

// Preset chip button navigation (both platforms). SELECT past seconds focuses
// the chip. From the chip: UP/DOWN open the picker, SELECT completes with the
// manually entered time, BACK returns to H/M/S.
static void prv_preset_click_config(void *context);

static void prv_enter_preset_focus(SettingWindow *sw) {
  sw->preset_focused = true;
  selection_layer_set_active(sw->selection, false);
  window_set_click_config_provider_with_context(sw->window, prv_preset_click_config, sw);
  layer_mark_dirty(sw->preset_layer);
}

static void prv_exit_preset_focus(SettingWindow *sw) {
  sw->preset_focused = false;
  selection_layer_set_active(sw->selection, true);
  selection_layer_set_click_config_onto_window(sw->selection, sw->window);
  layer_mark_dirty(sw->preset_layer);
}

static void prv_preset_open(ClickRecognizerRef recognizer, void *context) {
  prv_open_picker((SettingWindow*)context);
}

static void prv_preset_complete(ClickRecognizerRef recognizer, void *context) {
  prv_complete((SettingWindow*)context);  // manual entry (no preset chosen)
}

static void prv_preset_back(ClickRecognizerRef recognizer, void *context) {
  prv_exit_preset_focus((SettingWindow*)context);
}

static void prv_preset_click_config(void *context) {
  window_set_click_context(BUTTON_ID_UP, context);
  window_set_click_context(BUTTON_ID_DOWN, context);
  window_set_click_context(BUTTON_ID_SELECT, context);
  window_set_click_context(BUTTON_ID_BACK, context);
  window_single_click_subscribe(BUTTON_ID_UP, prv_preset_open);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_preset_open);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_preset_complete);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_preset_back);
}



/*******************************************************************************
 * CALLBACKS
 */

/*
 * selection layer get text callback
 */

static char* selection_handle_get_text(unsigned index, void *context) {
  SettingWindow *setting_window = (SettingWindow*)context;
  snprintf(setting_window->field_buffs[index], sizeof(setting_window->field_buffs[0]), "%02d",
    (int)setting_window->field_values[index]);
  return setting_window->field_buffs[index];
}



/*
 * selection layer complete callback
 */

static void selection_handle_complete(void *context) {
  // SELECT past seconds hands focus to the preset chip on both platforms
  // (UP/DOWN cycle it, SELECT completes, BACK returns to H/M/S).
  prv_enter_preset_focus((SettingWindow*)context);
}



/*
 * selection layer increment up callback
 */

static void selection_handle_inc(unsigned index, uint8_t clicks, void *context) {
  SettingWindow *setting_window = (SettingWindow*)context;
  setting_window->field_values[index] += (clicks > REPEATING_CLICK_THRESHOLD) ? 2 : 1;
  int8_t max_value = (index == 0) ? HR_IN_DAY : MIN_IN_HR;
  if (setting_window->field_values[index] >= max_value) {
    setting_window->field_values[index] -= max_value;
  }
  // update text
  update_sub_text(setting_window);
}



/*
 * selection layer decrement callback
 */

static void selection_handle_dec(unsigned index, uint8_t clicks, void *context) {
  SettingWindow *setting_window = (SettingWindow*)context;
  setting_window->field_values[index] -= (clicks > REPEATING_CLICK_THRESHOLD) ? 2 : 1;
  int8_t max_value = (index == 0) ? HR_IN_DAY : MIN_IN_HR;
  if (setting_window->field_values[index] < 0) {
    setting_window->field_values[index] += max_value;
  }
  // update text
  update_sub_text(setting_window);
}



/*******************************************************************************
 * API FUNCTIONS
 */

/*
 * create a new SettingWindow and return a pointer to it
 * this includes creating all its children layers but
 * does not push it onto the window stack
 */

SettingWindow *setting_window_create(SettingWindowCallbacks setting_window_callbacks) {
  SettingWindow *setting_window = (SettingWindow*)malloc(sizeof(SettingWindow));
  if (setting_window != NULL) {

    *setting_window = (SettingWindow) { .callbacks = setting_window_callbacks };

    return setting_window;
  }
  return NULL;
}



/*
 * destroy a previously created SettingWindow
 */

void setting_window_destroy(SettingWindow *setting_window) {
  if (setting_window != NULL) {
    free(setting_window);
    setting_window = NULL;
    return;
  }
}


static void prv_window_load(Window* window){
  SettingWindow *setting_window = window_get_user_data(window);
  // get window parameters
  Layer *root = window_get_root_layer(setting_window->window);
  GRect bounds = layer_get_frame(root);
  // main text
  setting_window->main_text = text_layer_create(GRect(0, bounds.size.h/7, bounds.size.w, 40));
  text_layer_set_text(setting_window->main_text, "Set Timer");
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  text_layer_set_font(setting_window->main_text,
    fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD));
#else
  text_layer_set_font(setting_window->main_text,
    fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
#endif
  text_layer_set_text_alignment(setting_window->main_text, GTextAlignmentCenter);
  layer_add_child(root, text_layer_get_layer(setting_window->main_text));
  // sub text
  setting_window->sub_text = text_layer_create(GRect(1, bounds.size.h-43*bounds.size.h/168, bounds.size.w, 40));
  text_layer_set_text_alignment(setting_window->sub_text, GTextAlignmentCenter);
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  text_layer_set_font(setting_window->sub_text, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
#else
  text_layer_set_font(setting_window->sub_text, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
#endif
  layer_add_child(root, text_layer_get_layer(setting_window->sub_text));
  // create selection layer
  uint8_t num_cells = 3; // hours, minutes, seconds
  uint16_t screen_width = bounds.size.w;
  uint16_t cell_height = (bounds.size.h + 4) / 5;
  uint16_t cell_y_start = bounds.size.h/2 - cell_height/2;
#ifdef PBL_ROUND
  setting_window->selection = selection_layer_create(GRect(26, cell_y_start, bounds.size.w-52, cell_height), num_cells);
  uint8_t cell_width = (screen_width - 52 - (num_cells - 1) * 4) / num_cells;
#else
  setting_window->selection = selection_layer_create(GRect(8, cell_y_start, bounds.size.w-16, cell_height), num_cells);
  uint8_t cell_width = (screen_width - 16 - (num_cells - 1) * 4) / num_cells;
#endif
  for (int i = 0; i < num_cells; i++) {
    selection_layer_set_cell_width(setting_window->selection, i, cell_width);
  }
  selection_layer_set_cell_padding(setting_window->selection, 4);
  selection_layer_set_active_bg_color(setting_window->selection, setting_window->highlight_color);
  selection_layer_set_inactive_bg_color(setting_window->selection, GColorDarkGray);
  selection_layer_set_click_config_onto_window(
    setting_window->selection, setting_window->window);
  selection_layer_set_callbacks(setting_window->selection, setting_window,
    (SelectionLayerCallbacks) {
      .get_cell_text = selection_handle_get_text,
      .complete = selection_handle_complete,
      .increment = selection_handle_inc,
      .decrement = selection_handle_dec,
    });
  layer_add_child(window_get_root_layer(setting_window->window), setting_window->selection);

  // Pre-fab preset chip: same size as a number input cell, centred horizontally
  // (so it sits under the minute cell) and centred vertically in the gap between
  // the bottom of the input row and the bottom of the screen. A cell-sized chip
  // also gives touch a much bigger target.
  int16_t chip_w = cell_width;
  int16_t chip_h = cell_height;
  int16_t chip_x = ((int16_t)screen_width - chip_w) / 2;
  int16_t sel_bottom = cell_y_start + cell_height;
  int16_t chip_y = sel_bottom + ((int16_t)bounds.size.h - sel_bottom - chip_h) / 2;
  setting_window->preset_layer = layer_create_with_data(
    GRect(chip_x, chip_y, chip_w, chip_h), sizeof(SettingWindow*));
  *(SettingWindow**)layer_get_data(setting_window->preset_layer) = setting_window;
  layer_set_update_proc(setting_window->preset_layer, prv_preset_update_proc);
  layer_add_child(root, setting_window->preset_layer);
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_touch_handler, setting_window);
#endif

  // create status bar
  setting_window->status = status_bar_layer_create();
  status_bar_layer_set_colors(setting_window->status, GColorClear, GColorBlack);
  layer_add_child(root, status_bar_layer_get_layer(setting_window->status));

  update_sub_text(setting_window);
}

static void prv_window_unload(Window* window){
  SettingWindow *setting_window = window_get_user_data(window);
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
#endif
  status_bar_layer_destroy(setting_window->status);
  layer_destroy(setting_window->preset_layer);
  setting_window->preset_layer = NULL;
  selection_layer_destroy(setting_window->selection);
  text_layer_destroy(setting_window->sub_text);
  text_layer_destroy(setting_window->main_text);
  window_destroy(setting_window->window);
  setting_window->window = NULL;
}



/*
 * push the window onto the stack
 */
void setting_window_push(SettingWindow *setting_window, bool animated) {
  if (setting_window->window == NULL) {
    setting_window->window = window_create();
    window_set_user_data(setting_window->window, setting_window);
    window_set_window_handlers(setting_window->window,
      (WindowHandlers){
        .load = prv_window_load,
        .unload = prv_window_unload
      });
  }
  if (setting_window->window) {
    window_stack_push(setting_window->window, animated);
  }
}



/*
 * pop the window off the stack
 */

void setting_window_pop(SettingWindow *setting_window, bool animated) {
  if (setting_window->window) {
    window_stack_remove(setting_window->window, animated);
  }
}



/*
 * gets whether it is the topmost window on the stack
 */

bool setting_window_get_topmost_window(SettingWindow *setting_window) {
  return window_stack_get_top_window() == setting_window->window;
}



/*
 * sets the CountdownTimer associated with the SettingWindow
 *
 * used to identify if this was an update to an existing timer or a new one
 */

void setting_window_set_timer(SettingWindow *setting_window, CountdownTimer *countdown_timer) {
  setting_window->countdown_timer = countdown_timer;
  // reset the preset selector each time the window is opened
  setting_window->preset_index = 0;
  setting_window->preset_focused = false;
  // set selection values if a timer was passed in
  int64_t duration = 0;
  if (setting_window->countdown_timer) {
    duration = countdown_timer_get_duration(setting_window->countdown_timer);
  }
  setting_window->field_values[0] = duration / MSEC_IN_HR;
  setting_window->field_values[1] = duration % MSEC_IN_HR / MSEC_IN_MIN;
  setting_window->field_values[2] = duration % MSEC_IN_MIN / MSEC_IN_SEC;
  // change text
  if (setting_window->window) {
    update_sub_text(setting_window);
  }
}



/*
 * gets the CountdownTimer associated with this SettingWindow
 *
 * used to identify if this was an update to an existing timer or a new one
 */

CountdownTimer *setting_window_get_timer(SettingWindow *setting_window) {
  return setting_window->countdown_timer;
}



/*
 * set highlight color of this window
 * this is the overall color scheme used
 */

void setting_window_set_highlight_color(SettingWindow *setting_window, GColor color) {
  setting_window->highlight_color = color;
}
