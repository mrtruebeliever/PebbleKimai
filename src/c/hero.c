#include "hero.h"
#include "touch_nav.h"
#include "activity_list.h"
#include "data.h"
#include "header_bar.h"
#include "i18n.h"
#include "project_picker.h"
#include "recents.h"
#include "theme.h"
#include "timer_actions.h"
#include <stdlib.h>

// The hero is a card, not a MenuLayer, so the system touch-navigation bridge does
// not reach it: it reads the raw touch stream, on the watches that have one.

static Window   *s_window = NULL;
static Layer    *s_body = NULL;
static Layer    *s_header = NULL;
static AppTimer *s_tick = NULL;
static bool      s_shown = false;   // hero is the visible window

// Rajdhani (the Demi watchface display font) for the large hero text.
static GFont s_f_name   = NULL;   // activity name / CTA
static GFont s_f_big    = NULL;   // elapsed timer

// The elapsed time in the size of this screen. Only that one is loaded: the
// first Pebble cannot spare the memory for a font it never shows.
#if PBL_DISPLAY_WIDTH >= 170
#define RES_FONT_BIG RESOURCE_ID_FONT_RAJDHANI_46
#define SYS_FONT_BIG FONT_KEY_LECO_38_BOLD_NUMBERS
#else
#define RES_FONT_BIG RESOURCE_ID_FONT_RAJDHANI_34
#define SYS_FONT_BIG FONT_KEY_LECO_32_BOLD_NUMBERS
#endif

static GBitmap *s_ico_running = NULL;   // a timer is running
static GBitmap *s_ico_last = NULL;      // this is what ran last

// Card metrics, in body-layer coordinates.
#define HERO_ICON_SIZE  20
#define HERO_PROJ_Y     2    // project line: context above the activity
#define HERO_NAME_Y     26
#define HERO_NAME_LINE  26   // line spacing we draw the name at
#define HERO_NAME_GAP   8

#ifdef PBL_TOUCH
static GBitmap *s_ico_recent = NULL;    // the button for the recent activities

// Where the parts of the touch card are, in body-layer coordinates, recorded on
// each draw so a tap acts on what it visually points at (see hero_handle_touch).
#define HERO_RECENT_SIZE 24
static int   s_project_end = 0;   // the project line ends here
static int   s_customer_y = 0;    // the customer line starts here, 0 = no choice
static GRect s_main_btn;          // stop / start again / choose activity
static GRect s_recent_btn;        // recent activities; empty when there are none
#endif

static GFont name_font(void) {
  return s_f_name ? s_f_name : fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
}

// Rendered width of a string, measured without wrapping.
static int text_width(const char *s, GFont f) {
  return graphics_text_layout_get_content_size(
      s, f, GRect(0, 0, 1000, 40), GTextOverflowModeWordWrap, GTextAlignmentLeft).w;
}

// Byte offset of the space to break a too-wide name at, or 0 when it fits on one
// line. Rajdhani carries a baked line height of ~82px — more than three times its
// glyphs — so the layout engine's own wrapping leaves a gaping hole between the
// lines. The name is split by hand instead and drawn as two single-line runs.
// Only ASCII spaces are considered, which never occur inside a UTF-8 sequence.
static int name_break(const char *s, GFont f, int max_w) {
  if (text_width(s, f) <= max_w) { return 0; }
  char buf[ACT_NAME_LEN];
  int best = 0;
  for (int i = 0; s[i] && i < (int)sizeof(buf); i++) {
    if (s[i] != ' ') { continue; }
    memcpy(buf, s, i);
    buf[i] = '\0';
    if (text_width(buf, f) > max_w) { break; }
    best = i;
  }
  return best;
}
static GFont big_font(void) {
  return s_f_big ? s_f_big : fonts_get_system_font(SYS_FONT_BIG);
}

static bool has_project_row(void) {
  return data_project_count() > 0 || data_active_project_name()[0];
}

// --- Card drawing ------------------------------------------------------------

