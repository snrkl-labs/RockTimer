/*******************************************************************************
 * FILENAME :        main.c
 *
 * DESCRIPTION :
 *      Entry point and main logic for program. Controls everything
 *      of importance that happens.
 *
 * AUTHOR :     Eric Phillips        START DATE :    07/10/15
 *
 */

#include <pebble.h>
#include "countdown_timer.h"
#include "menu_window.h"
#include "detail_window.h"
#include "setting_window.h"
#include "popup_window.h"
#include "phone.h"
#include "rocktimer_config.h"

// constants
#define COUNTDOWN_TIMER_PERSIST_KEY 72445846
#define COUNTDOWN_TIMER_ID_PERSIST_KEY 3568356
#define PERSIST_VERSION 2 // v2 added CountdownTimer.name[33]; old (v1) blobs are
                          // discarded on load via the size-mismatch guard
#define PERSIST_VERSION_KEY 46134672
#define COUNTDOWN_TIMERS_MAX 8
#define COUNTDOWN_TIMER_SNOOZE_DELAY 60000 // milliseconds
#define TIMER_MIN_LENGTH 5000 // milliseconds
#define TIMELINE_MIN_LENGTH 900000 // milliseconds
#define INACTIVITY_THRESHOLD 900000 // length of time before refresh throttling in milliseconds
#define INACTIVE_REFRESH_DELAY 1000 // ms between frames after throttling
#define REFRESH_DELAY 1000 // ms between periodic redraws
#define POPUP_REFRESH_DELAY 35 // ms between popup animation frames
#define REFRESH_ALIGNMENT_DELAY 5 // ms after a second boundary to refresh
#define MIN_REFRESH_DELAY 25 // minimum delay when correcting near a boundary
#define PIN_ACTION_CODE_TRUNCATION_LEVEL 100 // both the pin id and action code have to be stored
                                             // in the pins action code
#define PIN_LAUNCH_ARGS_OPEN 10 // when opened from pin, action code to open timer in detail view


/*******************************************************************************
 * MAIN LOCAL VARIABLES
 */

static MenuWindow *s_menu_window = NULL;
static DetailWindow *s_detail_window = NULL;
static SettingWindow *s_setting_window = NULL;
static PopupWindow *s_popup_window = NULL;
static uint8_t s_countdown_timers_count = 0;
static CountdownTimer *s_countdown_timers[COUNTDOWN_TIMERS_MAX] = {};
static int32_t s_countdown_timer_id_max = 0;
static AppTimer *s_app_timer = NULL;
static int64_t s_last_activity = 0;

/*
 * sort the active timer list by duration ascending (feature 2)
 *
 * The MenuWindow draws timers in array order and the DetailWindow tracks its
 * timer by pointer, so re-ordering the pointer array only changes display order
 * and never invalidates a held timer. Called after load / create / edit.
 */
static void prv_sort_countdown_timers(void) {
  for (int ii = 1; ii < s_countdown_timers_count; ii++) {
    CountdownTimer *key = s_countdown_timers[ii];
    int64_t key_duration = countdown_timer_get_duration(key);
    int jj = ii - 1;
    while (jj >= 0 && countdown_timer_get_duration(s_countdown_timers[jj]) > key_duration) {
      s_countdown_timers[jj + 1] = s_countdown_timers[jj];
      jj--;
    }
    s_countdown_timers[jj + 1] = key;
  }
}

/*
 * optional voice naming of a newly created timer (feature 3)
 *
 * Both Flint and Emery have microphones, so this is offered on both. Guarded by
 * PBL_MICROPHONE so it compiles to a no-op on any platform that lacks one.
 */
#if defined(PBL_MICROPHONE)
static DictationSession *s_dictation_session = NULL;
static CountdownTimer *s_dictation_target = NULL;

static void prv_dictation_callback(DictationSession *session, DictationSessionStatus status,
                                   char *transcription, void *context) {
  if (status == DictationSessionStatusSuccess && s_dictation_target != NULL &&
      transcription != NULL) {
    countdown_timer_set_name(s_dictation_target, transcription);
    prv_sort_countdown_timers();
    if (s_menu_window != NULL) {
      menu_window_reload_data(s_menu_window);
      menu_window_refresh(s_menu_window);
    }
    detail_window_deep_refresh(s_detail_window);
  }
  s_dictation_target = NULL;
}

