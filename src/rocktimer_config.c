#include <pebble.h>
#include "rocktimer_config.h"

#define CONFIG_PERSIST_KEY 55010101

RockConfig g_config;

static void prv_set_defaults(void) {
  static const uint8_t defaults[] = {5, 10, 15, 30, 45};
  g_config.preset_count = sizeof(defaults);
  for (uint8_t i = 0; i < g_config.preset_count; i++) {
    g_config.presets[i] = defaults[i];
  }
  g_config.activation = ACT_LONG_PRESS;
  g_config.snooze_secs = 60;
  g_config.vibe = VIBE_SHORT;
}

void config_load(void) {
  if (persist_exists(CONFIG_PERSIST_KEY) &&
      persist_get_size(CONFIG_PERSIST_KEY) == (int)sizeof(RockConfig)) {
    persist_read_data(CONFIG_PERSIST_KEY, &g_config, sizeof(RockConfig));
    if (g_config.preset_count == 0 || g_config.preset_count > MAX_PRESETS) {
      prv_set_defaults();  // guard against a corrupt/foreign blob
    }
  } else {
    prv_set_defaults();
  }
}

static void prv_config_save(void) {
  persist_write_data(CONFIG_PERSIST_KEY, &g_config, sizeof(RockConfig));
}

// Parse a "5,10,15,30,45" string into the preset array, sorted ascending and
// de-duplicated. Ignores non-positive / out-of-range values. Falls back to
// leaving the current presets if the result is empty.
static void prv_parse_presets(const char *csv) {
  uint8_t tmp[MAX_PRESETS];
  uint8_t n = 0;
  int val = 0;
  bool in_num = false;
  for (const char *p = csv; ; p++) {
    if (*p >= '0' && *p <= '9') {
      val = val * 10 + (*p - '0');
      in_num = true;
    } else {
      if (in_num && val > 0 && val <= 240 && n < MAX_PRESETS) {
        tmp[n++] = (uint8_t)val;
      }
      val = 0;
      in_num = false;
      if (*p == '\0') {
        break;
      }
    }
  }
  if (n == 0) {
    return;  // keep existing presets rather than wipe them
  }
  // insertion sort ascending
  for (uint8_t i = 1; i < n; i++) {
    uint8_t k = tmp[i];
    int j = i - 1;
    while (j >= 0 && tmp[j] > k) { tmp[j + 1] = tmp[j]; j--; }
    tmp[j + 1] = k;
  }
  // copy, dropping duplicates
  uint8_t out = 0;
  for (uint8_t i = 0; i < n; i++) {
    if (out == 0 || g_config.presets[out - 1] != tmp[i]) {
      g_config.presets[out++] = tmp[i];
    }
  }
  g_config.preset_count = out;
}

// Read a tuple as an int whether Clay sent it as a number or a string.
static int prv_tuple_int(Tuple *t) {
  if (t->type == TUPLE_CSTRING) {
    return atoi(t->value->cstring);
  }
  if (t->type == TUPLE_INT) {
    if (t->length == 1) return t->value->int8;
    if (t->length == 2) return t->value->int16;
    return t->value->int32;
  }
  if (t->type == TUPLE_UINT) {
    if (t->length == 1) return t->value->uint8;
    if (t->length == 2) return t->value->uint16;
    return (int)t->value->uint32;
  }
  return 0;
}

void config_handle_inbox(DictionaryIterator *iter) {
  Tuple *t;
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_PRESETS)) != NULL && t->type == TUPLE_CSTRING) {
    prv_parse_presets(t->value->cstring);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_ACTIVATION)) != NULL) {
    int v = prv_tuple_int(t);
    g_config.activation = (v < 0 || v > ACT_BOTH) ? ACT_LONG_PRESS : (uint8_t)v;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_SNOOZE)) != NULL) {
    int v = prv_tuple_int(t);
    if (v < 5) v = 5;
    if (v > 3600) v = 3600;
    g_config.snooze_secs = (uint16_t)v;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_CFG_VIBE)) != NULL) {
    int v = prv_tuple_int(t);
    g_config.vibe = (v < 0 || v > VIBE_OFF) ? VIBE_SHORT : (uint8_t)v;
  }
  prv_config_save();
}

bool config_long_press_activates(void) {
  return g_config.activation == ACT_LONG_PRESS || g_config.activation == ACT_BOTH;
}

bool config_double_tap_activates(void) {
  return g_config.activation == ACT_DOUBLE_TAP || g_config.activation == ACT_BOTH;
}
