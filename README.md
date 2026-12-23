# PebbleKimai

Time tracking for [Kimai](https://www.kimai.org/) (self-hosted) on your Pebble
(Time 2, Round 2, 2 Duo and the classic platforms):
choose the project on the watch, tap an activity to start a timer, tap it again
to stop, or pick another to switch. The running timer ticks on the watch and in
the header bar; the Kimai server is always the source of truth.

## Features

- **Hero start screen**: the project in bold above the activity name (over two lines when it is long), a big ticking elapsed time
  and the customer in bold at the bottom, with a status icon in the bottom-right
  corner — or, when idle, the last activity with a one-press **Start again**.
  With a touchscreen, buttons at the bottom of the screen do the same. The project shown while a timer runs is the one
  that timesheet is booked on; picking another project mid-run adds a **Next:**
  line, since it only applies to the next entry. Down/Select jump into the
  activity list; long-press Select stops (or refreshes).
- **Recent activities**: long-press Down (or tap the list-and-clock button) for the last
  five activities that ran, across every project, each with its own project.
  Picking one books on that project and selects it on the watch.
- **Touchscreen** on Pebble Time 2 and Round 2: the lists, pickers and confirmations use the
  watch's own touch navigation, so scrolling, tapping a row and swiping right to
  go back feel like every other menu. The start screen is a card rather than a
  menu, with its own buttons: a large one to stop (with confirmation) or start
  again, a small one for the recent activities. The project line opens the
  project picker, the customer line the customer picker, the header does nothing, and a tap anywhere else or a swipe up
  opens the activity list. With touch switched off, the start screen shows no
  buttons but a status icon in the corner. The physical
  buttons keep working everywhere; on firmware older than 4.33.2 the app falls
  back to its own touch handling, since the system bridge crashes there.
- **Active-project row** at the top of the list: tap it to pick the project new timesheets
  are booked on. The first row there, **Other customer...**, picks a **customer**
  (the project list then filters to that customer); so does a long press on the
  project row, or on Up on the start screen. Your latest choice is remembered on the watch.
- List of the **global activities** plus any activities bound to the active
  project — the project's own activities surface on top (globals dimmed
  below), each group ordered by most time tracked in the last 90 days.
- **Start** with one press while idle; **stop** and **switch** ask for a single
  confirmation tap so a running timer is never killed by accident.
- **Sound on start/stop** *(optional, Pebble Time 2)* — a short tone, rising to
  start and falling to stop, on top of the vibration. Silent during Quiet Time
  or when the watch speaker is muted.
- **Running timer in the app list** — while a timer runs, Kimai's line in the
  launcher shows the elapsed time and the activity ("0:43:32 · Development"),
  ticking on after the app closes (not on aplite).
- **Green backlight while a timer runs** *(Pebble Time 2)* — the colour
  backlight turns green until the timer stops or the app closes.
- **Background** — light, dark, or following the watch's own Dark Mode (PebbleOS 4.47 and later;
  `darkmode.c` tells how).
- List rows follow the watch's **text size** (Settings → Display → Text size).
- Optimistic UI: the timer starts ticking immediately, then reconciles with the
  server's `GET /api/timesheets/active` state (elapsed time is always recomputed
  from the server's begin time, so clock drift never accumulates).
- **Five languages** (English, Nederlands, Français, Deutsch, Español), on the
  watch and the settings page, following the watch language automatically or set
  manually.
- The watch never sees your API token; only the phone-side JS talks to Kimai.
- Long-press an activity for Refresh / Stop.

## Setup

1. Create an API token: Kimai → your user profile → **API Access**.
2. In the Pebble phone app, open the PebbleKimai settings and fill in your
   server URL and API token. Reopen the settings to pick the default project and
   (if your instance has more than one customer) the default customer. You can
   always change both on the watch afterwards.
3. Recommended: disable "Allow overlapping timesheets" in Kimai's settings so
   only one timer can run at a time.

Kimai requires a project on every timesheet, including for global activities, so
a project is always selected (on the watch or as the settings default).

Note: the phone must be able to reach your Kimai instance (same network or
exposed via reverse proxy/VPN). Plain `http://` may be blocked by the phone OS;
prefer HTTPS with a real certificate.

## Plugin (Pebble app 2.0)

PebbleKimai ships a plugin in the same `.pbw` (`src/plugin/index.js`). It runs
in the Pebble app only when something reads from it, and uses the server URL
and API token the settings page saved.

- **Source `kimai/timer`**, refreshed every minute: `activity` and `project`
  (short and long text), `elapsed` (`1:42`, or minutes), `today` (total tracked
  today), `started` (timestamp) and `running` (boolean). Pick any of them as a
  complication under Settings → Plugins → Complications, and it shows on every
  watchface that supports complications.
- **Actions** for Index and other apps: `stop_timer` stops whatever runs,
  `restart_last` starts the latest entry again on its own project.

Because the server is your own, its address can't be declared in advance: the
first request asks once to allow it (Pebble app → PebbleKimai's permissions).
The plugin needs `manifestVersion` 2, so the app asks this once too after the
update.

## Build

```bash
npm install
pebble build
pebble install --emulator emery   # or basalt/chalk/diorite/aplite/gabbro/flint
```

Regenerate icons (needs the icon venv):

```bash
uv venv .art-venv && source .art-venv/bin/activate && uv pip install pillow
python3 tools/gen_icon.py
```

Build a size-optimized store `.pbw`: `python3 tools/release.py`.

## Architecture

- `src/c/` — watch app: `hero` (landing card: running / last activity + touch),
  `activity_list` (MenuLayer with the project row + touch hit-testing),
  `timer_actions` (optimistic start/stop/switch + confirmation ActionMenus shared
  by both screens), `project_picker` (project / customer picker), `header_bar`
  (accent bar with the app icon, clock + ticking elapsed time), `data` (fixed
  arrays, project list, active + last-activity context, timer state), `config`
  (AppMessage protocol + persisted settings), `i18n` (five-language string
  table), `toast` (error popups).
- `src/plugin/` — the plugin: the `kimai/timer` source and two actions.
- `src/pkjs/` — phone companion: Kimai REST calls, project + activity streaming,
  timer reconciliation, Clay settings page (`i18n.js`).

## License

MIT
