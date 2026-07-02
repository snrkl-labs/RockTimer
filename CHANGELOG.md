# Rock Timer — Changelog

Rock Timer is a fork of [`coredevices/pebble-timer`](https://github.com/coredevices/pebble-timer)
(upstream v1.2.4). Fork version scheme: `1.2.4-snrkl-labs-vX.YY.ZZ`
(releases through v0.12.00 used `1.2.4-snrkl-vX.YY.ZZ`).

## 1.2.4-snrkl-v0.12.00 — 2026-07-03

### Changed
- **New app icon** (operator revision): a cleaner hourglass — black frame with
  orange sand (Emery) and a crisp 1-bit version (Flint). Replaces the v0.10
  blue-tile icon. Store marketing icons (80×80, 144×144) are kept in
  `assets/icon-export/` for the app-store listing.

## 1.2.4-snrkl-v0.11.00 — 2026-07-03

### Changed
- **Developer is now "snrkl-labs"** (was "snrkl"): `package.json` `author` →
  `companyName`, to match the public app-store publishing identity (releases are
  published as snrkl-labs, separate from the usage account). README + package
  description updated to name snrkl-labs as the developer.

## 1.2.4-snrkl-v0.10.00 — 2026-07-02

### Changed — app identity & icon
- **Developer is now "snrkl"** (was "Pebble"): `package.json` `author` →
  `companyName` in the phone app's DEVELOPER field.
- **New app icon** (operator redesign): an hourglass — blue tile / white glass /
  orange sand on Emery, black-on-white 1-bit twin on Flint. Replaces the old
  white-on-transparent egg-timer.
- **Fixes the missing phone-app icon**: the old icon was white-on-transparent and
  rendered invisibly on the Core app's white app list; the new icon is opaque and
  visible.
- **Description** now states Rock Timer is a fork of the official Pebble timer app
  (`coredevices/pebble-timer` v1.2.4) developed by snrkl (README + package
  metadata + Forgejo repo description).

## 1.2.4-snrkl-v0.09.00 — 2026-07-02

### Added — phone settings page (Clay)
Open Rock Timer in the Core/Pebble phone app → the gear icon opens a settings
page that syncs to the watch:
- **Preset list** — edit the durations (comma-separated minutes) used by the
  new-timer picker.
- **Touch activation** — long-press, double-tap, or both. Honoured by the timer
  list, preset picker, and delete confirmation.
- **Snooze length** (seconds).
- **Alarm vibration** — short / long / double / off.

Settings persist on the watch and apply immediately.

## 1.2.4-snrkl-v0.08.00 — 2026-07-02

### Fixed
- **Presets chip now responds to touch when editing an existing timer** (it was
  dead because the detail view unsubscribed touch after the setting window
  subscribed it; now the setting window subscribes on appear).
- **Delete confirmation is touch-enabled**: replaced the system menu (which
  ignored taps) with a custom Cancel/Delete modal — long-press an option to
  activate (with a blink), or use the buttons; Back cancels.

## 1.2.4-snrkl-v0.07.00 — 2026-07-02

### Changed
- **Preset picker is now a proper wheel**: drag to spin with inertial fling and
  snap-to-centre (same feel as the timer list), replacing the tap-to-step menu.
  Long-press to choose; buttons still step/select.
- Preset values shown as zero-padded **"05min" / "10min" / …**.
- **Long-press selection blinks** the item (invert/uninvert) before opening, on
  both the list and the picker, so the activation is noticeable.

### Fixed
- Setting screen: the **"Presets" chip no longer overlaps the end-time text** —
  the chip sits just under the inputs and the end-time moved below it.

## 1.2.4-snrkl-v0.06.00 — 2026-07-02

### Changed (touch feel — ported from PebbleAlarmApp)
- **Timer list now scrolls properly**: drag to scroll with **inertial fling**
  (momentum that decays and settles), replacing the janky MenuLayer touch. The
  list is a custom-drawn scrolling layer now. Buttons still move the selection
  and open it.
- **Selection is a long-press** (hold ~0.4s, with a brief flash), not a tap — so
  scrolling never accidentally opens/selects. Applies to the timer list and the
  preset picker. Short taps in the picker's upper/lower still step it.
- **Detail & popup touch targets** are constrained to the action-bar column
  (aligned with the icons) — a tap in the lower part of the screen no longer
  triggers delete.

### Backlog (noted)
- Phone (Clay/PebbleKit-JS) settings to edit the presets list, and to choose the
  touch activation method (long-press vs double-tap).

## 1.2.4-snrkl-v0.05.00 — 2026-07-02

### Changed
- **New preset picker**: replaced the (non-touch) system menu with a custom
  modal — a centre-selected, looping scrolling list of the presets (increasing
  downward), driven by **both touch** (tap upper/lower to scroll, centre to
  choose) **and buttons** (up/down/select). Opened from the "Presets" chip by
  tapping it or pressing UP/DOWN when it's focused.
- Preset chip shows just the number (no "min").

### Fixed
- **Timer-list text overlap**: named rows had the countdown time colliding with
  the progress bar. Cells are taller now so name + time + bar all fit.

### Known / next
- The timer list is tap-enabled but does not yet **scroll by touch** (buttons
  scroll it) — next up.

## 1.2.4-snrkl-v0.04.00 — 2026-07-02

### Added
- **Feature 4 — touch the timer list** (Emery): tap a row to open that timer,
  tap "+" to start a new one.

### Changed
- **Preset chip reachable by buttons on both platforms** (SELECT cycles
  H→M→S→chip), not just Flint — so presets work regardless of touch.
- **Preset chip enlarged** to a full input-cell size and centred in the gap
  below the time fields (much bigger touch target); relabelled **"Presets"**.
- Menu cells are a uniform height (needed for exact touch row-mapping).

### Notes
- The system preset **picker** (ActionMenu) opens on tap but did not respond to
  taps in the emulator — needs on-device confirmation of touch-select (it is
  button-navigable regardless).

## 1.2.4-snrkl-v0.03.00 — 2026-07-02

### Changed
- **Pre-fabs moved into the new-timer flow** (feature 1 redesign). The main list
  is active timers + "+" again. In the new-timer screen a preset chip sits under
  the minute cell (5/10/15/30/45 min); choosing one sets the whole duration,
  default "—" keeps manual H:M:S.
  - **Flint:** SELECT cycles H→M→S→preset chip (UP/DOWN cycle it, SELECT
    completes, BACK returns to H:M:S).
  - **Emery:** tap the chip to open a single-choice preset picker.
- **Timer name in the list is clamped to one line** (trailing ellipsis) so a
  long name can't hide the duration.

### Added
- **Emery touch** on the running screen (feature 5: tap top/middle/bottom =
  edit / play-pause / delete-with-confirm) and on the alert popup (feature 6:
  tap top = snooze, bottom = dismiss).

### Deferred
- Feature 4 (tapping a specific list row): the SDK MenuLayer has no point→row
  hit-test, so it needs a custom list; not done in this build.

### Verification
- Flint preset flow verified on-emulator (chip focus/cycle/complete). Emery
  chip renders; **touch tap mapping needs on-device verification** — the
  emulator can't inject touchscreen taps.

## 1.2.4-snrkl-v0.02.01 — 2026-07-02

### Fixed
- **Crash when a timer went off** after cancelling the name Dictation (and more
  generally on the second popup): the popup's subtitle text layer was used
  after being freed. Now nulled on unload and the subtitle is stored in an
  owned buffer.

### Changed
- **Larger name font** in the timer list (name is now bigger than the time
  beneath it).
- **Timer name now shown on the running (detail) screen** footer when set.

## 1.2.4-snrkl-v0.02.00 — 2026-07-02

### Added
- **Pre-fab starter timers** (feature 1): immutable duration presets
  (5 / 10 / 15 / 30 / 45 min) shown in the list with a "durable" vertical bar on
  the right. Tapping one starts a fresh active timer of that duration.
- **Optional timer names** (feature 3): name a newly created timer by voice
  (Dictation) on **both** Flint and Emery. Named timers show two lines in the
  list (name over time) and the name appears on the "Time's Up!" popup.

### Changed
- Duration-ascending sort now spans pre-fabs and active timers as one list.
- **Larger fonts on Emery** (Pebble Time 2) for the menu and popups.
- The menu is now the landing screen (no auto-open of the setting window when
  there are no active timers, since the presets are always present).

### Fixed
- **Popup icon/text overrun** (upstream bug): the animated shredder ("Timer
  Deleted") and alarm ("Time's Up!") icons no longer overlap the text — the
  popup now reserves a bottom text region beneath the icon.

### Persistence
- `PERSIST_VERSION` bumped 1 → 2 (added the name field). Timers saved by
  v0.01.00 are discarded once on first launch of this build.

## 1.2.4-snrkl-v0.01.00 — 2026-07-02

First Rock Timer build. Forked from upstream `pebble-timer` v1.2.4 (commit `eef17b3`).

### Added
- **Delete confirmation** (spec feature 7): deleting a timer now opens a Delete/Cancel
  confirmation (ActionMenu) instead of destroying it immediately. Back also cancels.
  Applies to both Flint and Emery.

### Changed
- **Timer list sorted by duration ascending** (spec feature 2), replacing upstream
  insertion order.
- Rebranded to **Rock Timer** (`displayName`), new app UUID `e447f78d-1135-48ac-a2b5-b71a6ed2b1c2`.
- **Target platforms reduced to Flint (`diorite`) and Emery (`emery`)**; dropped
  aplite / basalt / chalk / gabbro and their aplite-only assets.
- On-watch app version is `0.1.0` — the Pebble toolchain rejects the full
  `1.2.4-snrkl-v0.01.00` string (accepts `MAJOR.MINOR.PATCH` only); the full scheme
  string is carried by this release's tag/name.

### Deferred (designed, targeted for the next build)
- Pre-fab persistent timers (feature 1) — pending ratification of the storage design.
- Optional timer names via Dictation (feature 3) — Dictation has no emulator support.
- Emery touch on list / detail / popup (features 4–6) — needs on-device verification.

### Verification
- Clean `pebble build` for both `diorite` and `emery`.
- On-emulator visual verification pending a `libsndio7.0` install
  (`~/bin/install-libsndio-privileged.sh`) — qemu-pebble could not launch without it.
