#include <pebble.h>
#include <ctype.h>

/* ------------------------------------------------------------------ */
/* Bus R — schedule-only watchface for SPPS Route R JIEMam, Bus 149.  */
/*                                                                    */
/* No network, no GPS, no live data: everything below comes from the  */
/* printed schedule. The face counts down to the next scheduled bus   */
/* event, shows the next stop along the route, and where the bus      */
/* should be on the progress bar.                                     */
/*                                                                    */
/* Morning stop times are the real route-sheet times. Afternoon       */
/* intermediate stop times are ESTIMATES (approved by Jason            */
/* 2026-12-12 until GPS exists): the morning stops in reverse order,  */
/* segment times scaled by 42/40 because the scheduled afternoon run  */
/* is 42 minutes (16:05-16:47) versus 40 in the morning. Estimated   */
/* times are shown with a ~ prefix. A phone setting, "Afternoon       */
/* traffic offset", shifts the afternoon estimates and the drop-off   */
/* target by -5..+15 minutes for bad-traffic days.                    */
/*                                                                    */
/* All times are minutes after midnight, local (America/Chicago) time.*/
/* ------------------------------------------------------------------ */
#define PICKUP_MIN   (8 * 60 + 35)   /* 08:35  Marshall Ave & Kent St */
#define SCHOOL_MIN   (9 * 60 + 15)   /* 09:15  Jie Ming              */
#define LEAVES_MIN   (16 * 60 + 5)   /* 16:05  Jie Ming departure    */
#define DROPOFF_MIN  (16 * 60 + 47)  /* 16:47  Marshall Ave & Kent St */
#define DAY_MINUTES  (24 * 60)
#define NUM_STOPS 11

/* If the next event is farther away than this, show its clock time
   instead of a minute count (e.g. "NEXT: LEAVES  4:05 PM"). */
#define COUNTDOWN_LIMIT_MIN 120

/* Afternoon traffic offset setting (minutes), persisted on the watch. */
#define PERSIST_KEY_OFFSET 1
#define OFFSET_MIN (-5)
#define OFFSET_MAX 15
static int s_offset_min = 0;

typedef struct {
  const char *name;   /* display name, abbreviated to fit one line */
  int min;            /* scheduled/estimated time, minutes after midnight */
  bool estimated;     /* true = estimated time, shown with a ~ prefix */
} Stop;

/* Morning stops: real route-sheet times. */
static const Stop s_am_stops[NUM_STOPS] = {
  { "MARSHALL & KENT",       8 * 60 + 35, false },
  { "KENT & HOLLY",          8 * 60 + 37, false },
  { "OAKLAND & GRAND HILL",  8 * 60 + 38, false },
  { "ST ALBANS & GOODRICH",  8 * 60 + 40, false },
  { "MILTON & LOMBARD",      8 * 60 + 44, false },
  { "DEUBNER & BENHILL",     8 * 60 + 45, false },
  { "GOODHUE & RICHMOND",    8 * 60 + 50, false },
  { "LEXINGTON & JAMES",     8 * 60 + 57, false },
  { "TUSCARORA & CHATSWORTH", 9 * 60 + 2, false },
  { "ST DENNIS RD",          9 * 60 + 10, false },
  { "JIE MING",              9 * 60 + 15, false },
};

/* Afternoon stops: morning stops reversed, segment times scaled by
   42/40 and rounded to the nearest minute. The 16:05 departure and
   16:47 drop-off are scheduled; everything between is an estimate.
   The traffic offset shifts every stop except the 16:05 departure. */
static const Stop s_pm_stops[NUM_STOPS] = {
  { "JIE MING",              16 * 60 + 5,  false },
  { "ST DENNIS RD",          16 * 60 + 10, true  },
  { "TUSCARORA & CHATSWORTH", 16 * 60 + 19, true },
  { "LEXINGTON & JAMES",     16 * 60 + 24, true  },
  { "GOODHUE & RICHMOND",    16 * 60 + 31, true  },
  { "DEUBNER & BENHILL",     16 * 60 + 37, true  },
  { "MILTON & LOMBARD",      16 * 60 + 38, true  },
  { "ST ALBANS & GOODRICH",  16 * 60 + 42, true  },
  { "OAKLAND & GRAND HILL",  16 * 60 + 44, true  },
  { "KENT & HOLLY",          16 * 60 + 45, true  },
  { "MARSHALL & KENT",       16 * 60 + 47, false },
};

