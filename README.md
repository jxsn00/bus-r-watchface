# Bus R — Pebble watchface (schedule version)

A Pebble Time 2 (emery) watchface for SPPS Route R JIEMam, Bus 149.
Schedule-only: no network, no GPS, no live data. It counts down to the
next scheduled bus event from the printed route schedule and shows the
next stop along the route.

## What it shows

- Top row: current time (12h or 24h, follows the watch setting), date,
  battery %.
- Bus row: little yellow bus, "BUS R", and "SCHEDULE" — this face has no
  live data, so it never claims the bus is on time.
- Center: big countdown to the next event (custom 56 px font,
  Liberation Sans Bold, digits and colon only).
- Progress bar: one dot per stop, spaced by stop times. Passed stops
  are yellow, the next stop's dot is larger with a white ring, upcoming
  stops are gray, and the yellow fill runs up to the next stop's dot.
- Bottom block: "NEXT STOP · 4:37 PM" (yellow), the next stop's name,
  and the run's destination with its time. Estimated times carry a ~
  prefix, e.g. "NEXT STOP · ~4:37 PM".

## Schedule (America/Chicago)

| Event | Time | Label |
|---|---|---|
| Pickup, Marshall Ave & Kent St | 08:35 | PICKUP IN |
| Arrive Jie Ming | 09:15 | SCHOOL IN |
| Leave Jie Ming | 16:05 | LEAVES IN |
| Drop-off, Marshall Ave & Kent St | 16:47 | DROP-OFF IN |

After drop-off the next event is tomorrow's 08:35 pickup. The same
schedule runs every day, weekends included.

### Stops

Morning stop times are the real route-sheet times: Marshall & Kent
08:35, Kent & Holly 08:37, Oakland & Grand Hill 08:38, St Albans &
Goodrich 08:40, Milton & Lombard 08:44, Deubner & Benhill 08:45,
Goodhue & Richmond 08:50, Lexington & James 08:57, Tuscarora &
Chatsworth 09:02, St Dennis Rd 09:10, Jie Ming 09:15.

Afternoon intermediate stop times are **estimates** (approved by Jason
2026-12-12, until GPS data exists): the morning stops in reverse order
with segment times scaled by 42/40, because the scheduled afternoon
run is 42 minutes (16:05–16:47) versus 40 in the morning. The 16:05
departure and 16:47 drop-off are scheduled; everything between is
estimated and shown with a ~:

Jie Ming 16:05, St Dennis Rd ~16:10, Tuscarora & Chatsworth ~16:19,
Lexington & James ~16:24, Goodhue & Richmond ~16:31, Deubner &
Benhill ~16:37, Milton & Lombard ~16:38, St Albans & Goodrich ~16:42,
Oakland & Grand Hill ~16:44, Kent & Holly ~16:45, Marshall & Kent
16:47.

## Countdown and next-stop logic

- If the next event is 120 minutes or less away, the face shows a
  minute count, e.g. "DROP-OFF IN / 14 MIN".
- If it is more than 120 minutes away, the face shows the event's clock
  time instead, e.g. "NEXT: LEAVES / 4:05 PM".
- The next stop advances at each stop's scheduled (morning) or
  estimated (afternoon) time. Before the run it is the run's first
  stop; midday it is Jie Ming 4:05 PM; after drop-off it is tomorrow's
  Marshall & Kent 8:35 AM pickup.
- Updates once per minute.

## Setting: afternoon traffic offset

One phone setting, **Afternoon traffic offset (minutes)**, range
−5 to +15, default 0, in the watchface settings in the Pebble app
(hand-rolled config page in `src/pkjs/index.js`, no Clay). It shifts
every afternoon estimated stop time and the drop-off countdown target
for bad-traffic days; the scheduled 16:05 departure and all morning
times never move. With a non-zero offset the destination line shows
the shifted time with a ~, e.g. "MARSHALL & KENT ~4:52 PM" at +5; at
offset 0 it shows the scheduled "MARSHALL & KENT 4:47 PM". The value
is persisted on the watch.

## Building & running

```sh
pebble build                          # build for emery
pebble install --emulator emery       # install on the emery emulator
pebble install --phone <ip>           # install to a paired phone
```

Toolchain: Pebble SDK 4.44 + pebble-tool v5.3.0 on the Linux VM.
`pebble` lives at `~/.local/bin/pebble` (add `~/.local/bin` to PATH).
Emulator runs under xvfb. For staged-time screenshots, keep one
emulator alive on a fixed Xvfb display, `pebble emu-set-time` to stage
the time, reinstall so the face redraws at that time, then
`pebble screenshot --emulator emery --no-open <file>`.

## Install on Jason's Pebble Time 2 (sideload)

1. Copy `bus-r-watchface.pbw` to the iPhone (save it to Files, e.g. via
   AirDrop, email, or iCloud Drive).
2. On the iPhone, tap the `.pbw` file, tap Share, and open it with the
   Pebble app. The watchface installs on the watch.

## Files

- `src/c/bus-r-watchface.c` — the whole face, one file, commented for a
  line-by-line walkthrough.
- `src/pkjs/index.js` — phone-side settings (traffic offset config page).
- `resources/fonts/LiberationSans-Bold.ttf` — countdown font source
  (subset to digits and colon at build time).
- `bus-r-watchface-screenshot.png` — emulator screenshot at 4:33 PM,
  showing "DROP-OFF IN 14 MIN", next stop Deubner & Benhill ~4:37 PM.
- `build/bus-r-watchface.pbw` — installable bundle.

## Later: live GPS version

The live version would reuse the same layout and swap the schedule
estimates for data from the Versatrans My Stop server (SPPS's bus GPS
feed), fetched by a small companion on the iPhone and pushed to the
watch. That needs the My Stop server address and Jason's My Stop
login, entered by him. Not built yet — this face is schedule-only by
design, with estimated afternoon stop times in the meantime.

## Building from a fresh clone

The countdown font, `resources/fonts/LiberationSans-Bold.ttf`, is not
in this repository (binary file). Liberation Sans is a free font;
download LiberationSans-Bold.ttf from the Liberation Fonts project
(github.com/liberationfonts/liberation-fonts) and place it at that
path before building. Screenshots are also kept local only.

Menu icon PNGs (`resources/images/menu-icon.png`,
`menu-icon-large.png`) are binary and stay local under text-only
GitHub snapshot pushes, like the font and screenshots. v1.1.1 adds
the yellow school-bus menu icon; no face changes.