static void prv_prompt_timer_name(CountdownTimer *countdown_timer) {
  if (s_dictation_session == NULL) {
    s_dictation_session = dictation_session_create(32, prv_dictation_callback, NULL);
  }
  if (s_dictation_session != NULL) {
    s_dictation_target = countdown_timer;
    dictation_session_start(s_dictation_session);
  }
}
#else
static void prv_prompt_timer_name(CountdownTimer *countdown_timer) {}
#endif

static uint16_t prv_get_next_refresh_delay(void) {
  if (popup_window_get_topmost_window(s_popup_window)) {
    return POPUP_REFRESH_DELAY;
  }

  CountdownTimer *next_timer = countdown_timer_list_get_closest_timer(s_countdown_timers,
    s_countdown_timers_count);
  if (next_timer == NULL) {
    return REFRESH_DELAY;
  }

  int64_t remaining = countdown_timer_get_current_time(next_timer);
  if (remaining <= 0) {
    return MIN_REFRESH_DELAY;
  }

  int64_t delay = remaining % REFRESH_DELAY;
  if (delay == 0) {
    delay = REFRESH_DELAY;
  }
  delay += REFRESH_ALIGNMENT_DELAY;
  if (delay < MIN_REFRESH_DELAY) {
    delay = MIN_REFRESH_DELAY;
  }
  return (uint16_t)delay;
}



/*******************************************************************************
 * CALLBACKS
 */

/*
 * AppTimer callback
 *
 * update callback which determines refresh rate
 */

static void app_timer_callback(void *data) {
  s_app_timer = NULL;

  // check for expired timers
  CountdownTimer *countdown_timer = countdown_timer_check_ended(s_countdown_timers,
    s_countdown_timers_count);

  if (countdown_timer != NULL) {
    // deep refresh the DetailWindow in case it was that timer
    detail_window_deep_refresh(s_detail_window);
    // show timer confirmation window
    popup_window_set_countdown_timer(s_popup_window, countdown_timer);
    popup_window_set_title(s_popup_window, "Time's Up!");
    // feature 3: show the timer's name beneath the title if it has one
    popup_window_set_subtitle(s_popup_window, countdown_timer_has_name(countdown_timer) ?
      countdown_timer_get_name(countdown_timer) : NULL);
    popup_window_set_highlight_color(s_popup_window, PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorWhite));
#ifdef PBL_PLATFORM_APLITE
    popup_window_set_image(s_popup_window, RESOURCE_ID_IMAGE_ALARM);
#else
    popup_window_set_pdc(s_popup_window, RESOURCE_ID_ICON_ALARM_CLOCK, true);
#endif
    popup_window_set_auto_close_duration(s_popup_window, 15000);
    popup_window_add_action_bar(s_popup_window);
    popup_window_push(s_popup_window, true);
    popup_window_set_vibes();

    // we want the alarm going off to count as activity
    s_last_activity = countdown_timer_get_epoch_ms();
  }

  // refresh
  bool menu_top = menu_window_get_topmost_window(s_menu_window);
  bool detail_top = detail_window_get_topmost_window(s_detail_window);
  bool popup_top = popup_window_get_topmost_window(s_popup_window);
  if (menu_top) menu_window_refresh(s_menu_window);
  if (detail_top) detail_window_refresh(s_detail_window);
  if (popup_top) popup_window_refresh(s_popup_window);

  // check activity
  int64_t inactivity_duration = countdown_timer_get_epoch_ms() - s_last_activity;

  // schedule next refresh
  uint16_t refresh_rate = prv_get_next_refresh_delay();
  if (popup_top) {
    inactivity_duration = 0;
  }
  if (refresh_rate == 0) {
    return;
  }
  // cap refresh rate if inactive
  if (inactivity_duration > INACTIVITY_THRESHOLD) {
    refresh_rate = (refresh_rate > INACTIVE_REFRESH_DELAY) ? refresh_rate : INACTIVE_REFRESH_DELAY;
  }
  s_app_timer = app_timer_register(refresh_rate, app_timer_callback, NULL);
}



/*
 * PopupWindow snooze timer callback
 * snoozes the vibrating timer for one minute
 */

