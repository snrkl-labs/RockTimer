/*******************************************************************************
 * FILENAME :        menu_window.c
 *
 * DESCRIPTION :
 *      A MenuWindow showing the list of active timers over a custom scrolling
 *      Layer (no MenuLayer): drag to scroll with inertial fling, long-press a
 *      row to open it (with a brief flash), buttons still work (UP/DOWN move the
 *      selection, SELECT opens it). Touch physics ported from PebbleAlarmApp.
 *
 * AUTHOR :     Eric Phillips        START DATE :    07/10/15
 *
 */

#include <pebble.h>
#include "menu_window.h"
#include "countdown_timer.h"
#include "rocktimer_config.h"

// Constants
#ifdef PBL_ROUND
#define MENU_CELL_PROG_BORDER 20
#define MENU_CELL_PROG_THICK 3
#else
#define MENU_CELL_PROG_BORDER 10
#define MENU_CELL_PROG_THICK 2
#endif
#define MENU_CELL_TEXT_Y_BUFF_RATIO 0.2

// Cell height must fit the two-line named layout (name + time) plus the progress
// bar. Taller on Emery for its bigger fonts. It is also the touch row-mapping
// unit, so cells are a uniform height.
#if defined(PBL_PLATFORM_EMERY)
#define MENU_CELL_H 64
#define MENU_TIME_FONT_KEY FONT_KEY_GOTHIC_28_BOLD        // unnamed active time
#define MENU_NAME_FONT_KEY FONT_KEY_GOTHIC_28_BOLD        // name line in a named cell
#define MENU_NAMED_TIME_FONT_KEY FONT_KEY_GOTHIC_24       // time line beneath a name
#define MENU_NAME_LINE_H 30
#define MENU_NAMED_TIME_LINE_H 24
#else
#define MENU_CELL_H 50
#define MENU_TIME_FONT_KEY FONT_KEY_GOTHIC_24_BOLD
#define MENU_NAME_FONT_KEY FONT_KEY_GOTHIC_24_BOLD
#define MENU_NAMED_TIME_FONT_KEY FONT_KEY_GOTHIC_18
#define MENU_NAME_LINE_H 24
#define MENU_NAMED_TIME_LINE_H 18
#endif

// Touch tuning (ported from PebbleAlarmApp's custom scroll layer)
#define TAP_SLOP_PX     8      // movement under this during a press = a press, not a drag
#define FLING_TICK_MS   33     // ~30fps momentum decay loop
#define FLING_GAIN      2      // release velocity -> initial momentum multiplier
#define FLING_FRICT_N   80     // momentum *= 80/100 each tick
#define FLING_FRICT_D   100
#define FLING_MIN_PX    2      // stop below this momentum
#define LONG_PRESS_MS   400    // hold (without moving) this long to select a row
#define DOUBLE_TAP_MS   350    // second tap within this window = a double tap
#define FLASH_MS        90     // per blink toggle before the row opens
#define FLASH_TOGGLES   4      // invert/uninvert blinks on select



/*******************************************************************************
 * STRUCTURE DEFINITION
 */

struct MenuWindow {
  Window      *window;    //< main window
  Layer       *list;      //< custom scrolling list layer
  StatusBarLayer *status; //< status bar
  GBitmap     *play_icon, *pause_icon;    //< row icons
  GColor      highlight_color;            //< selection / flash colour
  MenuWindowCallbacks callbacks;          //< data + click callbacks
};

// The touch service is global (one handler), so the scroll/selection state for
// the active menu window lives here.
static MenuWindow *s_active = NULL;
static int  s_scroll_y = 0;      //< pixel scroll offset
static int  s_sel_row = 0;       //< highlighted row (button navigation)

