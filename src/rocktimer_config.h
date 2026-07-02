/*******************************************************************************
 * FILENAME :        rocktimer_config.h
 *
 * DESCRIPTION :
 *      User settings synced from the phone config page (Clay) via AppMessage and
 *      persisted on the watch: the preset list, touch activation method, snooze
 *      length, and the alarm vibration pattern.
 */

#pragma once

#include <pebble.h>

#define MAX_PRESETS 12

typedef enum {
  ACT_LONG_PRESS = 0,
  ACT_DOUBLE_TAP = 1,
  ACT_BOTH       = 2,
} ActivationMethod;

typedef enum {
  VIBE_SHORT  = 0,
  VIBE_LONG   = 1,
  VIBE_DOUBLE = 2,
  VIBE_OFF    = 3,
} VibeSetting;

typedef struct {
  uint8_t  preset_count;
  uint8_t  presets[MAX_PRESETS];   //< durations in minutes, ascending
  uint8_t  activation;             //< ActivationMethod
  uint16_t snooze_secs;            //< snooze length in seconds
  uint8_t  vibe;                   //< VibeSetting
} RockConfig;

extern RockConfig g_config;

// Load persisted settings (or defaults on first run).
void config_load(void);

// Apply an incoming AppMessage config dictionary and persist it.
void config_handle_inbox(DictionaryIterator *iter);

// Which touch gestures activate a selection, per the activation setting.
bool config_long_press_activates(void);
bool config_double_tap_activates(void);