static void popup_window_snooze_timer_callback(CountdownTimer *countdown_timer, void *context) {
  countdown_timer_update(countdown_timer, (int64_t)g_config.snooze_secs * 1000, false);
  countdown_timer_start(countdown_timer);
  popup_window_pop(s_popup_window, true);
  // show detail if not on top
  if (!detail_window_get_topmost_window(s_detail_window)) {
    detail_window_set_countdown_timer(s_detail_window, countdown_timer);
    detail_window_push(s_detail_window, false);
  }
  detail_window_deep_refresh(s_detail_window);
  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * PopupWindow stop timer callback
 * cancels the current timer vibration sequence
 */

static void popup_window_stop_timer_callback(void *context) {
  // pop the window
  popup_window_pop(s_popup_window, true);

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * SettingWindow complete callback
 * simple window to create or edit timer durations
 */

static void setting_window_complete_callback(int64_t duration, void *context) {
  SettingWindow *setting_window = (SettingWindow*)context;
  CountdownTimer *countdown_timer = setting_window_get_timer(setting_window);
  // check if long enough
  if (duration < TIMER_MIN_LENGTH) {
    setting_window_pop(setting_window, true);
    if (s_app_timer != NULL) {
      app_timer_reschedule(s_app_timer, MIN_REFRESH_DELAY);
    }
    return;
  }

  // check if new timer or editing
  if (countdown_timer == NULL) {
    countdown_timer = countdown_timer_create(duration, &s_countdown_timer_id_max);
    countdown_timer_list_add(s_countdown_timers, COUNTDOWN_TIMERS_MAX,
      &s_countdown_timers_count, countdown_timer);
    countdown_timer_start(countdown_timer);
    // features 1+2: rebuild the sorted prefab+active display list
    prv_sort_countdown_timers();
    // update visuals
    menu_window_reload_data(s_menu_window);
    menu_window_refresh(s_menu_window);
    detail_window_set_countdown_timer(s_detail_window, countdown_timer);
    setting_window_pop(setting_window, false);
    detail_window_push(s_detail_window, true);
    detail_window_deep_refresh(s_detail_window);

    // delete the Timeline pin
    if (countdown_timer_get_duration(countdown_timer) >= TIMELINE_MIN_LENGTH) {
      phone_send_pin(countdown_timer);
    }

    // feature 3: offer to name the new timer by voice (both platforms have a mic)
    prv_prompt_timer_name(countdown_timer);
  } else {
    countdown_timer_update(countdown_timer, duration, true);
    countdown_timer_start(countdown_timer);
    // features 1+2: the edited duration may change the timer's sort position
    prv_sort_countdown_timers();
    menu_window_reload_data(s_menu_window);
    detail_window_deep_refresh(s_detail_window);
    setting_window_pop(setting_window, true);
    // deal with timeline
    phone_delete_pin(countdown_timer);
    if (countdown_timer_get_duration(countdown_timer) >= TIMELINE_MIN_LENGTH) {
      countdown_timer_rand_id(countdown_timer, &s_countdown_timer_id_max);
      phone_send_pin(countdown_timer);
    }
  }

  // refresh now
  if (s_app_timer != NULL) {
    app_timer_reschedule(s_app_timer, MIN_REFRESH_DELAY);
  }

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * DetailWindow edit timer callback
 * edit the timer currently in the detail view
 */

static void detail_window_edit_timer_callback(CountdownTimer *countdown_timer, void *context) {
  setting_window_set_timer(s_setting_window, countdown_timer);
  setting_window_push(s_setting_window, true);

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * DetailWindow play pause timer callback
 * plays or pauses the timer currently in the detail view
 */

static void detail_window_playpause_timer_callback(CountdownTimer *countdown_timer, void *context) {
  if (countdown_timer_get_paused(countdown_timer)) {
    if (countdown_timer_get_current_time(countdown_timer) <= 0) {
      countdown_timer_update(countdown_timer, countdown_timer_get_duration(countdown_timer), false);
    }
    // push the Timeline pin
    if (countdown_timer_get_duration(countdown_timer) >= TIMELINE_MIN_LENGTH) {
      phone_send_pin(countdown_timer);
    }
    // start the timer
    countdown_timer_start(countdown_timer);
  } else {
    // delete the Timeline pin
    if (countdown_timer_get_duration(countdown_timer) >= TIMELINE_MIN_LENGTH) {
      phone_delete_pin(countdown_timer);
      countdown_timer_rand_id(countdown_timer, &s_countdown_timer_id_max);
    }
    // stop the timer
    countdown_timer_stop(countdown_timer, &s_countdown_timer_id_max);
  }
  // refresh DetailWindow
  detail_window_deep_refresh(s_detail_window);

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * performs the actual deletion of a timer (feature 7)
 *
 * Split out from the DetailWindow delete callback so it can be invoked from the
 * confirmation ActionMenu below rather than firing immediately on DOWN.
 */

static void prv_perform_delete(CountdownTimer *countdown_timer) {
  // delete the Timeline pin
  if (countdown_timer_get_duration(countdown_timer) >= TIMELINE_MIN_LENGTH) {
    phone_delete_pin(countdown_timer);
  }

  // delete the timer
  int16_t timer_index = countdown_timer_list_get_timer_index(s_countdown_timers,
    s_countdown_timers_count, countdown_timer);
  countdown_timer_destroy(countdown_timer);
  countdown_timer_list_remove(s_countdown_timers, &s_countdown_timers_count, timer_index);
  // features 1+2: rebuild the sorted prefab+active display list after removal
  prv_sort_countdown_timers();
  // reload MenuWindow data (no idea why, but this must be called twice or when the last timer
  // is deleted, the "+" cell is stuck at the short cell height)
  menu_window_reload_data(s_menu_window);
  menu_window_reload_data(s_menu_window);
  // pop detail off stack
  detail_window_pop(s_detail_window, true);

  // show timer confirmation window
  popup_window_set_title(s_popup_window, "Timer Deleted");
  popup_window_set_subtitle(s_popup_window, NULL);
  popup_window_set_highlight_color(s_popup_window, PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorWhite));
#ifdef PBL_PLATFORM_APLITE
  popup_window_set_image(s_popup_window, RESOURCE_ID_IMAGE_SHREADER);
  popup_window_set_auto_close_duration(s_popup_window, 1000);
#else
  popup_window_set_pdc(s_popup_window, RESOURCE_ID_ICON_DELETED, false);
  int64_t pdc_duration = popup_window_get_pdc_duration(s_popup_window);
  popup_window_set_auto_close_duration(s_popup_window, pdc_duration);
#endif
  popup_window_remove_action_bar(s_popup_window);
  popup_window_push(s_popup_window, true);
  popup_window_refresh(s_popup_window);

  // refresh immediately
  if (s_app_timer) {
    app_timer_reschedule(s_app_timer, POPUP_REFRESH_DELAY);
  } else {
    s_app_timer = app_timer_register(POPUP_REFRESH_DELAY, app_timer_callback, NULL);
  }

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * delete confirmation (feature 7) — a custom touch+button modal, because the
 * system ActionMenu is not touch-selectable. Two options, Cancel (top) and
 * Delete (bottom): buttons move/select (Back cancels); touch long-presses a
 * row (with a blink) to activate. Works on Flint and Emery.
 */
#define CONFIRM_LP_MS    400
#define CONFIRM_DTAP_MS  350
#define CONFIRM_FLASH_MS 90
#define CONFIRM_FLASH_N  4
#define CONFIRM_SLOP     8

static Window *s_confirm_window = NULL;
static Layer  *s_confirm_layer = NULL;
static CountdownTimer *s_confirm_timer = NULL;
static int s_confirm_sel = 0;   // 0 = Cancel, 1 = Delete
#if defined(PBL_PLATFORM_EMERY)
static AppTimer *s_confirm_lp = NULL;
static AppTimer *s_confirm_flash = NULL;
static AppTimer *s_confirm_dtap_timer = NULL;
static int  s_confirm_dtap = -1;
static int  s_confirm_press = -1;
static int  s_confirm_start_y = 0;
static int  s_confirm_flash_left = 0;
static bool s_confirm_moved = false;
static bool s_confirm_flash_on = false;
#endif

static int prv_confirm_opt_top(GRect b) { return b.size.h / 3; }
static int prv_confirm_row_h(GRect b)   { return (b.size.h - prv_confirm_opt_top(b)) / 2; }

static void prv_confirm_update(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, "Delete timer?", fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
    GRect(4, STATUS_BAR_LAYER_HEIGHT + 8, b.size.w - 8, 28),
    GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  int top = prv_confirm_opt_top(b), rowh = prv_confirm_row_h(b);
  const char *labels[2] = { "Cancel", "Delete" };
  for (int i = 0; i < 2; i++) {
    GRect cell = GRect(0, top + i * rowh, b.size.w, rowh);
    bool hl = (i == s_confirm_sel);
#if defined(PBL_PLATFORM_EMERY)
    if (s_confirm_flash_left > 0 && i == s_confirm_press) {
      hl = s_confirm_flash_on;
    }
#endif
    GColor accent = (i == 1) ? PBL_IF_COLOR_ELSE(GColorRed, GColorBlack)
                             : PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorBlack);
    if (hl) {
      graphics_context_set_fill_color(ctx, accent);
      graphics_fill_rect(ctx, cell, 0, GCornerNone);
    }
    graphics_context_set_text_color(ctx, hl ? gcolor_legible_over(accent) : GColorBlack);
    GRect tr = cell;
    tr.origin.y += (rowh - 26) / 2;
    graphics_draw_text(ctx, labels[i], fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD), tr,
      GTextOverflowModeFill, GTextAlignmentCenter, NULL);
    graphics_context_set_stroke_color(ctx, GColorLightGray);
    graphics_draw_line(ctx, GPoint(0, cell.origin.y), GPoint(b.size.w, cell.origin.y));
  }
}

static void prv_confirm_activate(int sel) {
  CountdownTimer *t = s_confirm_timer;
  if (s_confirm_window) {
    window_stack_remove(s_confirm_window, true);
  }
  if (sel == 1 && t != NULL) {
    prv_perform_delete(t);
  }
}

static void prv_confirm_up(ClickRecognizerRef r, void *c) {
  s_confirm_sel = 0;
  if (s_confirm_layer) layer_mark_dirty(s_confirm_layer);
}
static void prv_confirm_down(ClickRecognizerRef r, void *c) {
  s_confirm_sel = 1;
  if (s_confirm_layer) layer_mark_dirty(s_confirm_layer);
}
static void prv_confirm_select(ClickRecognizerRef r, void *c) { prv_confirm_activate(s_confirm_sel); }
static void prv_confirm_backb(ClickRecognizerRef r, void *c)  { prv_confirm_activate(0); }
static void prv_confirm_click_config(void *c) {
  window_single_click_subscribe(BUTTON_ID_UP, prv_confirm_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_confirm_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_confirm_select);
  window_single_click_subscribe(BUTTON_ID_BACK, prv_confirm_backb);
}

#if defined(PBL_PLATFORM_EMERY)
static void prv_confirm_flash_tick(void *d) {
  s_confirm_flash = NULL;
  s_confirm_flash_left--;
  s_confirm_flash_on = !s_confirm_flash_on;
  if (s_confirm_layer) layer_mark_dirty(s_confirm_layer);
  if (s_confirm_flash_left > 0) {
    s_confirm_flash = app_timer_register(CONFIRM_FLASH_MS, prv_confirm_flash_tick, NULL);
  } else {
    int opt = s_confirm_press;
    s_confirm_press = -1;
    prv_confirm_activate(opt);
  }
}
static void prv_confirm_start_flash(int opt) {
  s_confirm_sel = opt;
  s_confirm_press = opt;
  s_confirm_flash_left = CONFIRM_FLASH_N;
  s_confirm_flash_on = false;
  if (s_confirm_layer) layer_mark_dirty(s_confirm_layer);
  if (s_confirm_flash) app_timer_cancel(s_confirm_flash);
  s_confirm_flash = app_timer_register(CONFIRM_FLASH_MS, prv_confirm_flash_tick, NULL);
}
static void prv_confirm_lp_fire(void *d) {
  s_confirm_lp = NULL;
  if (s_confirm_press < 0 || s_confirm_moved) {
    return;
  }
  prv_confirm_start_flash(s_confirm_press);  // long-press held & still
}
static void prv_confirm_dtap_timeout(void *d) {
  s_confirm_dtap_timer = NULL;
  s_confirm_dtap = -1;
}
static void prv_confirm_touch(const TouchEvent *e, void *ctx) {
  if (s_confirm_layer == NULL) {
    return;
  }
  GRect b = layer_get_bounds(s_confirm_layer);
  int top = prv_confirm_opt_top(b), rowh = prv_confirm_row_h(b);
  switch (e->type) {
    case TouchEvent_Touchdown: {
      s_confirm_start_y = e->y;
      s_confirm_moved = false;
      int opt = (e->y < top) ? -1 : ((e->y < top + rowh) ? 0 : 1);
      s_confirm_press = opt;
      if (s_confirm_lp) {
        app_timer_cancel(s_confirm_lp);
        s_confirm_lp = NULL;
      }
      if (opt >= 0 && config_long_press_activates()) {
        s_confirm_lp = app_timer_register(CONFIRM_LP_MS, prv_confirm_lp_fire, NULL);
      }
      break;
    }
    case TouchEvent_PositionUpdate:
      if (e->y - s_confirm_start_y > CONFIRM_SLOP || s_confirm_start_y - e->y > CONFIRM_SLOP) {
        s_confirm_moved = true;
        if (s_confirm_lp) {
          app_timer_cancel(s_confirm_lp);
          s_confirm_lp = NULL;
        }
      }
      break;
    case TouchEvent_Liftoff: {
      bool short_tap = !s_confirm_moved && s_confirm_press >= 0;
      int opt = s_confirm_press;
      if (s_confirm_lp) {
        app_timer_cancel(s_confirm_lp);
        s_confirm_lp = NULL;
      }
      if (short_tap && config_double_tap_activates()) {
        if (s_confirm_dtap_timer != NULL && s_confirm_dtap == opt) {  // second tap
          app_timer_cancel(s_confirm_dtap_timer);
          s_confirm_dtap_timer = NULL;
          s_confirm_dtap = -1;
          prv_confirm_start_flash(opt);
        } else {  // first tap
          if (s_confirm_dtap_timer) app_timer_cancel(s_confirm_dtap_timer);
          s_confirm_dtap = opt;
          s_confirm_dtap_timer = app_timer_register(CONFIRM_DTAP_MS, prv_confirm_dtap_timeout, NULL);
        }
      }
      break;
    }
  }
}
#endif

static void prv_confirm_appear(Window *w) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_confirm_touch, NULL);
#endif
}
static void prv_confirm_disappear(Window *w) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
  if (s_confirm_lp) { app_timer_cancel(s_confirm_lp); s_confirm_lp = NULL; }
  if (s_confirm_flash) { app_timer_cancel(s_confirm_flash); s_confirm_flash = NULL; }
  if (s_confirm_dtap_timer) { app_timer_cancel(s_confirm_dtap_timer); s_confirm_dtap_timer = NULL; }
  s_confirm_flash_left = 0;
#endif
}
static void prv_confirm_load(Window *w) {
  s_confirm_layer = layer_create(layer_get_bounds(window_get_root_layer(w)));
  layer_set_update_proc(s_confirm_layer, prv_confirm_update);
  layer_add_child(window_get_root_layer(w), s_confirm_layer);
  window_set_click_config_provider(w, prv_confirm_click_config);
}
static void prv_confirm_unload(Window *w) {
  layer_destroy(s_confirm_layer);
  s_confirm_layer = NULL;
  window_destroy(s_confirm_window);
  s_confirm_window = NULL;
}