#if defined(PBL_PLATFORM_EMERY)
// touch-only state (drag / fling / long-press)
static int  s_flash_row = -1;    //< row flashing before it opens (-1 when none)
static int  s_touch_start_y = 0;
static int  s_touch_start_scroll = 0;
static int  s_touch_last_y = 0;
static int  s_touch_vel = 0;
static bool s_touch_moved = false;
static int  s_momentum = 0;
static AppTimer *s_fling_timer = NULL;
static AppTimer *s_lp_timer = NULL;
static AppTimer *s_flash_timer = NULL;
static int  s_press_row = -1;    //< row under a current press (candidate)
static int  s_flash_left = 0;    //< remaining blink toggles before opening
static bool s_flash_on = false;  //< current blink phase
static AppTimer *s_dtap_timer = NULL;  //< double-tap window
static int  s_dtap_row = -1;           //< row of the first tap
#endif



/*******************************************************************************
 * GEOMETRY HELPERS
 */

static uint16_t prv_rows(MenuWindow *mw) {
  return mw->callbacks.get_timer_count(NULL) + 1;  // row 0 is "+"
}

static int prv_view_h(MenuWindow *mw) {
  return layer_get_bounds(mw->list).size.h;
}

static int prv_content_h(MenuWindow *mw) {
  return prv_rows(mw) * MENU_CELL_H;
}

static int prv_max_scroll(MenuWindow *mw) {
  int m = prv_content_h(mw) - prv_view_h(mw);
  return m > 0 ? m : 0;
}

static void prv_clamp_scroll(MenuWindow *mw) {
  if (s_scroll_y < 0) {
    s_scroll_y = 0;
  }
  int m = prv_max_scroll(mw);
  if (s_scroll_y > m) {
    s_scroll_y = m;
  }
}

static void prv_ensure_visible(MenuWindow *mw) {
  int top = s_sel_row * MENU_CELL_H;
  int bot = top + MENU_CELL_H;
  if (top < s_scroll_y) {
    s_scroll_y = top;
  } else if (bot > s_scroll_y + prv_view_h(mw)) {
    s_scroll_y = bot - prv_view_h(mw);
  }
  prv_clamp_scroll(mw);
}



/*******************************************************************************
 * DRAWING
 */

// Draw the countdown progress bar along the bottom of a cell.
static void prv_draw_progress(GContext *ctx, GRect cell, int32_t progress, GColor fg) {
  if (progress <= 0) {
    return;
  }
  GRect prg = GRect(cell.origin.x + MENU_CELL_PROG_BORDER,
                    cell.origin.y + cell.size.h - MENU_CELL_PROG_THICK - 3,
                    cell.size.w - MENU_CELL_PROG_BORDER * 2, MENU_CELL_PROG_THICK);
  graphics_context_set_fill_color(ctx, GColorLightGray);
  graphics_fill_rect(ctx, prg, 1, GCornersAll);
  prg.size.w = prg.size.w * progress / TRIG_MAX_ANGLE;
  graphics_context_set_fill_color(ctx, fg);
  graphics_fill_rect(ctx, prg, 1, GCornersAll);
}

// Draw the play/pause icon at the left of a cell, vertically centred.
static int16_t prv_draw_icon(GContext *ctx, GRect cell, GBitmap *icon, bool hl) {
  if (!icon) {
    return 0;
  }
  GRect ib = gbitmap_get_bounds(icon);
#ifdef PBL_COLOR
  graphics_context_set_compositing_mode(ctx, GCompOpAnd);
#else
  graphics_context_set_compositing_mode(ctx, hl ? GCompOpAssignInverted : GCompOpAssign);
#endif
  graphics_draw_bitmap_in_rect(ctx, icon,
    GRect(cell.origin.x, cell.origin.y + (cell.size.h - ib.size.h) / 2, ib.size.w, ib.size.h));
  graphics_context_set_compositing_mode(ctx, GCompOpAssign);
  return ib.size.w;
}