static Window *s_window;
static Layer *s_graphics_layer;
static TextLayer *s_time_layer;
static TextLayer *s_date_layer;
static TextLayer *s_battery_layer;
static TextLayer *s_bus_layer;
static TextLayer *s_sched_layer;
static TextLayer *s_count_label_layer;
static TextLayer *s_count_num_layer;
static TextLayer *s_count_unit_layer;
static TextLayer *s_next_label_layer;
static TextLayer *s_next_name_layer;
static TextLayer *s_dest_layer;
static GFont s_count_font;   /* custom 56px font for the big countdown */

/* Progress-bar state, read by the graphics layer when it redraws. */
static bool s_is_am_run;     /* true = morning run on the progress bar */
static int s_next_index;     /* index of the next stop on that run */

/* Effective time of an afternoon stop, with the traffic offset applied
   to everything except the scheduled 16:05 departure. */
static int pm_stop_min(int index) {
  return s_pm_stops[index].min + (index == 0 ? 0 : s_offset_min);
}

/* Fraction 0..1 of a stop along its run, for spacing the dots. */
static float stop_frac(bool am_run, int index) {
  if (am_run) {
    return (float)(s_am_stops[index].min - PICKUP_MIN) /
           (SCHOOL_MIN - PICKUP_MIN);
  }
  return (float)(pm_stop_min(index) - LEAVES_MIN) /
         (DROPOFF_MIN + s_offset_min - LEAVES_MIN);
}

/* Format minutes-after-midnight as "4:37 PM" (wraps past midnight). */
static void format_time(char *buf, size_t size, int min_of_day) {
  min_of_day %= DAY_MINUTES;
  int hour12 = min_of_day / 60;
  const char *ampm = (min_of_day < 12 * 60) ? "AM" : "PM";
  if (hour12 == 0) {
    hour12 = 12;
  } else if (hour12 > 12) {
    hour12 -= 12;
  }
  snprintf(buf, size, "%d:%02d %s", hour12, min_of_day % 60, ampm);
}

/* ------------------------------------------------------------------ */
/* Graphics: divider line, little yellow bus, progress bar + dots.    */
/* ------------------------------------------------------------------ */
static void graphics_update(Layer *layer, GContext *ctx) {
  /* Divider under the time row. */
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, GRect(6, 39, 188, 1), 0, GCornerNone);

  /* Little yellow bus: body, three windows, two wheels. */
  graphics_context_set_fill_color(ctx, GColorYellow);
  graphics_fill_rect(ctx, GRect(6, 47, 30, 14), 3, GCornersAll);
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, GRect(10, 50, 5, 5), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(18, 50, 5, 5), 0, GCornerNone);
  graphics_fill_rect(ctx, GRect(26, 50, 5, 5), 0, GCornerNone);
  graphics_fill_circle(ctx, GPoint(13, 62), 3);
  graphics_fill_circle(ctx, GPoint(29, 62), 3);

  /* Progress bar: track, yellow fill up to the next stop's dot, one
     dot per stop. Passed stops yellow, next stop larger with a white
     ring, upcoming stops gray. */
  const int bar_x = 10, bar_w = 180, bar_y = 158, dot_cy = 160;
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_rect(ctx, GRect(bar_x, bar_y, bar_w, 4), 0, GCornerNone);
  int next_x = bar_x + (int)(stop_frac(s_is_am_run, s_next_index) * bar_w);
  graphics_context_set_fill_color(ctx, GColorYellow);
  graphics_fill_rect(ctx, GRect(bar_x, bar_y, next_x - bar_x, 4),
                     0, GCornerNone);
  for (int i = 0; i < NUM_STOPS; i++) {
    int x = bar_x + (int)(stop_frac(s_is_am_run, i) * bar_w);
    if (i == s_next_index) {
      graphics_context_set_fill_color(ctx, GColorWhite);
      graphics_fill_circle(ctx, GPoint(x, dot_cy), 7);
      graphics_context_set_fill_color(ctx, GColorYellow);
      graphics_fill_circle(ctx, GPoint(x, dot_cy), 5);
    } else if (i < s_next_index) {
      graphics_context_set_fill_color(ctx, GColorYellow);
      graphics_fill_circle(ctx, GPoint(x, dot_cy), 4);
    } else {
      graphics_context_set_fill_color(ctx, GColorDarkGray);
      graphics_fill_circle(ctx, GPoint(x, dot_cy), 4);
    }
  }
}