/*
 * DetailWindow delete timer callback — open the confirmation modal
 */
static void detail_window_delete_timer_callback(CountdownTimer *countdown_timer, void *context) {
  s_confirm_timer = countdown_timer;
  s_confirm_sel = 0;  // default to Cancel
  s_confirm_window = window_create();
  window_set_window_handlers(s_confirm_window, (WindowHandlers){
    .load = prv_confirm_load,
    .unload = prv_confirm_unload,
    .appear = prv_confirm_appear,
    .disappear = prv_confirm_disappear,
  });
  window_stack_push(s_confirm_window, true);
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*
 * MenuWindow get timer callback
 * gets a pointer to a timer at a specific index
 */

static CountdownTimer *menu_window_get_timer_callback(uint8_t index, void *context) {
  if (index < s_countdown_timers_count) {
    return s_countdown_timers[index];
  }
  // error handling
  APP_LOG(APP_LOG_LEVEL_ERROR, "Attempted to access timer outside array bounds");
  return NULL;
}



/*
 * MenuWindow get timer count callback
 * get the number of active timers
 */

static uint8_t menu_window_get_timer_count_callback(void *context) {
  return s_countdown_timers_count;
}



/*
 * MenuWindow click callback
 */

static void menu_window_click_callback(uint8_t index, void *context) {
  // row 0 is the "+" — create a new timer via the setting window (which now
  // hosts the pre-fab presets); other rows open that active timer's detail view
  if (index == 0) {
    setting_window_set_timer(s_setting_window, NULL);
    setting_window_push(s_setting_window, true);
  } else if (index - 1 < s_countdown_timers_count) {
    detail_window_set_countdown_timer(s_detail_window, s_countdown_timers[index - 1]);
    detail_window_push(s_detail_window, true);
    detail_window_deep_refresh(s_detail_window);
    if (s_app_timer != NULL) {
      app_timer_reschedule(s_app_timer, MIN_REFRESH_DELAY);
    }
  }

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}



/*******************************************************************************
 * INITIALIZE AND DEINITIALIZE
 */

/*
 * initialize the program
 */

// AppMessage config from the phone (Clay). Persisted in config_handle_inbox;
// presets/snooze/vibe are read fresh where used, so just refresh the menu.
static void prv_config_inbox_received(DictionaryIterator *iter, void *context) {
  config_handle_inbox(iter);
  if (s_menu_window != NULL) {
    menu_window_refresh(s_menu_window);
  }
}

static void initialize(void) {
  // load settings, then connect to phone (register our config inbox first so it
  // survives phone_connect opening AppMessage)
  config_load();
  app_message_register_inbox_received(prv_config_inbox_received);
  // connect to phone
  phone_connect();
  // load the CountdownTimer data
  if (persist_exists(COUNTDOWN_TIMER_PERSIST_KEY)) {
    countdown_timer_list_load(s_countdown_timers, COUNTDOWN_TIMERS_MAX,
      &s_countdown_timers_count, COUNTDOWN_TIMER_PERSIST_KEY);
  }
  if (persist_exists(COUNTDOWN_TIMER_ID_PERSIST_KEY)) {
    s_countdown_timer_id_max = persist_read_int(COUNTDOWN_TIMER_ID_PERSIST_KEY);
  }
  // present the loaded active timers sorted by duration (feature 2)
  prv_sort_countdown_timers();
  // cancel wakeup
  wakeup_cancel_all();

  // create menu window
  MenuWindowCallbacks menu_callbacks = {
    .get_timer = menu_window_get_timer_callback,
    .get_timer_count = menu_window_get_timer_count_callback,
    .clicked = menu_window_click_callback,
  };
  s_menu_window = menu_window_create(menu_callbacks, true);
  menu_window_set_highlight_color(s_menu_window, PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorBlack));
  menu_window_refresh(s_menu_window);

  // create detail window
  DetailWindowCallbacks detail_callbacks = {
    .edit_timer = detail_window_edit_timer_callback,
    .playpause_timer = detail_window_playpause_timer_callback,
    .delete_timer = detail_window_delete_timer_callback,
  };
  s_detail_window = detail_window_create(detail_callbacks);
  detail_window_set_highlight_color(s_detail_window,PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorWhite));

  // create setting window
  SettingWindowCallbacks setting_callbacks = {
    .setting_complete = setting_window_complete_callback,
  };
  s_setting_window = setting_window_create(setting_callbacks);
  setting_window_set_highlight_color(s_setting_window, PBL_IF_COLOR_ELSE(GColorPictonBlue, GColorBlack));

  // create pop-up window
  PopupWindowCallbacks popup_callbacks = {
    .up_click = popup_window_snooze_timer_callback,
    .down_click = popup_window_stop_timer_callback,
  };
  s_popup_window = popup_window_create();
  popup_window_set_action_bar_callbacks(s_popup_window, popup_callbacks);

  // check wakeup in case launched by pin
  if (launch_reason() == APP_LAUNCH_TIMELINE_ACTION) {
    uint32_t args = launch_get_args() % PIN_ACTION_CODE_TRUNCATION_LEVEL;
    if (args == PIN_LAUNCH_ARGS_OPEN) {
      CountdownTimer *countdown_timer = countdown_timer_list_get_timer_by_id(s_countdown_timers,
        s_countdown_timers_count, launch_get_args() / PIN_ACTION_CODE_TRUNCATION_LEVEL);
      if (countdown_timer != NULL) {
        // show timer in detail window
        detail_window_set_countdown_timer(s_detail_window, countdown_timer);
        detail_window_push(s_detail_window, true);
        detail_window_deep_refresh(s_detail_window);
      }
    }
  }

  // open the setting screen straight away if there are no timers yet
  if (s_countdown_timers_count == 0) {
    setting_window_set_timer(s_setting_window, NULL);
    setting_window_push(s_setting_window, true);
  }

  // start the main update timer
  s_app_timer = app_timer_register(prv_get_next_refresh_delay(), app_timer_callback, NULL);

  // log activity
  s_last_activity = countdown_timer_get_epoch_ms();
}