static void prv_draw_timer_row(GContext *ctx, GRect cell, CountdownTimer *timer, bool hl,
                               MenuWindow *mw) {
  GColor fg = hl ? gcolor_legible_over(mw->highlight_color) : GColorBlack;
  graphics_context_set_text_color(ctx, fg);
  char *buff = countdown_timer_format_own_buff(timer);
  GBitmap *icon = countdown_timer_get_paused(timer) ? mw->pause_icon : mw->play_icon;
  int16_t icon_w = prv_draw_icon(ctx, cell, icon, hl);

  int32_t progress = TRIG_MAX_ANGLE * countdown_timer_get_current_time(timer) /
    countdown_timer_get_duration(timer);
  if (progress >= TRIG_MAX_ANGLE) {
    progress = 0;
  }

  int16_t text_x = cell.origin.x + icon_w + 2;
  int16_t text_w = cell.size.w - (icon_w + 2) - 4;

  if (countdown_timer_has_name(timer)) {
    // two-line: name (clamped to one line) over the time
    int16_t block = MENU_NAME_LINE_H + MENU_NAMED_TIME_LINE_H;
    int16_t top = cell.origin.y + (cell.size.h - (MENU_CELL_PROG_THICK + 4) - block) / 2;
    if (top < cell.origin.y) {
      top = cell.origin.y;
    }
    graphics_draw_text(ctx, countdown_timer_get_name(timer),
      fonts_get_system_font(MENU_NAME_FONT_KEY), GRect(text_x, top, text_w, MENU_NAME_LINE_H),
      GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    graphics_draw_text(ctx, buff, fonts_get_system_font(MENU_NAMED_TIME_FONT_KEY),
      GRect(text_x, top + MENU_NAME_LINE_H, text_w, MENU_NAMED_TIME_LINE_H),
      GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  } else {
    GFont font = fonts_get_system_font(MENU_TIME_FONT_KEY);
    GSize ts = graphics_text_layout_get_content_size(buff, font,
      GRect(0, 0, text_w, cell.size.h), GTextOverflowModeFill, GTextAlignmentLeft);
    int16_t ty = cell.origin.y + (cell.size.h - ts.h) / 2 - ts.h * MENU_CELL_TEXT_Y_BUFF_RATIO;
    graphics_draw_text(ctx, buff, font, GRect(text_x, ty, text_w, ts.h),
      GTextOverflowModeFill, GTextAlignmentLeft, NULL);
  }
  prv_draw_progress(ctx, cell, progress, fg);
}

static void prv_list_update_proc(Layer *layer, GContext *ctx) {
  MenuWindow *mw = s_active;
  if (mw == NULL) {
    return;
  }
  GRect b = layer_get_bounds(layer);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  uint16_t rows = prv_rows(mw);
  for (uint16_t row = 0; row < rows; row++) {
    int y = row * MENU_CELL_H - s_scroll_y;
    if (y + MENU_CELL_H < 0 || y > b.size.h) {
      continue;  // off-screen
    }
    GRect cell = GRect(0, y, b.size.w, MENU_CELL_H);
    bool hl = (row == (uint16_t)s_sel_row);
#if defined(PBL_PLATFORM_EMERY)
    if (s_flash_left > 0 && row == (uint16_t)s_flash_row) {
      hl = s_flash_on;  // blink the row being selected
    }
#endif
    if (hl) {
      graphics_context_set_fill_color(ctx, mw->highlight_color);
      graphics_fill_rect(ctx, cell, 0, GCornerNone);
    }
    if (row == 0) {
      graphics_context_set_text_color(ctx, hl ? gcolor_legible_over(mw->highlight_color)
                                              : GColorBlack);
      GRect tr = cell;
      tr.origin.y += (cell.size.h - 30) / 2;
      graphics_draw_text(ctx, "+", fonts_get_system_font(FONT_KEY_GOTHIC_28), tr,
        GTextOverflowModeFill, GTextAlignmentCenter, NULL);
    } else {
      CountdownTimer *timer = mw->callbacks.get_timer(row - 1, mw);
      if (timer) {
        prv_draw_timer_row(ctx, cell, timer, hl, mw);
      }
    }
    // separator line
    graphics_context_set_stroke_color(ctx, GColorLightGray);
    graphics_draw_line(ctx, GPoint(0, y + MENU_CELL_H - 1), GPoint(b.size.w, y + MENU_CELL_H - 1));
  }
}



/*******************************************************************************
 * ACTIVATION (open a row) + FLASH
 */

static void prv_activate_row(MenuWindow *mw, int row) {
  if (row < 0 || row >= (int)prv_rows(mw)) {
    return;
  }
  mw->callbacks.clicked(row, mw);
}

#if defined(PBL_PLATFORM_EMERY)
// Blink the pressed row (invert/uninvert a few times) then open it, so the
// long-press registers visibly.
static void prv_flash_tick(void *data) {
  s_flash_timer = NULL;
  s_flash_left--;
  s_flash_on = !s_flash_on;
  if (s_active && s_active->list) {
    layer_mark_dirty(s_active->list);
  }
  if (s_flash_left > 0) {
    s_flash_timer = app_timer_register(FLASH_MS, prv_flash_tick, NULL);
  } else {
    int row = s_flash_row;
    s_flash_row = -1;
    if (s_active) {
      layer_mark_dirty(s_active->list);
      prv_activate_row(s_active, row);
    }
  }
}

static void prv_flash_and_activate(MenuWindow *mw, int row) {
  s_sel_row = row;
  s_flash_row = row;
  s_flash_left = FLASH_TOGGLES;
  s_flash_on = false;  // it's drawn highlighted by default, so start by clearing it
  if (mw->list) {
    layer_mark_dirty(mw->list);
  }
  if (s_flash_timer) {
    app_timer_cancel(s_flash_timer);
  }
  s_flash_timer = app_timer_register(FLASH_MS, prv_flash_tick, NULL);
}



/*******************************************************************************
 * FLING (inertial scroll)
 */

static void prv_fling_tick(void *context) {
  s_fling_timer = NULL;
  if (s_momentum == 0 || s_active == NULL) {
    return;
  }
  int before = s_scroll_y;
  s_scroll_y += s_momentum;
  prv_clamp_scroll(s_active);
  layer_mark_dirty(s_active->list);
  if (s_scroll_y == before) {  // hit a bound
    s_momentum = 0;
    return;
  }
  s_momentum = s_momentum * FLING_FRICT_N / FLING_FRICT_D;
  if (s_momentum < FLING_MIN_PX && s_momentum > -FLING_MIN_PX) {
    s_momentum = 0;
    return;
  }
  s_fling_timer = app_timer_register(FLING_TICK_MS, prv_fling_tick, NULL);
}

static void prv_fling_stop(void) {
  if (s_fling_timer) {
    app_timer_cancel(s_fling_timer);
    s_fling_timer = NULL;
  }
  s_momentum = 0;
}



/*******************************************************************************
 * TOUCH
 */

static void prv_lp_cancel(void) {
  if (s_lp_timer) {
    app_timer_cancel(s_lp_timer);
    s_lp_timer = NULL;
  }
  s_press_row = -1;
}

static void prv_long_press(void *data) {
  s_lp_timer = NULL;
  if (s_active == NULL || s_press_row < 0 || s_touch_moved) {
    return;
  }
  prv_flash_and_activate(s_active, s_press_row);  // long-press held & still -> open
  s_press_row = -1;
}

static void prv_dtap_timeout(void *data) {
  s_dtap_timer = NULL;
  s_dtap_row = -1;
}

static void prv_touch_handler(const TouchEvent *event, void *context) {
  MenuWindow *mw = s_active;
  if (mw == NULL || mw->list == NULL) {
    return;
  }
  int list_top = layer_get_frame(mw->list).origin.y;  // below the status bar
  switch (event->type) {
    case TouchEvent_Touchdown: {
      prv_fling_stop();  // a new touch halts any glide
      s_touch_start_y = event->y;
      s_touch_start_scroll = s_scroll_y;
      s_touch_last_y = event->y;
      s_touch_vel = 0;
      s_touch_moved = false;
      // candidate row under the finger, for a possible long-press
      int row = (s_scroll_y + (event->y - list_top)) / MENU_CELL_H;
      s_press_row = (row >= 0 && row < (int)prv_rows(mw)) ? row : -1;
      if (s_lp_timer) {
        app_timer_cancel(s_lp_timer);
        s_lp_timer = NULL;
      }
      if (config_long_press_activates()) {
        s_lp_timer = app_timer_register(LONG_PRESS_MS, prv_long_press, NULL);
      }
      break;
    }
    case TouchEvent_PositionUpdate: {
      int dy = event->y - s_touch_start_y;
      if (dy > TAP_SLOP_PX || dy < -TAP_SLOP_PX) {
        s_touch_moved = true;
        prv_lp_cancel();  // it's a drag, not a press
      }
      s_touch_vel = event->y - s_touch_last_y;
      s_touch_last_y = event->y;
      s_scroll_y = s_touch_start_scroll - dy;
      prv_clamp_scroll(mw);
      layer_mark_dirty(mw->list);
      break;
    }
    case TouchEvent_Liftoff: {
      bool short_tap = !s_touch_moved && s_press_row >= 0;  // LP hadn't fired
      int tap_row = s_press_row;
      if (s_lp_timer) {
        app_timer_cancel(s_lp_timer);
        s_lp_timer = NULL;
      }
      if (s_touch_moved) {
        // fling: keep scrolling in the drag direction (scroll = -finger)
        s_momentum = -s_touch_vel * FLING_GAIN;
        if (s_momentum >= FLING_MIN_PX || s_momentum <= -FLING_MIN_PX) {
          if (s_fling_timer) {
            app_timer_cancel(s_fling_timer);
          }
          s_fling_timer = app_timer_register(FLING_TICK_MS, prv_fling_tick, NULL);
        }
      } else if (short_tap && config_double_tap_activates()) {
        if (s_dtap_timer != NULL && s_dtap_row == tap_row) {  // second tap -> open
          app_timer_cancel(s_dtap_timer);
          s_dtap_timer = NULL;
          s_dtap_row = -1;
          prv_flash_and_activate(mw, tap_row);
        } else {  // first tap -> arm the double-tap window
          if (s_dtap_timer) {
            app_timer_cancel(s_dtap_timer);
          }
          s_dtap_row = tap_row;
          s_dtap_timer = app_timer_register(DOUBLE_TAP_MS, prv_dtap_timeout, NULL);
        }
      }
      s_press_row = -1;
      break;
    }
  }
}
#endif



/*******************************************************************************
 * BUTTONS
 */

static void prv_up_click(ClickRecognizerRef r, void *context) {
  MenuWindow *mw = (MenuWindow*)context;
  if (s_sel_row > 0) {
    s_sel_row--;
  }
  prv_ensure_visible(mw);
  layer_mark_dirty(mw->list);
}

static void prv_down_click(ClickRecognizerRef r, void *context) {
  MenuWindow *mw = (MenuWindow*)context;
  if (s_sel_row < (int)prv_rows(mw) - 1) {
    s_sel_row++;
  }
  prv_ensure_visible(mw);
  layer_mark_dirty(mw->list);
}

static void prv_select_click(ClickRecognizerRef r, void *context) {
  prv_activate_row((MenuWindow*)context, s_sel_row);
}

static void prv_click_config(void *context) {
  window_set_click_context(BUTTON_ID_UP, context);
  window_set_click_context(BUTTON_ID_DOWN, context);
  window_set_click_context(BUTTON_ID_SELECT, context);
  window_single_click_subscribe(BUTTON_ID_UP, prv_up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, prv_down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select_click);
}



/*******************************************************************************
 * WINDOW LIFECYCLE
 */

static void prv_window_appear(Window *window) {
  s_active = window_get_user_data(window);
#if defined(PBL_PLATFORM_EMERY)
  touch_service_subscribe(prv_touch_handler, NULL);
#endif
}

static void prv_window_disappear(Window *window) {
#if defined(PBL_PLATFORM_EMERY)
  touch_service_unsubscribe();
  prv_fling_stop();
  prv_lp_cancel();
  if (s_dtap_timer) {
    app_timer_cancel(s_dtap_timer);
    s_dtap_timer = NULL;
    s_dtap_row = -1;
  }
#endif
}



/*******************************************************************************
 * API
 */

MenuWindow *menu_window_create(MenuWindowCallbacks menu_window_callbacks, bool animated) {
  MenuWindow *menu_window = (MenuWindow*)malloc(sizeof(MenuWindow));
  if (!menu_window) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Failed to create MenuWindow");
    return NULL;
  }
  *menu_window = (MenuWindow) { .callbacks = menu_window_callbacks,
                                .highlight_color = GColorBlack };
  menu_window->play_icon = gbitmap_create_with_resource(RESOURCE_ID_IMAGE_PLAY_TRANS_WHITE);
  menu_window->pause_icon = gbitmap_create_with_resource(RESOURCE_ID_IMAGE_PAUSE_TRANS_WHITE);
  menu_window->window = window_create();
  if (!menu_window->window) {
    free(menu_window);
    return NULL;
  }
  window_set_user_data(menu_window->window, menu_window);
  window_set_window_handlers(menu_window->window, (WindowHandlers){
    .appear = prv_window_appear,
    .disappear = prv_window_disappear,
  });

  Layer *root = window_get_root_layer(menu_window->window);
  GRect bounds = layer_get_frame(root);
  menu_window->list = layer_create(GRect(0, STATUS_BAR_LAYER_HEIGHT, bounds.size.w,
                                         bounds.size.h - STATUS_BAR_LAYER_HEIGHT));
  layer_set_update_proc(menu_window->list, prv_list_update_proc);
  layer_add_child(root, menu_window->list);

  menu_window->status = status_bar_layer_create();
  status_bar_layer_set_colors(menu_window->status, GColorClear, GColorBlack);
  layer_add_child(root, status_bar_layer_get_layer(menu_window->status));

  window_set_click_config_provider_with_context(menu_window->window, prv_click_config, menu_window);

  s_active = menu_window;
  s_scroll_y = 0;
  s_sel_row = 0;
  window_stack_push(menu_window->window, animated);
  return menu_window;
}

void menu_window_destroy(MenuWindow *menu_window) {
  if (menu_window == NULL) {
    return;
  }
  if (s_active == menu_window) {
    s_active = NULL;
  }
  status_bar_layer_destroy(menu_window->status);
  layer_destroy(menu_window->list);
  window_destroy(menu_window->window);
  gbitmap_destroy(menu_window->play_icon);
  gbitmap_destroy(menu_window->pause_icon);
  free(menu_window);
}

bool menu_window_get_topmost_window(MenuWindow *menu_window) {
  return window_stack_get_top_window() == menu_window->window;
}

void menu_window_refresh(MenuWindow *menu_window) {
  layer_mark_dirty(menu_window->list);
}

void menu_window_reload_data(MenuWindow *menu_window) {
  // keep selection / scroll valid after the timer count changes
  if (s_sel_row >= (int)prv_rows(menu_window)) {
    s_sel_row = prv_rows(menu_window) - 1;
  }
  if (s_sel_row < 0) {
    s_sel_row = 0;
  }
  prv_clamp_scroll(menu_window);
  layer_mark_dirty(menu_window->list);
}

void menu_window_set_highlight_color(MenuWindow *menu_window, GColor color) {
  menu_window->highlight_color = color;
  if (menu_window->list) {
    layer_mark_dirty(menu_window->list);
  }
}