/* ------------------------------------------------------------------ */
/* Countdown: center the big number and its unit ("MIN"/"AM"/"PM")    */
/* as one group, since the number is 1-3 digits wide.                 */
/* ------------------------------------------------------------------ */
static void layout_countdown(void) {
  GFont unit_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GSize num_size = graphics_text_layout_get_content_size(
      text_layer_get_text(s_count_num_layer), s_count_font,
      GRect(0, 0, 200, 64), GTextOverflowModeWordWrap, GTextAlignmentLeft);
  GSize unit_size = graphics_text_layout_get_content_size(
      text_layer_get_text(s_count_unit_layer), unit_font,
      GRect(0, 0, 200, 28), GTextOverflowModeWordWrap, GTextAlignmentLeft);
  int total = num_size.w + 6 + unit_size.w;
  int x = (200 - total) / 2;
  layer_set_frame(text_layer_get_layer(s_count_num_layer),
                  GRect(x, 88, num_size.w, 64));
  layer_set_frame(text_layer_get_layer(s_count_unit_layer),
                  GRect(x + num_size.w + 6, 120, unit_size.w, 28));
}

/* ------------------------------------------------------------------ */
/* Bus logic: pick the next scheduled event, the next stop, and the   */
/* destination, and update the face.                                   */
/*                                                                     */
/* Events, in order: PICKUP 08:35, SCHOOL 09:15, LEAVES 16:05,        */
/* DROP-OFF 16:47 (+ traffic offset). After drop-off the next event   */
/* is tomorrow's pickup. The same schedule runs every day, weekends   */
/* included (as in the previous build). The next stop advances at     */
/* each stop's scheduled/estimated time.                              */
/* ------------------------------------------------------------------ */
static void update_bus(struct tm *tick_time) {
  int now_min = tick_time->tm_hour * 60 + tick_time->tm_min;
  int dropoff_min = DROPOFF_MIN + s_offset_min;

  const char *event_name;   /* "PICKUP", "SCHOOL", "LEAVES", "DROP-OFF" */
  int event_min;            /* minutes after midnight of the next event */
  const Stop *next_stop;
  int next_min;             /* effective time of the next stop */
  bool next_estimated;      /* show a ~ before the next stop's time */
  const char *dest_name;
  int dest_min;
  bool dest_estimated;

  if (now_min < PICKUP_MIN) {
    event_name = "PICKUP";
    event_min = PICKUP_MIN;
    s_is_am_run = true;
    s_next_index = 0;
    next_stop = &s_am_stops[0];
    next_min = next_stop->min;
    next_estimated = false;
    dest_name = "JIE MING";
    dest_min = SCHOOL_MIN;
    dest_estimated = false;
  } else if (now_min < SCHOOL_MIN) {
    event_name = "SCHOOL";
    event_min = SCHOOL_MIN;
    s_is_am_run = true;
    s_next_index = NUM_STOPS - 1;
    for (int i = 1; i < NUM_STOPS; i++) {
      if (s_am_stops[i].min > now_min) {
        s_next_index = i;
        break;
      }
    }
    next_stop = &s_am_stops[s_next_index];
    next_min = next_stop->min;
    next_estimated = false;
    dest_name = "JIE MING";
    dest_min = SCHOOL_MIN;
    dest_estimated = false;
  } else if (now_min < LEAVES_MIN) {
    event_name = "LEAVES";
    event_min = LEAVES_MIN;
    s_is_am_run = false;
    s_next_index = 0;
    next_stop = &s_pm_stops[0];
    next_min = next_stop->min;
    next_estimated = false;
    dest_name = "MARSHALL & KENT";
    dest_min = dropoff_min;
    dest_estimated = (s_offset_min != 0);
  } else if (now_min < dropoff_min) {
    event_name = "DROP-OFF";
    event_min = dropoff_min;
    s_is_am_run = false;
    s_next_index = NUM_STOPS - 1;
    for (int i = 1; i < NUM_STOPS; i++) {
      if (pm_stop_min(i) > now_min) {
        s_next_index = i;
        break;
      }
    }
    next_stop = &s_pm_stops[s_next_index];
    next_min = pm_stop_min(s_next_index);
    /* Intermediate stops are estimates; the final stop only counts as
       estimated when the traffic offset has shifted it. */
    next_estimated = next_stop->estimated || s_offset_min != 0;
    dest_name = "MARSHALL & KENT";
    dest_min = dropoff_min;
    dest_estimated = (s_offset_min != 0);
  } else {
    /* After drop-off, the next event is tomorrow's pickup. */
    event_name = "PICKUP";
    event_min = PICKUP_MIN + DAY_MINUTES;
    s_is_am_run = true;
    s_next_index = 0;
    next_stop = &s_am_stops[0];
    next_min = next_stop->min;
    next_estimated = false;
    dest_name = "JIE MING";
    dest_min = SCHOOL_MIN;
    dest_estimated = false;
  }

  int diff_min = event_min - now_min;

  static char label_buffer[16];
  static char number_buffer[12];
  static char unit_buffer[4];
  if (diff_min > COUNTDOWN_LIMIT_MIN) {
    /* Too far away for a minute count: show the event's clock time. */
    int event_of_day = event_min % DAY_MINUTES;
    int hour12 = event_of_day / 60;
    const char *ampm = (event_of_day < 12 * 60) ? "AM" : "PM";
    if (hour12 == 0) {
      hour12 = 12;
    } else if (hour12 > 12) {
      hour12 -= 12;
    }
    snprintf(label_buffer, sizeof(label_buffer), "NEXT: %s", event_name);
    snprintf(number_buffer, sizeof(number_buffer), "%d:%02d",
             hour12, event_of_day % 60);
    snprintf(unit_buffer, sizeof(unit_buffer), "%s", ampm);
  } else {
    snprintf(label_buffer, sizeof(label_buffer), "%s IN", event_name);
    snprintf(number_buffer, sizeof(number_buffer), "%d", diff_min);
    snprintf(unit_buffer, sizeof(unit_buffer), "MIN");
  }

  static char next_label_buffer[32];
  static char next_time_buffer[12];
  format_time(next_time_buffer, sizeof(next_time_buffer), next_min);
  snprintf(next_label_buffer, sizeof(next_label_buffer),
           "NEXT STOP \xC2\xB7 %s%s",
           next_estimated ? "~" : "", next_time_buffer);

  static char dest_buffer[40];
  static char dest_time_buffer[12];
  format_time(dest_time_buffer, sizeof(dest_time_buffer), dest_min);
  snprintf(dest_buffer, sizeof(dest_buffer), "%s %s%s",
           dest_name, dest_estimated ? "~" : "", dest_time_buffer);

  text_layer_set_text(s_count_label_layer, label_buffer);
  text_layer_set_text(s_count_num_layer, number_buffer);
  text_layer_set_text(s_count_unit_layer, unit_buffer);
  text_layer_set_text(s_next_label_layer, next_label_buffer);
  text_layer_set_text(s_next_name_layer, next_stop->name);
  text_layer_set_text(s_dest_layer, dest_buffer);

  /* Keep the stop name on one line: drop to the smaller bold font if
     the longest names would overflow the 188 px available. */
  GSize name_size = graphics_text_layout_get_content_size(
      next_stop->name,
      fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
      GRect(0, 0, 400, 22), GTextOverflowModeWordWrap, GTextAlignmentLeft);
  text_layer_set_font(s_next_name_layer,
      fonts_get_system_font(name_size.w > 188
          ? FONT_KEY_GOTHIC_14_BOLD
          : FONT_KEY_GOTHIC_18_BOLD));

  layout_countdown();
  layer_mark_dirty(s_graphics_layer);
}