static void prv_add_slice(AppGlanceReloadSession *session, const char *str, time_t expiration_time) {
  const AppGlanceSlice slice = {
    .layout.subtitle_template_string = str,
    .expiration_time = expiration_time
  };
  AppGlanceResult result = app_glance_add_slice(session, slice);
  if (result != APP_GLANCE_RESULT_SUCCESS) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Error : %d", result);
  }
}

// update app glance
static void prv_update_app_glance(AppGlanceReloadSession *session, size_t limit, void *context) {
  // Ensure we have sufficient slices
  if (limit < 1) {
    return;
  }

  time_t expiration_time = APP_GLANCE_SLICE_NO_EXPIRATION;

  CountdownTimer *countdown_timer = countdown_timer_list_get_closest_timer(s_countdown_timers,
    s_countdown_timers_count);

  if (countdown_timer != NULL) {
    expiration_time = time(NULL) + countdown_timer_get_current_time(countdown_timer) / 1000; // expires when the timer is ended
    char buff_glance[40] = {0}; // {time_until(4294967295)|format('%fT')}
    snprintf(buff_glance, sizeof(buff_glance), "{time_until(%ld)|format('%%fT')}", expiration_time);
    prv_add_slice(session, buff_glance, expiration_time);
  } else {
    countdown_timer = countdown_timer_list_get_last_updated_timer(s_countdown_timers, s_countdown_timers_count);
    if (countdown_timer != NULL) {
      expiration_time = countdown_timer_get_last_update(countdown_timer) + SECONDS_PER_HOUR;
      if (expiration_time > time(NULL)) { // don't display the appglance if the timer is paused for > 1 hour
        prv_add_slice(session, countdown_timer_format_own_buff(countdown_timer), expiration_time);
      }
    }
  }
}


