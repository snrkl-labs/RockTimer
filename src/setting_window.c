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
#include "rocktimer_config.h"

#define MSEC_IN_SEC 1000
#define MSEC_IN_MIN 60000
#define MSEC_IN_HR 3600000
#define MIN_IN_HR 60
#define HR_IN_DAY 24

#define REPEATING_CLICK_THRESHOLD 10

#define TIMER_MINIMUM_DURATION 5000 // milliseconds
#define TIMELINE_MINIMUM_DURATION 900000 // milliseconds

// Pre-fab presets are user-configurable (phone settings): read from g_config.
#define PRESET_COUNT (g_config.preset_count)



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
    snprintf(buf, n, "%d", (int)g_config.presets[sw->preset_index - 1]);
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
    ? (int64_t)g_config.presets[sw->preset_index - 1] * MSEC_IN_MIN
    : prv_manual_duration(sw);
  sw->callbacks.setting_complete(duration, sw);
}

// ---- Preset picker modal: a looping, centre-selected WHEEL with drag + fling
// (same physics as the timer list). The item at the vertical centre is the
// selection; presets increase going down and the list loops. Touch: drag to
// spin, long-press to choose (with a blink). Buttons: up/down step, select
// chooses. ----
#if defined(PBL_PLATFORM_EMERY)
#define PICK_ITEM_H 46
#else
#define PICK_ITEM_H 40
#endif
#define PICK_FLING_TICK_MS 33
#define PICK_FLING_GAIN    2
#define PICK_FLING_FRICT_N 80
#define PICK_FLING_FRICT_D 100
#define PICK_FLING_MIN     2
#define PICK_TAP_SLOP      8
#define PICK_LONG_PRESS_MS 400
#define PICK_DTAP_MS       350
#define PICK_FLASH_MS      90
#define PICK_FLASH_TOGGLES 4      // invert/uninvert blinks before choosing

static Window       *s_picker_window = NULL;
static Layer        *s_picker_layer = NULL;
static SettingWindow *s_picker_owner = NULL;
static int  s_pick_scroll = 0;    //< pixels; virtual item i is centred when scroll == i*PICK_ITEM_H

#if defined(PBL_PLATFORM_EMERY)
static void prv_touch_handler(const TouchEvent *event, void *context);  // fwd decl
static int  s_pick_start_y = 0, s_pick_start_scroll = 0, s_pick_last_y = 0, s_pick_vel = 0;
static bool s_pick_moved = false, s_pick_pressing = false;
static int  s_pick_momentum = 0;
static AppTimer *s_pick_fling_timer = NULL;
static AppTimer *s_pick_lp_timer = NULL;
static AppTimer *s_pick_dtap_timer = NULL;
static AppTimer *s_pick_flash_timer = NULL;
static int  s_pick_flash_left = 0;
static bool s_pick_flash_on = false;
#endif

// virtual item index nearest the centre (rounds, handling negatives)
static int prv_pick_selected(void) {
  int h = PICK_ITEM_H;
  return (s_pick_scroll >= 0) ? (s_pick_scroll + h / 2) / h : -(((-s_pick_scroll) + h / 2) / h);
}

static int prv_pick_minutes(int i) {
  return g_config.presets[((i % PRESET_COUNT) + PRESET_COUNT) % PRESET_COUNT];
}

static void prv_picker_choose_idx(int i) {
  SettingWindow *sw = s_picker_owner;
  if (sw == NULL) {
    return;
  }
  sw->preset_index = (((i % PRESET_COUNT) + PRESET_COUNT) % PRESET_COUNT) + 1;
  window_stack_remove(s_picker_window, false);
  prv_complete(sw);
}

static void prv_picker_update_proc(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  int cy = b.size.h / 2;
  int sel = prv_pick_selected();
  GColor hlc = s_picker_owner ? s_picker_owner->highlight_color
                              : PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorBlack);
  int first = (s_pick_scroll - cy) / PICK_ITEM_H - 1;
  int last  = (s_pick_scroll + cy) / PICK_ITEM_H + 1;
  for (int i = first; i <= last; i++) {
    int center = cy + (i * PICK_ITEM_H - s_pick_scroll);
    GRect cell = GRect(0, center - PICK_ITEM_H / 2, b.size.w, PICK_ITEM_H);
    bool inv = (i == sel);
#if defined(PBL_PLATFORM_EMERY)
    if (i == sel && s_pick_flash_left > 0) {
      inv = s_pick_flash_on;  // blink the selection while choosing
    }
#endif
    if (inv) {
      graphics_context_set_fill_color(ctx, hlc);
      graphics_fill_rect(ctx, cell, 0, GCornerNone);
    }
    char buf[10];
    snprintf(buf, sizeof(buf), "%02dmin", prv_pick_minutes(i));
    graphics_context_set_text_color(ctx, inv ? gcolor_legible_over(hlc) : GColorBlack);
    GRect tr = cell;
    tr.origin.y += (cell.size.h - 28) / 2;
    graphics_draw_text(ctx, buf, fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD), tr,
      GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  }
}