/* ------------------------------------------------------------------ */
/* Clock, date, battery.                                               */
/* ------------------------------------------------------------------ */
static void update_time(void) {
  time_t temp = time(NULL);
  struct tm *tick_time = localtime(&temp);

  static char time_buffer[12];
  if (clock_is_24h_style()) {
    strftime(time_buffer, sizeof(time_buffer), "%H:%M", tick_time);
  } else {
    int hour12 = tick_time->tm_hour % 12;
    if (hour12 == 0) {
      hour12 = 12;
    }
    snprintf(time_buffer, sizeof(time_buffer), "%d:%02d %s",
             hour12, tick_time->tm_min,
             tick_time->tm_hour < 12 ? "AM" : "PM");
  }
  text_layer_set_text(s_time_layer, time_buffer);

  static char date_buffer[16];
  strftime(date_buffer, sizeof(date_buffer), "%a %b %d", tick_time);
  for (char *p = date_buffer; *p; p++) {
    *p = toupper((unsigned char)*p);
  }
  text_layer_set_text(s_date_layer, date_buffer);

  update_bus(tick_time);
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  update_time();
}

static void battery_handler(BatteryChargeState state) {
  static char battery_buffer[8];
  snprintf(battery_buffer, sizeof(battery_buffer), "%d%%",
           state.charge_percent);
  text_layer_set_text(s_battery_layer, battery_buffer);
}

