# Rock Timer — Changelog

Rock Timer is a fork of [`coredevices/pebble-timer`](https://github.com/coredevices/pebble-timer)
(upstream v1.2.4). Fork version scheme: `1.2.4-snrkl-vX.YY.ZZ`.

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