#if defined(PBL_PLATFORM_EMERY)
static void prv_pick_fling_tick(void *ctx) {
  s_pick_fling_timer = NULL;
  if (s_pick_momentum == 0 || s_picker_layer == NULL) {
    return;
  }
  s_pick_scroll += s_pick_momentum;
  layer_mark_dirty(s_picker_layer);
  s_pick_momentum = s_pick_momentum * PICK_FLING_FRICT_N / PICK_FLING_FRICT_D;
  if (s_pick_momentum < PICK_FLING_MIN && s_pick_momentum > -PICK_FLING_MIN) {
    s_pick_momentum = 0;
    s_pick_scroll = prv_pick_selected() * PICK_ITEM_H;  // snap to centre
    layer_mark_dirty(s_picker_layer);
    return;
  }
  s_pick_fling_timer = app_timer_register(PICK_FLING_TICK_MS, prv_pick_fling_tick, NULL);
}

static void prv_pick_fling_stop(void) {
  if (s_pick_fling_timer) {
    app_timer_cancel(s_pick_fling_timer);
    s_pick_fling_timer = NULL;
  }
  s_pick_momentum = 0;
}

static void prv_pick_flash_tick(void *data) {
  s_pick_flash_timer = NULL;
  s_pick_flash_left--;
  s_pick_flash_on = !s_pick_flash_on;
  if (s_picker_layer) {
    layer_mark_dirty(s_picker_layer);
  }
  if (s_pick_flash_left > 0) {
    s_pick_flash_timer = app_timer_register(PICK_FLASH_MS, prv_pick_flash_tick, NULL);
  } else {
    prv_picker_choose_idx(prv_pick_selected());
  }
}

// Blink the centred item, then choose it.
static void prv_pick_start_flash(void) {
  s_pick_flash_left = PICK_FLASH_TOGGLES;
  s_pick_flash_on = false;
  if (s_picker_layer) {
    layer_mark_dirty(s_picker_layer);
  }
  if (s_pick_flash_timer) {
    app_timer_cancel(s_pick_flash_timer);
  }
  s_pick_flash_timer = app_timer_register(PICK_FLASH_MS, prv_pick_flash_tick, NULL);
}

static void prv_pick_lp_fire(void *data) {
  s_pick_lp_timer = NULL;
  if (s_pick_pressing && !s_pick_moved) {
    prv_pick_start_flash();  // long-press held & still -> choose
  }
  s_pick_pressing = false;
}

static void prv_pick_dtap_timeout(void *data) {
  s_pick_dtap_timer = NULL;
}

static void prv_picker_touch(const TouchEvent *event, void *context) {
  if (s_picker_layer == NULL) {
    return;
  }
  switch (event->type) {
    case TouchEvent_Touchdown:
      prv_pick_fling_stop();
      s_pick_start_y = event->y;
      s_pick_start_scroll = s_pick_scroll;
      s_pick_last_y = event->y;
      s_pick_vel = 0;
      s_pick_moved = false;
      s_pick_pressing = true;
      if (s_pick_lp_timer) {
        app_timer_cancel(s_pick_lp_timer);
        s_pick_lp_timer = NULL;
      }
      if (config_long_press_activates()) {
        s_pick_lp_timer = app_timer_register(PICK_LONG_PRESS_MS, prv_pick_lp_fire, NULL);
      }
      break;
    case TouchEvent_PositionUpdate: {
      int dy = event->y - s_pick_start_y;
      if (dy > PICK_TAP_SLOP || dy < -PICK_TAP_SLOP) {
        s_pick_moved = true;
        if (s_pick_lp_timer) {
          app_timer_cancel(s_pick_lp_timer);
          s_pick_lp_timer = NULL;
        }
      }
      s_pick_vel = event->y - s_pick_last_y;
      s_pick_last_y = event->y;
      s_pick_scroll = s_pick_start_scroll - dy;
      layer_mark_dirty(s_picker_layer);
      break;
    }
    case TouchEvent_Liftoff: {
      bool short_tap = s_pick_pressing && !s_pick_moved;
      if (s_pick_lp_timer) {
        app_timer_cancel(s_pick_lp_timer);
        s_pick_lp_timer = NULL;
      }
      if (s_pick_moved) {
        s_pick_momentum = -s_pick_vel * PICK_FLING_GAIN;
        if (s_pick_momentum >= PICK_FLING_MIN || s_pick_momentum <= -PICK_FLING_MIN) {
          if (s_pick_fling_timer) {
            app_timer_cancel(s_pick_fling_timer);
          }
          s_pick_fling_timer = app_timer_register(PICK_FLING_TICK_MS, prv_pick_fling_tick, NULL);
        } else {
          s_pick_scroll = prv_pick_selected() * PICK_ITEM_H;  // snap
          layer_mark_dirty(s_picker_layer);
        }
      } else if (short_tap && config_double_tap_activates()) {
        if (s_pick_dtap_timer != NULL) {  // second tap -> choose the centred item
          app_timer_cancel(s_pick_dtap_timer);
          s_pick_dtap_timer = NULL;
          prv_pick_start_flash();
        } else {  // first tap -> arm the double-tap window
          s_pick_dtap_timer = app_timer_register(PICK_DTAP_MS, prv_pick_dtap_timeout, NULL);
        }
      }
      s_pick_pressing = false;
      break;
    }
  }
}
#endif