/* ------------------------------------------------------------------ */
/* Settings: afternoon traffic offset from the phone config page.      */
/* ------------------------------------------------------------------ */
static void inbox_received_handler(DictionaryIterator *iterator,
                                   void *context) {
  Tuple *offset_tuple = dict_find(iterator, MESSAGE_KEY_TrafficOffset);
  if (offset_tuple) {
    int offset = (int)offset_tuple->value->int32;
    if (offset < OFFSET_MIN) {
      offset = OFFSET_MIN;
    } else if (offset > OFFSET_MAX) {
      offset = OFFSET_MAX;
    }
    s_offset_min = offset;
    persist_write_int(PERSIST_KEY_OFFSET, s_offset_min);
    update_time();
  }
}

static TextLayer *make_label(GRect frame, GFont font, GColor color,
                             GTextAlignment align) {
  TextLayer *layer = text_layer_create(frame);
  text_layer_set_font(layer, font);
  text_layer_set_text_color(layer, color);
  text_layer_set_background_color(layer, GColorClear);
  text_layer_set_text_alignment(layer, align);
  return layer;
}

static void window_load(Window *window) {
  Layer *window_layer = window_get_root_layer(window);

  s_count_font = fonts_load_custom_font(
      resource_get_handle(RESOURCE_ID_FONT_COUNTDOWN_56));

  /* Graphics first, so the text layers sit on top of it. */
  s_graphics_layer = layer_create(GRect(0, 0, 200, 228));
  layer_set_update_proc(s_graphics_layer, graphics_update);
  layer_add_child(window_layer, s_graphics_layer);

  /* Top row: big time on the left, date + battery stacked on the right.
     Gothic 28 (not Bitham 30): "12:45 PM" in Bitham 30 is wider than
     the 120 px the time gets, and the AM/PM clipped off. */
  s_time_layer = make_label(GRect(4, 0, 120, 36),
      fonts_get_system_font(FONT_KEY_GOTHIC_28_BOLD),
      GColorWhite, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_time_layer));

  s_date_layer = make_label(GRect(126, 2, 70, 16),
      fonts_get_system_font(FONT_KEY_GOTHIC_14),
      GColorLightGray, GTextAlignmentRight);
  layer_add_child(window_layer, text_layer_get_layer(s_date_layer));

  s_battery_layer = make_label(GRect(126, 19, 70, 16),
      fonts_get_system_font(FONT_KEY_GOTHIC_14),
      GColorLightGray, GTextAlignmentRight);
  layer_add_child(window_layer, text_layer_get_layer(s_battery_layer));

  /* Bus row: yellow "BUS R", gray "SCHEDULE" (no live data on this face). */
  s_bus_layer = make_label(GRect(42, 43, 80, 28),
      fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
      GColorYellow, GTextAlignmentLeft);
  text_layer_set_text(s_bus_layer, "BUS R");
  layer_add_child(window_layer, text_layer_get_layer(s_bus_layer));

  s_sched_layer = make_label(GRect(116, 47, 80, 20),
      fonts_get_system_font(FONT_KEY_GOTHIC_18),
      GColorLightGray, GTextAlignmentRight);
  text_layer_set_text(s_sched_layer, "SCHEDULE");
  layer_add_child(window_layer, text_layer_get_layer(s_sched_layer));

  /* Countdown: small label, then the big number + unit (laid out in
     update_bus, since the number is 1-3 digits wide). The number uses
     a custom 56 px font so it is easy to read at a glance. */
  s_count_label_layer = make_label(GRect(0, 70, 200, 20),
      fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
      GColorLightGray, GTextAlignmentCenter);
  layer_add_child(window_layer, text_layer_get_layer(s_count_label_layer));

  s_count_num_layer = make_label(GRect(0, 88, 120, 64),
      s_count_font, GColorWhite, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_count_num_layer));

  s_count_unit_layer = make_label(GRect(0, 120, 50, 28),
      fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
      GColorWhite, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_count_unit_layer));

  /* Bottom block: next stop label, stop name, destination + time. */
  s_next_label_layer = make_label(GRect(6, 172, 194, 16),
      fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
      GColorYellow, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_next_label_layer));

  s_next_name_layer = make_label(GRect(6, 188, 194, 22),
      fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
      GColorWhite, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_next_name_layer));

  s_dest_layer = make_label(GRect(6, 209, 194, 16),
      fonts_get_system_font(FONT_KEY_GOTHIC_14),
      GColorLightGray, GTextAlignmentLeft);
  layer_add_child(window_layer, text_layer_get_layer(s_dest_layer));

  update_time();
  battery_handler(battery_state_service_peek());
}