/*
 * deinitialize the program
 */

static void deinitialize(void) {
  // cancel the timer if it is still registered
  if (s_app_timer != NULL) {
    app_timer_cancel(s_app_timer);
  }
  // disconnect from phone
  phone_disconnect();

  // persist state
  persist_write_int(PERSIST_VERSION_KEY, PERSIST_VERSION);
  persist_write_int(COUNTDOWN_TIMER_ID_PERSIST_KEY, s_countdown_timer_id_max);
  countdown_timer_list_save(s_countdown_timers, s_countdown_timers_count,
    COUNTDOWN_TIMER_PERSIST_KEY);
  // schedule the wakeup
  CountdownTimer *countdown_timer = countdown_timer_list_get_closest_timer(s_countdown_timers,
    s_countdown_timers_count);
  if (countdown_timer != NULL) {
    time_t timestamp = time(NULL) + countdown_timer_get_current_time(countdown_timer) / 1000;
    // add one second to ensure it opens straight to the PopupWindow
    wakeup_schedule(timestamp + 1, 0, true);
  }

  // update appglance
  app_glance_reload(prv_update_app_glance, NULL);

  // destroy classes
  popup_window_destroy(s_popup_window);
  setting_window_destroy(s_setting_window);
  detail_window_destroy(s_detail_window);
  menu_window_destroy(s_menu_window);
  countdown_timer_list_destroy_all(s_countdown_timers, &s_countdown_timers_count);
#if defined(PBL_MICROPHONE)
  if (s_dictation_session != NULL) {
    dictation_session_destroy(s_dictation_session);
    s_dictation_session = NULL;
  }
#endif
}



/*
 * main entry point
 */

int main(void) {
  initialize();
  app_event_loop();
  deinitialize();
}