// Project the card is about, as small context directly above the activity: while
// a timer runs that is the project the timesheet is booked on, which is not
// necessarily the one selected on the watch. A project picked mid-run only
// applies to the next entry; *next names it (else NULL), so that a separate line
// keeps that from happening invisibly.
static void card_project(bool running, const char **proj, const char **cust, const char **next) {
  *proj = data_active_project_name();
  *cust = data_active_project_customer();
  *next = NULL;
  TimerState *tm = data_timer();
  if (!running || tm->proj_id <= 0) { return; }
  Project *p = data_project_by_id(tm->proj_id);
  if (!p) { return; }
  if (data_active_project_id() != tm->proj_id && (*proj)[0]) { *next = *proj; }
  *proj = p->name;
  *cust = p->customer;
}

// Headline: the running activity, or the last one, or nothing yet. Long names
// wrap onto a second line where the screen is tall enough. Returns the height.
static int draw_name(GContext *ctx, bool running, bool tall, int lx, int lw, GTextAlignment al) {
  const char *name = running ? data_timer()->act_name
                   : (data_last_activity_id() > 0 ? data_last_activity_name() : "");
  if (!name[0]) { return HERO_NAME_LINE; }
  GFont font = name_font();
  graphics_context_set_text_color(ctx, color_fg());
  int cut = tall ? name_break(name, font, lw) : 0;
  if (cut <= 0) {
    graphics_draw_text(ctx, name, font, GRect(lx, HERO_NAME_Y, lw, HERO_NAME_LINE),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
    return HERO_NAME_LINE;
  }
  char first[ACT_NAME_LEN];
  memcpy(first, name, cut);
  first[cut] = '\0';
  graphics_draw_text(ctx, first, font, GRect(lx, HERO_NAME_Y, lw, HERO_NAME_LINE),
                     GTextOverflowModeTrailingEllipsis, al, NULL);
  graphics_draw_text(ctx, name + cut + 1, font,
                     GRect(lx, HERO_NAME_Y + HERO_NAME_LINE, lw, HERO_NAME_LINE),
                     GTextOverflowModeTrailingEllipsis, al, NULL);
  return HERO_NAME_LINE * 2;
}

#ifdef PBL_TOUCH
// The main button: a stop square or a play triangle, and what it does. A label
// too long for the big font gets the small one.
#define BTN_GLYPH_W 22   // the sign and the space after it

static void draw_main_button(GContext *ctx, GRect btn, bool running) {
  bool can_start = data_last_activity_id() > 0;
  const char *label = running ? i18n(STR_STOP)
                    : i18n(can_start ? STR_START_AGAIN : STR_CHOOSE_ACTIVITY);
  graphics_context_set_fill_color(ctx, theme_accent());
  graphics_fill_rect(ctx, btn, 8, GCornersAll);

  int room = btn.size.w - 12;
  int sign_w = (running || can_start) ? BTN_GLYPH_W : 0;
  GFont font = name_font();
  int line = HERO_NAME_LINE, up = 3;
  if (text_width(label, font) + sign_w > room) {
    font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    line = 20;
    up = 2;
  }
  int text_w = text_width(label, font);
  if (text_w + sign_w > room) { sign_w = 0; }
  if (text_w > room) { text_w = room; }

  int x = btn.origin.x + (btn.size.w - text_w - sign_w) / 2;
  int cy = btn.origin.y + btn.size.h / 2;
  graphics_context_set_fill_color(ctx, GColorBlack);
  if (sign_w && running) {
    graphics_fill_rect(ctx, GRect(x, cy - 6, 13, 13), 1, GCornersAll);
  } else if (sign_w) {
    for (int i = 0; i < 9; i++) {
      graphics_fill_rect(ctx, GRect(x + 1 + i, cy - 8 + i, 1, 17 - 2 * i), 0, GCornerNone);
    }
  }
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_draw_text(ctx, label, font,
                     GRect(x + sign_w, cy - line / 2 - up, text_w + 4, line + 4),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

// One line of small bold text; the arrow after it says that it can be chosen.
static void draw_choice(GContext *ctx, const char *text, int y, int W, GColor color, bool arrow) {
  GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
  bool round = PBL_IF_ROUND_ELSE(true, false);
  int lx = round ? 28 : 12;
  int max_w = round ? W - 56 : W - 32;
  int w = text_width(text, font);
  if (w > max_w) { w = max_w; }
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, text, font, GRect(lx, y, max_w, 22), GTextOverflowModeTrailingEllipsis,
                     round ? GTextAlignmentCenter : GTextAlignmentLeft, NULL);
  if (!arrow) { return; }
  int ax = round ? W / 2 + w / 2 + 8 : lx + w + 7;
  int ay = y + 13;
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, 2);
  graphics_draw_line(ctx, GPoint(ax, ay - 4), GPoint(ax + 4, ay));
  graphics_draw_line(ctx, GPoint(ax + 4, ay), GPoint(ax, ay + 4));
}

// The card of a watch with a touchscreen: what can be tapped looks like it. The
// buttons sit at the bottom, where a thumb reaches them.
static void draw_touch_card(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  int W = b.size.w, H = b.size.h;
  bool round = PBL_IF_ROUND_ELSE(true, false);
  GTextAlignment al = round ? GTextAlignmentCenter : GTextAlignmentLeft;
  int lx = round ? 20 : 12;
  int lw = round ? W - 40 : W - 16;

  bool running = data_timer()->status == TIMER_RUNNING;
  bool recent = running || data_last_activity_id() > 0;
  if (round) {
    s_main_btn = GRect(W / 2 - 80, H - 74, 160, 38);
    s_recent_btn = GRect(W / 2 - 20, H - 32, 40, 28);
  } else {
    int side = recent ? 46 : 0;
    s_main_btn = GRect(6, H - 48, W - 12 - side - (side ? 6 : 0), 42);
    s_recent_btn = GRect(W - 6 - side, H - 48, side, 42);
  }
  if (!recent) { s_recent_btn = GRectZero; }
  int bottom = s_main_btn.origin.y - 4;

  const char *proj, *cust, *next;
  card_project(running, &proj, &cust, &next);
  if (proj[0]) {
    draw_choice(ctx, proj, HERO_PROJ_Y, W, color_dim(), true);
  }
  s_project_end = HERO_NAME_Y - 2;
  s_customer_y = 0;

  int y = HERO_NAME_Y + draw_name(ctx, running, true, lx, lw, al) + 4;

  // A name of two lines takes the customer's place while the time is shown.
  const int time_h = 48, line_h = 24;
  bool show_cust = !next && cust[0] && bottom - y >= line_h + (running ? time_h : 0);
  if (running) {
    char elapsed[16];
    data_timer_elapsed_str(elapsed, sizeof(elapsed));
    int room = bottom - y - ((show_cust || next) ? line_h : 0);
    int time_y = y + (room - time_h) / 2;
    if (time_y < y - 4) { time_y = y - 4; }
    graphics_context_set_text_color(ctx, color_fg());
    graphics_draw_text(ctx, elapsed, big_font(), GRect(lx, time_y, lw, time_h),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  }
  if (next) {
    char line[PROJ_NAME_LEN + 16];
    snprintf(line, sizeof(line), "%s: %s", i18n(STR_HERO_NEXT), next);
    graphics_context_set_text_color(ctx, theme_accent());
    graphics_draw_text(ctx, line, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(lx, bottom - 20, lw, 18),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  } else if (show_cust) {
    bool choice = data_customer_count() > 1;
    draw_choice(ctx, cust, bottom - line_h, W, color_fg(), choice);
    if (choice) { s_customer_y = bottom - line_h - 2; }
  }

  draw_main_button(ctx, s_main_btn, running);
  if (recent) {
    if (!round) {   // no room for a frame in the bottom of the circle
      graphics_context_set_stroke_color(ctx, theme_accent());
      graphics_context_set_stroke_width(ctx, 2);
      graphics_draw_round_rect(ctx, grect_inset(s_recent_btn, GEdgeInsets(1)), 8);
    }
    if (s_ico_recent) {
      GRect at = GRect(0, 0, HERO_RECENT_SIZE, HERO_RECENT_SIZE);
      grect_align(&at, &s_recent_btn, GAlignCenter, false);
      graphics_context_set_compositing_mode(ctx, GCompOpSet);
      graphics_draw_bitmap_in_rect(ctx, s_ico_recent, at);
    }
  }
}
#endif

static void draw_card(Layer *layer, GContext *ctx) {
#ifdef PBL_TOUCH
  // With touch switched off in the watch's settings, buttons on the screen would
  // promise something that does not work: the plain card then.
  if (touch_service_is_enabled()) { draw_touch_card(layer, ctx); return; }
#endif
  GRect b = layer_get_bounds(layer);
  int H = b.size.h;
  bool round = PBL_IF_ROUND_ELSE(true, false);
  bool wide  = b.size.w >= 170;
  GTextAlignment al = round ? GTextAlignmentCenter : GTextAlignmentLeft;
  int lx = round ? 0 : 12;
  int lw = round ? b.size.w : b.size.w - 16;

  // Accent color, but never invisible on the black/white platforms.
  GColor accent = PBL_IF_COLOR_ELSE(theme_accent(), color_fg());

  // Left accent stripe marks the card (rectangular screens only).
  if (!round) {
    graphics_context_set_fill_color(ctx, accent);
    graphics_fill_rect(ctx, GRect(0, 0, 4, H), 0, GCornerNone);
  }

  TimerState *tm = data_timer();
  bool running = tm->status == TIMER_RUNNING;

  GFont f_label = fonts_get_system_font(FONT_KEY_GOTHIC_14);
  GFont f_name  = name_font();
  GFont f_big   = big_font();
  GFont f_proj  = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);

  // Status icon: a clock while a timer runs, a history arc when the card shows
  // what ran last. Nothing at all before anything has ever run — there is no
  // state to depict, and the call to action says what to do. It sits in the
  // bottom-right corner, which is otherwise empty, leaving the top of the card
  // for the project name.
  GBitmap *ico = running ? s_ico_running : (data_last_activity_id() > 0 ? s_ico_last : NULL);
  // Round: no corner to put it in, so it sits centred at the bottom, under
  // the customer.
  GRect zone_icon = round ? GRect((b.size.w - HERO_ICON_SIZE) / 2, H - HERO_ICON_SIZE - 8,
                              HERO_ICON_SIZE, HERO_ICON_SIZE)
                      : GRect(b.size.w - HERO_ICON_SIZE - 6, H - HERO_ICON_SIZE - 4,
                              HERO_ICON_SIZE, HERO_ICON_SIZE);
  if (ico) {
    graphics_context_set_compositing_mode(ctx, GCompOpSet);
    graphics_draw_bitmap_in_rect(ctx, ico, zone_icon);
  }
  // Bottom lines stay clear of it.
  int bw = (ico && !round) ? lw - (HERO_ICON_SIZE + 10) : lw;
  int bx = lx;
  int icon_h = (round && ico) ? HERO_ICON_SIZE + 10 : 0;
  if (round) { bw = 150; bx = (b.size.w - bw) / 2; }   // inside the circle's lower chord

  const char *proj, *cust, *next;
  card_project(running, &proj, &cust, &next);
  if (proj[0]) {
    graphics_context_set_text_color(ctx, color_dim());
    graphics_draw_text(ctx, proj, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(lx, HERO_PROJ_Y, lw, 22),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  }

  bool tall = H >= 180;
  int name_max_h = HERO_NAME_LINE * (tall ? 2 : 1);
  int name_h = draw_name(ctx, running, tall, lx, lw, al);

  // Bottom lines: the customer in bold, and the pending project when it differs.
  // Short screens drop the customer — the project/activity pair above earns the
  // room more than a name that rarely changes.
  bool show_cust = tall && cust[0];
  int next_h = next ? 20 : 0;
  int cust_h = show_cust ? 24 : 0;
  int bottom = H - icon_h - next_h - cust_h - 4;   // a little air above the bottom lines

  int block_h = running ? (wide ? 48 : 40) : name_max_h;
  int block_y = HERO_NAME_Y + name_h + HERO_NAME_GAP;
  if (block_y + block_h > bottom) { block_y = bottom - block_h; }
  if (block_y < HERO_NAME_Y + name_h) { block_y = HERO_NAME_Y + name_h; }

  graphics_context_set_text_color(ctx, color_fg());
  if (running) {
    // Big ticking elapsed time (numeric font: digits/colon only).
    char elapsed[16];
    data_timer_elapsed_str(elapsed, sizeof(elapsed));
    graphics_draw_text(ctx, elapsed, f_big, GRect(lx, block_y, lw, block_h),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  } else {
    // Idle call to action.
    const char *cta = data_last_activity_id() > 0 ? i18n(STR_START_AGAIN)
                                                  : i18n(STR_CHOOSE_ACTIVITY);
    graphics_draw_text(ctx, cta, f_name, GRect(lx, block_y, lw, block_h),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  }

  if (show_cust) {
    graphics_context_set_text_color(ctx, color_fg());
    graphics_draw_text(ctx, cust, f_proj, GRect(bx, H - icon_h - next_h - 24, bw, 22),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  }
  if (next) {
    char line[PROJ_NAME_LEN + 16];
    snprintf(line, sizeof(line), "%s: %s", i18n(STR_HERO_NEXT), next);
    graphics_context_set_text_color(ctx, accent);
    graphics_draw_text(ctx, line, f_label, GRect(bx, H - icon_h - 20, bw, 18),
                       GTextOverflowModeTrailingEllipsis, al, NULL);
  }
}

// --- Input -------------------------------------------------------------------

static void go_to_list(void) {
  window_stack_push(activity_list_window(), true);
}

// Restart the last activity (the idle call to action).
static void start_again(void) {
  if (data_last_activity_id() <= 0) { go_to_list(); return; }
  Activity a = { .id = data_last_activity_id() };
  strncpy(a.name, data_last_activity_name(), ACT_NAME_LEN - 1);
  a.name[ACT_NAME_LEN - 1] = '\0';
  timer_start(&a);
}

static void select_click(ClickRecognizerRef recognizer, void *ctx) {
  if (data_timer()->status == TIMER_RUNNING) {
    go_to_list();                    // running: jump in to switch/stop
  } else {
    start_again();                   // idle: repeat, or open the list
  }
}

static void select_long_click(ClickRecognizerRef recognizer, void *ctx) {
  if (data_timer()->status == TIMER_RUNNING) {
    timer_open_stop_menu();
  } else {
    timer_open_long_press_menu();
  }
}

static void down_click(ClickRecognizerRef recognizer, void *ctx) {
  go_to_list();
}

// Long Down: the recent activities, across every project.
static void down_long_click(ClickRecognizerRef recognizer, void *ctx) {
  recents_push();
}

static void up_click(ClickRecognizerRef recognizer, void *ctx) {
  if (has_project_row()) { project_picker_push_projects(); }
}

static void up_long_click(ClickRecognizerRef recognizer, void *ctx) {
  if (has_project_row()) { project_picker_push_customers(); }
}

static void click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
  window_long_click_subscribe(BUTTON_ID_SELECT, 0, select_long_click, NULL);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click);
  window_long_click_subscribe(BUTTON_ID_DOWN, 0, down_long_click, NULL);
  window_single_click_subscribe(BUTTON_ID_UP, up_click);
  window_long_click_subscribe(BUTTON_ID_UP, 0, up_long_click, NULL);
}

bool hero_is_top(void) {
  return s_window && window_stack_get_top_window() == s_window;
}

#ifdef PBL_TOUCH
// Gesture decoding lives in touch_nav.h, shared with the list windows; the
// app-wide subscription in pebblekimai.c forwards the events here.
static void tap(GPoint p) {
  bool running = data_timer()->status == TIMER_RUNNING;
  // The header does nothing: some panels report a tap at the left edge as one at
  // the very top, and that must not open a random window.
  if (p.y < 0) { return; }
  if (p.y >= s_main_btn.origin.y - 4) {
    // The whole strip is taken, so a tap just beside a button still counts.
    bool recent = !grect_is_empty(&s_recent_btn) &&
        PBL_IF_ROUND_ELSE(p.y >= s_main_btn.origin.y + s_main_btn.size.h + 2,
                          p.x >= s_recent_btn.origin.x - 3);
    if (recent)       { recents_push(); }
    else if (running) { timer_open_stop_menu(); }   // asks first
    else              { start_again(); }
  } else if (p.y < s_project_end && has_project_row()) {
    project_picker_push_projects();
  } else if (s_customer_y > 0 && p.y >= s_customer_y) {
    project_picker_push_customers();
  } else {
    go_to_list();
  }
}

void hero_handle_touch(const TouchEvent *event) {
  GPoint point;
  switch (touch_nav_feed(NULL, event, &point)) {
    // Touch events are in screen coordinates, the card is below the header.
    case TOUCH_NAV_TAP:      tap(GPoint(point.x, point.y - HEADER_BAR_HEIGHT)); break;
    case TOUCH_NAV_SWIPE_UP: go_to_list(); break;
    case TOUCH_NAV_BACK:     window_stack_pop(true); break;   // leaves the app, as BACK does
    default: break;
  }
}
#endif

// --- Second tick (elapsed repaint) -------------------------------------------
// Only runs while a timer is actually running and the hero is on screen, so an
// idle open app does not wake the CPU once a second for nothing.

static void second_tick(void *data) {
  s_tick = NULL;
  if (!s_shown || data_timer()->status != TIMER_RUNNING) { return; }
  if (s_body) { layer_mark_dirty(s_body); }
  header_bar_refresh();
  s_tick = app_timer_register(1000, second_tick, NULL);
}

// Starts the ticker if a timer is running and the hero is visible (idempotent).
static void ensure_tick(void) {
  if (s_shown && !s_tick && data_timer()->status == TIMER_RUNNING) {
    s_tick = app_timer_register(1000, second_tick, NULL);
  }
}

// The colours of the background setting; again whenever it may have changed.
static void apply_colors(void) {
  if (s_window) window_set_background_color(s_window, color_bg());
  appearance_ink(s_ico_running);
  appearance_ink(s_ico_last);
#ifdef PBL_TOUCH
  appearance_ink(s_ico_recent);
#endif
}

// --- Window lifecycle --------------------------------------------------------

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect b = layer_get_bounds(root);

  s_f_name   = fonts_load_custom_font(resource_get_handle(RESOURCE_ID_FONT_RAJDHANI_24));
  s_f_big    = fonts_load_custom_font(resource_get_handle(RES_FONT_BIG));
  s_ico_running = gbitmap_create_with_resource(RESOURCE_ID_IMG_STATUS_RUNNING);
  s_ico_last    = gbitmap_create_with_resource(RESOURCE_ID_IMG_STATUS_LAST);
#ifdef PBL_TOUCH
  s_ico_recent  = gbitmap_create_with_resource(RESOURCE_ID_IMG_RECENT);
#endif

  s_body = layer_create(GRect(0, HEADER_BAR_HEIGHT, b.size.w, b.size.h - HEADER_BAR_HEIGHT));
  layer_set_update_proc(s_body, draw_card);
  layer_add_child(root, s_body);

  s_header = header_bar_create(b.size.w);
  layer_add_child(root, s_header);

  window_set_click_config_provider(window, click_config);
  (void)window_set_touch_bridge_disabled(window, true);   // a card, not a menu: own tap zones
}

static void window_appear(Window *window) {
  apply_colors();
  header_bar_set_active(s_header, false);   // the card shows elapsed; header keeps the title
  s_shown = true;
  ensure_tick();
  if (s_body) { layer_mark_dirty(s_body); }
}

static void window_disappear(Window *window) {
  s_shown = false;
  if (s_tick) { app_timer_cancel(s_tick); s_tick = NULL; }
}

static void window_unload(Window *window) {
  if (s_body) { layer_destroy(s_body); s_body = NULL; }
  if (s_header) { layer_destroy(s_header); s_header = NULL; }
  if (s_f_name)   { fonts_unload_custom_font(s_f_name);   s_f_name = NULL; }
  if (s_f_big)    { fonts_unload_custom_font(s_f_big);    s_f_big = NULL; }
  if (s_ico_running) { gbitmap_destroy(s_ico_running); s_ico_running = NULL; }
  if (s_ico_last)    { gbitmap_destroy(s_ico_last);    s_ico_last = NULL; }
#ifdef PBL_TOUCH
  if (s_ico_recent)  { gbitmap_destroy(s_ico_recent);  s_ico_recent = NULL; }
#endif
}

Window *hero_window(void) {
  if (!s_window) {
    s_window = window_create();
    window_set_background_color(s_window, color_bg());
    window_set_window_handlers(s_window, (WindowHandlers) {
      .load = window_load,
      .appear = window_appear,
      .disappear = window_disappear,
      .unload = window_unload,
    });
  }
  return s_window;
}

void hero_reload(void) {
  apply_colors();
  if (s_body) { layer_mark_dirty(s_body); }
  header_bar_refresh();
  ensure_tick();   // a timer may have just started while the hero is up
}

void hero_destroy(void) {
  if (s_window) {
    window_destroy(s_window);
    s_window = NULL;
  }
}