static void prv_pick_up(ClickRecognizerRef r, void *ctx) {
  s_pick_scroll -= PICK_ITEM_H;
  if (s_picker_layer) layer_mark_dirty(s_picker_layer);
}
static void prv_pick_down(ClickRecognizerRef r, void *ctx) {
  s_pick_scroll += PICK_ITEM_H;
  if (s_picker_layer) layer_mark_dirty(s_picker_layer);
}
static void prv_pick_select(ClickRecognizerRef r, void *ctx) {
  prv_picker_choose_idx(prv_pick_selected());
}
static void prv_pick_click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_pick_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_pick_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_pick_select);
}

static void prv_picker_appear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_picker_touch, NULL);
#endif
}

static void prv_picker_disappear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
  prv_pick_fling_stop();
  if (s_pick_flash_timer) {
    app_timer_cancel(s_pick_flash_timer);
    s_pick_flash_timer = NULL;
  }
  if (s_pick_dtap_timer) {
    app_timer_cancel(s_pick_dtap_timer);
    s_pick_dtap_timer = NULL;
  }
  if (s_picker_owner != NULL) {
    touch_service_subscribe(prv_touch_handler, s_picker_owner);  // resume chip taps
  }
#endif
}

static void prv_picker_load(Window *window) {
  GRect b = layer_get_bounds(window_get_root_layer(window));
  s_picker_layer = layer_create(b);
  layer_set_update_proc(s_picker_layer, prv_picker_update_proc);
  layer_add_child(window_get_root_layer(window), s_picker_layer);
  s_pick_scroll = 0;  // item 0 (=5 min) centred
  window_set_click_config_provider(window, prv_pick_click_config);
}

static void prv_picker_unload(Window *window) {
  layer_destroy(s_picker_layer);
  s_picker_layer = NULL;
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
  // chip sits just below the input row; the end-time sub_text moves below the
  // chip so the two no longer overlap
  int16_t chip_y = sel_bottom + 4;
  setting_window->preset_layer = layer_create_with_data(
    GRect(chip_x, chip_y, chip_w, chip_h), sizeof(SettingWindow*));
  // push the end-time text down beneath the chip
  layer_set_frame(text_layer_get_layer(setting_window->sub_text),
    GRect(1, chip_y + chip_h + 2, bounds.size.w, 26));
  *(SettingWindow**)layer_get_data(setting_window->preset_layer) = setting_window;
  layer_set_update_proc(setting_window->preset_layer, prv_preset_update_proc);
  layer_add_child(root, setting_window->preset_layer);

  // create status bar
  setting_window->status = status_bar_layer_create();
  status_bar_layer_set_colors(setting_window->status, GColorClear, GColorBlack);
  layer_add_child(root, status_bar_layer_get_layer(setting_window->status));

  update_sub_text(setting_window);
}

// Subscribe the chip-touch handler on APPEAR (not load) so it isn't clobbered
// by the window underneath unsubscribing touch on its own disappear — which
// happens when the setting window is opened over the detail view (editing).
static void prv_setting_appear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_touch_handler, window_get_user_data(window));
#endif
}

static void prv_setting_disappear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
#endif
}

static void prv_window_unload(Window* window){
  SettingWindow *setting_window = window_get_user_data(window);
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
        .unload = prv_window_unload,
        .appear = prv_setting_appear,
        .disappear = prv_setting_disappear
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