static void window_unload(Window *window) {
  layer_destroy(s_graphics_layer);
  text_layer_destroy(s_time_layer);
  text_layer_destroy(s_date_layer);
  text_layer_destroy(s_battery_layer);
  text_layer_destroy(s_bus_layer);
  text_layer_destroy(s_sched_layer);
  text_layer_destroy(s_count_label_layer);
  text_layer_destroy(s_count_num_layer);
  text_layer_destroy(s_count_unit_layer);
  text_layer_destroy(s_next_label_layer);
  text_layer_destroy(s_next_name_layer);
  text_layer_destroy(s_dest_layer);
  fonts_unload_custom_font(s_count_font);
}

static void init(void) {
  if (persist_exists(PERSIST_KEY_OFFSET)) {
    s_offset_min = persist_read_int(PERSIST_KEY_OFFSET);
    if (s_offset_min < OFFSET_MIN) {
      s_offset_min = OFFSET_MIN;
    } else if (s_offset_min > OFFSET_MAX) {
      s_offset_min = OFFSET_MAX;
    }
  }

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers) {
    .load = window_load,
    .unload = window_unload,
  });
  window_stack_push(s_window, true);

  tick_timer_service_subscribe(MINUTE_UNIT, tick_handler);
  battery_state_service_subscribe(battery_handler);

  app_message_register_inbox_received(inbox_received_handler);
  app_message_open(64, 64);
}

static void deinit(void) {
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
