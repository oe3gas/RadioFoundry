// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The mailbox client's pages (docs/spec/aprs.md 9.5, CONFIG_PACKET_TBC): a start page of tiles, mail, chat, bulletins and
// stations of a TinyBox mailbox, over core/packet/tbc.h. Made for a keypad: a digit picks, * opens a page's menu, a mail
// is put together from phrases, and typing is the last resort. A large color display gets tiles, rows of two lines and
// bubbles; a small one the same pages as plain lists.
#include "config.h"
#if CONFIG_PACKET_TBC
#include <string.h>
#include "ui_nav.h"
#include "ui_svc_aprs.h"
#include "ui_svc_packet.h"
#include "packet/packet_key.h"
#include "packet/tbc.h"
#include "fmt.h"
#include "i18n.h"

#define F_SMALL		(ui_layout.small)
#define F_TINY		(ui_layout.tiny)
#define HINT_PICK	TRN(HINT_0_9_PICK_BACK, "0-9 pick  Back")

// Room for tiles and rows of two lines, and colors for the focus and the bubbles
static bool big(void)
{
	return gfx_bpp() > 1 && gfx_width() >= 200 && gfx_height() >= 200;
}

static color_t dim(void)
{
	return gfx_bpp() > 1 ? ui_col.dim : ui_col.fg;
}

static bool ready(const tbc_view_t *v)
{
	return v->state == TBC_READY;
}

// Says why not, when something needs the mailbox
static bool need_box(void)
{
	tbc_view_t v;
	tbc_view(&v);
	if (!ready(&v)) {
		ui_toast(v.state == TBC_OFF ? TR(PACKET_STATE_NOT_CONNECTED, "Not connected") :
			v.state == TBC_OTHER ? TR(TBC_TOAST_TERMINAL_ONLY, "No TinyBox: use the terminal") :
			TR(TBC_TOAST_NOT_LOGGED_IN, "Not logged in yet"));
	}
	return ready(&v);
}

// ======================= Drawing =======================

// The title, and the mailbox in the status strip in place of the channel's mode
static int top(const char *prefix, const char *name)
{
	static tbc_view_t v;
	tbc_view(&v);
	gfx_clear(ui_col.bg);
	ui_st.strip_word = ready(&v) ? v.box : NULL;
	int y = ui_draw_top(ui_view(), &ui_st, prefix, name);
	ui_st.strip_word = NULL;
	return y;
}

static void finish(const char *hint)
{
	ui_draw_banner(&ui_st);
	ui_draw_bottom(&ui_st, hint);
}

static int bottom(void)
{
	return ui_st.hints || ui_st.toast != NULL ? ui_layout.hint_y : gfx_height();
}

// A text of at most max_w pixels, its end left out when it is longer; returns where it ends
static int text(const font_t *f, int x, int y, int max_w, const char *s, color_t c)
{
	char t[64];
	size_t n = strlen(s), fit = max_w > 0 ? (size_t)(max_w / f->w) : 0u;
	fit = fit < sizeof t - 1u ? fit : sizeof t - 1u;
	if (n > fit) {
		n = fit > 0 ? fit - 1u : 0u;
		memcpy(t, s, n);
		if (fit > 0) {
			t[n++] = GLYPH_ELLIPSIS[0];
		}
	} else {
		memcpy(t, s, n);
	}
	t[n] = '\0';
	return gfx_text(f, x, y, t, c);
}

static void text_right(const font_t *f, int x, int y, const char *s, color_t c)
{
	gfx_text(f, x - gfx_text_width(f, s), y, s, c);
}

static void line(int x0, int y0, int x1, int y1, color_t c)
{
	int dx = x1 - x0, dy = y1 - y0;
	int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, n = ax > ay ? ax : ay;
	for (int i = 0; i <= n; i++) {
		gfx_fill(x0 + (n ? dx * i / n : 0), y0 + (n ? dy * i / n : 0), 2, 2, c);
	}
}

static void box(int x, int y, int w, int h, color_t c)
{
	gfx_rect(x, y, w, h, c);
	gfx_rect(x + 1, y + 1, w - 2, h - 2, c);
}

static void dot(int x, int y, color_t c)
{
	gfx_fill(x + 1, y, 4, 6, c);
	gfx_fill(x, y + 1, 6, 4, c);
}

// A ring two pixels wide, its quadrants by bit: 1 upper right, 2 upper left, 4 lower left, 8 lower right
static void arc(int cx, int cy, int r, int quads, color_t c)
{
	for (int y = -r; y <= r; y++) {
		for (int x = -r; x <= r; x++) {
			int d = x * x + y * y, q = x >= 0 ? (y <= 0 ? 1 : 8) : (y <= 0 ? 2 : 4);
			if (d <= r * r + r && d >= (r - 2) * (r - 2) + r - 2 && (quads & q)) {
				gfx_pixel(cx + x, cy + y, c);
			}
		}
	}
}

static void check(int x, int y, color_t c)
{
	line(x, y + 5, x + 3, y + 9, c);
	line(x + 3, y + 9, x + 10, y, c);
}

typedef enum {
	IC_MAIL, IC_CHAT, IC_BULLETIN, IC_STATION, IC_PEN, IC_SYNC, IC_MONITOR, IC_TERMINAL, IC_PLUG, IC_REPLY, IC_PHRASE, IC_BIN,
	IC_UP, IC_FONT, IC_DOWN, IC_UNREAD, IC_KEEP, IC_SMILE, IC_QUOTE, IC_WHO, IC_CLOCK, IC_LEAVE, IC_TEXT,
} icon_t;

static void person(int x, int y, const char *with, color_t c)
{
	arc(x + 12, y + 6, 5, 15, c);
	arc(x + 12, y + 23, 10, 3, c);
	gfx_fill(x + 2, y + 22, 21, 2, c);
	gfx_text(F_SMALL, x + 24, y + 2, with, c);
}

// 32 x 24 pixels from x, y; bg: what is behind it
static void icon(icon_t k, int x, int y, color_t c, color_t bg)
{
	static const uint8_t spectrum[] = { 4, 9, 6, 16, 11, 19, 7, 12, 5 };
	switch (k) {
	case IC_MAIL:
		box(x + 1, y + 2, 30, 20, c);
		line(x + 2, y + 3, x + 15, y + 13, c);
		line(x + 15, y + 13, x + 28, y + 3, c);
		break;
	case IC_CHAT:
		box(x + 1, y + 1, 30, 17, c);
		line(x + 8, y + 17, x + 6, y + 22, c);
		line(x + 6, y + 22, x + 14, y + 17, c);
		for (int i = 0; i < 3; i++) {
			gfx_fill(x + 8 + i * 7, y + 8, 3, 3, c);
		}
		break;
	case IC_BULLETIN:
		box(x + 5, y, 22, 24, c);
		gfx_fill(x + 9, y + 5, 14, 3, c);
		for (int i = 0; i < 3; i++) {
			gfx_hline(x + 9, y + 11 + i * 4, i == 2 ? 8 : 14, c);
		}
		break;
	case IC_STATION:
		arc(x + 15, y + 8, 8, 1 | 2, c);
		arc(x + 15, y + 8, 14, 1 | 2, c);
		gfx_fill(x + 8, y - 7, 16, 4, bg);	// the outer wave is two arcs, left and right
		gfx_fill(x + 15, y + 8, 2, 16, c);
		gfx_fill(x + 11, y + 22, 10, 2, c);
		dot(x + 13, y + 5, c);
		break;
	case IC_PEN:
		line(x + 8, y + 15, x + 21, y + 2, c);
		line(x + 13, y + 20, x + 26, y + 7, c);
		line(x + 21, y + 2, x + 26, y + 7, c);
		line(x + 8, y + 15, x + 6, y + 22, c);
		line(x + 6, y + 22, x + 13, y + 20, c);
		break;
	case IC_SYNC:
		arc(x + 15, y + 12, 10, 2 | 8, c);
		gfx_fill(x + 15, y + 2, 6, 2, c);
		gfx_fill(x + 10, y + 21, 6, 2, c);
		for (int i = 0; i < 5; i++) {
			gfx_vline(x + 21 + i, y - 1 + i, 9 - 2 * i, c);
			gfx_vline(x + 9 - i, y + 18 + i, 9 - 2 * i, c);
		}
		break;
	case IC_CLOCK:
		arc(x + 15, y + 12, 10, 15, c);
		gfx_fill(x + 15, y + 6, 2, 8, c);
		gfx_fill(x + 15, y + 12, 6, 2, c);
		break;
	case IC_MONITOR:
		gfx_hline(x + 1, y + 21, 30, c);
		for (unsigned i = 0; i < sizeof spectrum; i++) {
			gfx_fill(x + 2 + (int)(i * 3u + i / 3u), y + 20 - spectrum[i], 2, spectrum[i], c);
		}
		break;
	case IC_TERMINAL:
		box(x + 1, y + 1, 30, 22, c);
		line(x + 6, y + 7, x + 11, y + 12, c);
		line(x + 11, y + 12, x + 6, y + 17, c);
		gfx_fill(x + 15, y + 16, 9, 2, c);
		break;
	case IC_PLUG:
		gfx_fill(x + 1, y + 11, 8, 2, c);
		gfx_fill(x + 23, y + 11, 8, 2, c);
		box(x + 8, y + 6, 6, 12, c);
		box(x + 18, y + 6, 6, 12, c);
		break;
	case IC_REPLY:
		line(x + 5, y + 10, x + 13, y + 2, c);
		line(x + 5, y + 10, x + 13, y + 18, c);
		gfx_fill(x + 6, y + 10, 18, 2, c);
		gfx_fill(x + 24, y + 11, 2, 11, c);
		break;
	case IC_PHRASE:
		for (int r = 0; r < 3; r++) {
			for (int i = 0; i < 2; i++) {
				box(x + 2 + i * 14 + (r == 1 ? 2 : 0), y + 1 + r * 8, 13, 7, c);
			}
		}
		break;
	case IC_BIN:
		gfx_fill(x + 6, y + 3, 20, 2, c);
		gfx_fill(x + 13, y, 6, 3, c);
		box(x + 8, y + 6, 16, 18, c);
		gfx_vline(x + 13, y + 10, 10, c);
		gfx_vline(x + 18, y + 10, 10, c);
		break;
	case IC_UP:
	case IC_DOWN:
		for (int i = 0; i < 10; i++) {
			gfx_hline(x + 15 - i, k == IC_UP ? y + 3 + i : y + 21 - i, 2 * i + 1, c);
		}
		gfx_fill(x + 13, k == IC_UP ? y + 13 : y + 3, 5, 9, c);
		break;
	case IC_FONT:
		gfx_text(ui_layout.medium, x + 2, y, "A", c);
		gfx_text(F_TINY, x + 18, y + 6, "a", c);
		break;
	case IC_UNREAD:
		icon(IC_MAIL, x - 2, y + 2, c, bg);
		dot(x + 26, y, ui_col.warn);
		break;
	case IC_KEEP: person(x, y, "+", c); break;
	case IC_WHO: person(x, y, "?", c); break;
	case IC_SMILE:
		arc(x + 15, y + 12, 11, 15, c);
		gfx_fill(x + 10, y + 8, 3, 3, c);
		gfx_fill(x + 18, y + 8, 3, 3, c);
		arc(x + 15, y + 12, 6, 4 | 8, c);
		break;
	case IC_QUOTE:
		for (int i = 0; i < 2; i++) {
			gfx_fill(x + 5 + i * 12, y + 4, 8, 8, c);
			line(x + 11 + i * 12, y + 11, x + 7 + i * 12, y + 18, c);
		}
		break;
	case IC_LEAVE:
		box(x + 3, y + 1, 16, 22, c);
		gfx_fill(x + 13, y + 11, 14, 2, c);
		line(x + 23, y + 7, x + 28, y + 12, c);
		line(x + 28, y + 12, x + 23, y + 17, c);
		break;
	case IC_TEXT: break;
	}
}

// --- Tiles: nine rows of a list, drawn as the keypad lies ---

typedef struct {
	tr_id_t label;
	uint8_t ic;		// icon_t
	const char *word;	// IC_TEXT: this instead
} tile_t;

static void tile_item(const tile_t *t, uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	if (i >= 9u) {
		return;
	}
	str_copy(it->label, sizeof it->label, t[i].word != NULL ? t[i].word : tr(t[i].label));
}

static void tiles_draw(const tile_t *t, int y, const char *hint)
{
	const ui_scr_def_t *d = ui_scr[ui_frame()->scr];
	int w = gfx_width(), h = bottom() - y;
	for (int i = 0; i < 9; i++) {
		int cx = i % 3, cy = i / 3;
		int x0 = w * cx / 3, x1 = w * (cx + 1) / 3 - (cx == 2), y0 = y + h * cy / 3, y1 = y + h * (cy + 1) / 3 - (cy == 2);
		bool f = i == ui_frame()->focus;
		color_t c = f ? ui_col.focus_fg : ui_col.fg;
		char key[2] = { (char)('1' + i), '\0' };
		ui_item_t it = { 0 };
		d->item((uint16_t)i, &it);
		if (f) {
			gfx_fill(x0, y0, x1 - x0, y1 - y0, ui_col.focus);
		}
		gfx_rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, ui_col.line);
		gfx_text(F_SMALL, x0 + 4, y0 + 2, key, f ? c : ui_col.dim);
		int mid = (x0 + x1) / 2;
		const char *name = t[i].word != NULL ? TR(TBC_TILE_SEND, "send") : it.label;
		int lw = gfx_text_width(F_TINY, name);
		lw = lw < x1 - x0 ? lw : x1 - x0;
		int ly = y1 - F_TINY->h - 1;
		int iy = (y0 + ly) / 2 - 9;	// a little low: clear of the digit
		if (t[i].word != NULL) {
			gfx_text(ui_layout.medium, mid - gfx_text_width(ui_layout.medium, t[i].word) / 2, iy, t[i].word,
				f ? c : ui_col.priv);
		} else {
			icon((icon_t)t[i].ic, mid - 16, iy, (it.flags & UI_ITEM_DIM) && !f ? ui_col.dim : c,
				f ? ui_col.focus : ui_col.bg);
		}
		if (it.value[0] != '\0') {
			int bw = gfx_text_width(F_SMALL, it.value) + 6;
			gfx_round_fill(x1 - bw - 2, y0 + 3, bw, F_SMALL->h, ui_col.warn);
			gfx_text(F_SMALL, x1 - bw + 1, y0 + 3, it.value, ui_col.pill_dark_fg);
		}
		text(F_TINY, mid - lw / 2, ly, x1 - x0, name, (it.flags & UI_ITEM_DIM) && !f ? ui_col.dim : c);
	}
	finish(hint);
}

// The arrows as the tiles lie; a list on a small display keeps its own
static bool tile_key(const input_event_t *ev)
{
	if (!big() || ev->gesture == GESTURE_UP || !ui_has_action(ACT_NAV_LEFT)) {
		return false;
	}
	int by = ev->action == ACT_NAV_LEFT ? 8 : ev->action == ACT_NAV_RIGHT ? 1 : ev->action == ACT_NAV_UP ? 6 :
		ev->action == ACT_NAV_DOWN ? 3 : 0;
	if (by == 0) {
		return false;
	}
	ui_frame()->focus = (uint16_t)((ui_frame()->focus + by) % 9);
	ui_dirty();
	return true;
}

static bool is_key(const input_event_t *ev, uint8_t action)
{
	return ev->action == action && ev->gesture == GESTURE_PRESS;
}

// A menu's tiles: the key that opened it closes it
static bool menu_key(const input_event_t *ev)
{
	if (is_key(ev, ACT_QUICK) || is_key(ev, ACT_CONTEXT)) {
		ui_pop();
		return true;
	}
	return tile_key(ev);
}

// --- Rows of two lines ---

#define ROW_NEW		0x01u	// a dot: unread
#define ROW_DIM		0x02u
#define ROW_BADGE	0x04u	// the right text is a count of what is new
#define ROW_GET		0x08u	// its text has to be fetched
#define ROW_BAD		0x10u
#define NO_BARS		0xFFu

typedef struct {
	char num;
	uint8_t flags;
	uint8_t bars;		// 0-5, NO_BARS: none
	char a[22], ar[14];	// the first line and what stands right of it
	char b[52], br[12];	// the second
} row_t;

typedef void (*row_fn)(uint16_t i, row_t *r);

static void row_get(row_fn fn, uint16_t i, row_t *r)
{
	memset(r, 0, sizeof *r);
	r->bars = NO_BARS;
	fn(i, r);
}

// The same row for a plain list
static void row_item(row_fn fn, uint16_t i, ui_item_t *it)
{
	static row_t r;
	sbuf_t b;
	row_get(fn, i, &r);
	it->num = r.num;
	it->flags |= UI_ITEM_PREVIEW | (r.flags & ROW_NEW ? UI_ITEM_TEMP : 0u) | (r.flags & ROW_DIM ? UI_ITEM_DIM : 0u);
	sb_init(&b, it->label, sizeof it->label);
	sb_str(&b, r.a);
	if (r.b[0] != '\0') {
		sb_chr(&b, ' ');
		sb_str(&b, r.b);
	}
	str_copy(it->value, sizeof it->value, r.ar);
}

static int rows_draw(row_fn fn, uint16_t n, int y, const char *empty)
{
	static row_t r;
	ui_frame_t *fr = ui_frame();
	int h = F_SMALL->h + F_TINY->h + 4, w = gfx_width();
	int fit = (bottom() - y) / h;
	if (n == 0) {
		text(F_TINY, 3, y + 4, w - 3, empty, ui_col.dim);
		return y;
	}
	if (fr->focus >= n) {
		fr->focus = (uint16_t)(n - 1u);
	}
	if (fr->focus < fr->top) {
		fr->top = fr->focus;
	} else if (fr->focus >= fr->top + fit) {
		fr->top = (uint16_t)(fr->focus - fit + 1);
	}
	for (uint16_t i = fr->top; i < n && i < fr->top + fit; i++, y += h) {
		bool f = i == fr->focus;
		row_get(fn, i, &r);
		if (f) {
			gfx_fill(0, y, w, h, ui_col.focus);
		} else {
			gfx_hline(0, y + h - 1, w, ui_col.hint_bg);
		}
		color_t c = f ? ui_col.focus_fg : r.flags & ROW_DIM ? ui_col.dim : ui_col.fg;
		color_t d = f ? ui_col.focus_fg : ui_col.dim;
		int x = r.num != '\0' ? F_SMALL->w * 2 : 12, right = w - 4;
		if (r.num != '\0') {
			char k[2] = { r.num, '\0' };
			gfx_text(F_SMALL, 3, y + 2, k, d);
		}
		if (r.flags & ROW_NEW) {
			dot(r.num != '\0' ? 4 : 3, r.num != '\0' ? y + h - 12 : y + 8, f ? ui_col.focus_fg : ui_col.warn);
		}
		if (r.bars != NO_BARS) {
			gfx_icon_bars(right - 20, y + 4, 19, 13, 5, r.bars, r.bars <= 1u ? ui_col.tx : r.bars == 2u ? ui_col.warn :
				ui_col.rx, ui_col.line);
			right -= 26;
		} else if (r.ar[0] != '\0') {
			int bw = gfx_text_width(F_SMALL, r.ar);
			if (r.flags & ROW_BADGE) {
				gfx_round_fill(right - bw - 6, y + 2, bw + 6, F_SMALL->h - 1, ui_col.warn);
				gfx_text(F_SMALL, right - bw - 3, y + 2, r.ar, ui_col.pill_dark_fg);
			} else {
				gfx_text(F_SMALL, right - bw, y + 2, r.ar, d);
			}
			right -= bw + 8;
		}
		text(F_SMALL, x, y + 2, right - x, r.a, c);
		right = w - 4;
		if (r.br[0] != '\0') {
			right -= gfx_text_width(F_TINY, r.br);
			gfx_text(F_TINY, right, y + F_SMALL->h + 2, r.br, d);
			if (r.flags & ROW_GET) {
				right -= gfx_text_width(F_TINY, GLYPH_DOWNLOAD) + 2;
				gfx_text(F_TINY, right, y + F_SMALL->h + 2, GLYPH_DOWNLOAD, d);
			}
			right -= 6;
		}
		text(F_TINY, x, y + F_SMALL->h + 2, right - x, r.b, r.flags & ROW_BAD && !f ? ui_col.warn : d);
	}
	if (fr->top > 0) {
		gfx_fill(w - 3, y - h * (fit < n - fr->top ? fit : n - fr->top), 3, 2, ui_col.dim);
	}
	return y;
}

// --- Texts ---

static void num(char *out, size_t cap, uint32_t v)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (v > 0) {
		sb_u32(&b, v, 1);
	}
}

static void sb_size(sbuf_t *b, uint32_t n)
{
	if (n < 1000u) {
		sb_u32(b, n, 1);
		sb_str(b, " B");
	} else {
		sb_u32(b, n / 1000u, 1);
		sb_chr(b, '.');
		sb_u32(b, n % 1000u / 100u, 1);
		sb_str(b, " KB");
	}
}

// Days since 1970 as month and day (proleptic Gregorian, years counted from March)
static void sb_day(sbuf_t *b, uint32_t t, bool year)
{
	uint32_t z = t / 86400u + 719468u, era = z / 146097u, doe = z - era * 146097u;
	uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
	uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u), mp = (5u * doy + 2u) / 153u;
	uint32_t m = mp < 10u ? mp + 3u : mp - 9u;
	if (year) {
		sb_u32(b, yoe + era * 400u + (m <= 2u ? 1u : 0u), 4);
		sb_chr(b, '-');
	}
	sb_u32(b, m, 2);
	sb_chr(b, '-');
	sb_u32(b, doy - (153u * mp + 2u) / 5u + 1u, 2);
}

// The radio doesn't know its time zone: how long ago, past a day the date
static void sb_when(sbuf_t *b, uint32_t t)
{
	uint32_t now = tbc_time(ui_st.now_ms);
	if (t == 0) {
		return;
	}
	if (now == 0 || now > t + 86400u) {
		sb_day(b, t, false);
		return;
	}
	uint32_t s = now > t ? now - t : 0u;
	sb_u32(b, s < 60u ? s : s < 3600u ? s / 60u : s / 3600u, 1);
	sb_chr(b, s < 60u ? 's' : s < 3600u ? 'm' : 'h');
}

static void set_when(char *out, size_t cap, uint32_t t)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	sb_when(&b, t);
}

// Draws s in rows from y to end at most (-1: only counts); returns the rows it takes
static int wrapped(const font_t *f, const char *s, int x, int y, int w, int end, color_t c)
{
	char t[64];
	int rows = 0;
	while (*s != '\0') {
		s = ui_wrap_line(f, s, w, t, sizeof t);
		if (end >= 0 && y + f->h <= end) {
			gfx_text(f, x, y, t, c);
		}
		y += f->h;
		rows++;
	}
	return rows;
}

// ======================= Start page =======================

enum { H_MAIL, H_CHAT, H_BULLETINS, H_STATIONS, H_WRITE, H_SYNC, H_MONITOR, H_TERMINAL, H_CONNECT, H_MORE, H_COUNT };

static const tile_t home_tiles[9] = {
	{ TRN(TBC_TITLE_MAIL, "Mail"), IC_MAIL, NULL }, { TRN(TBC_TILE_CHAT, "Chat"), IC_CHAT, NULL },
	{ TRN(TBC_TILE_BULLETINS, "Bulletins"), IC_BULLETIN, NULL }, { TRN(TBC_TILE_STATIONS, "Stations"), IC_STATION, NULL },
	{ TRN(TBC_TILE_WRITE, "Write"), IC_PEN, NULL }, { TRN(TBC_TILE_SYNC, "Sync"), IC_SYNC, NULL },
	{ TRN(PACKET_TITLE_MONITOR, "Monitor"), IC_MONITOR, NULL }, { TRN(PACKET_TITLE_TERMINAL, "Terminal"), IC_TERMINAL, NULL },
	{ TRN(PACKET_TITLE_CONNECT, "Connect"), IC_PLUG, NULL },
};

// A station that called is a person: what a mailbox offers is left out
static const uint8_t call_tiles[] = { H_MONITOR, H_TERMINAL, H_CONNECT };
#define CALL_TILES	((uint16_t)sizeof call_tiles)

static bool caller(void)
{
	static packet_view_t p;
	ui_svc_packet_view(&p);
	return p.called && p.state != AX25_LINK_OFF;
}

static uint16_t home_count(void) { return caller() ? CALL_TILES : H_COUNT; }

static void home_item(uint16_t i, ui_item_t *it)
{
	static tbc_view_t v;
	static packet_view_t p;
	tbc_view(&v);
	uint16_t at = i;
	bool call = caller();
	if (call) {
		i = i < CALL_TILES ? call_tiles[i] : H_COUNT;
	}
	tile_item(home_tiles, i, it);
	item_num_set(it, (uint16_t)(at + 1u));
	switch (i) {
	case H_TERMINAL: num(it->value, sizeof it->value, call ? ui_packet_unseen() : 0u); break;
	case H_MAIL: num(it->value, sizeof it->value, v.unread); break;
	case H_CHAT: num(it->value, sizeof it->value, v.board != 0 ? v.chat_new : 0u); break;
	case H_SYNC: num(it->value, sizeof it->value, v.drafts); break;
	case H_CONNECT:
		ui_svc_packet_view(&p);
		if (p.state != AX25_LINK_OFF) {
			str_copy(it->label, sizeof it->label, TR(TBC_TILE_DISCONN, "Disconn"));
		}
		break;
	case H_MORE: str_copy(it->label, sizeof it->label, TR(TBC_ROW_MORE, "More")); break;
	default: break;
	}
}

static void chat_open(void)
{
	tbc_view_t v;
	tbc_view(&v);
	if (ready(&v)) {
		ui_push(v.board != 0 ? SCR_TBC_CHAT : SCR_TBC_BOARDS, 0);
	} else {
		(void)need_box();
	}
}

static void home_select(uint16_t i, bool hold)
{
	(void)hold;
	static packet_view_t p;
	tbc_view_t v;
	tbc_view(&v);
	ui_svc_packet_view(&p);
	if (caller()) {
		i = i < CALL_TILES ? call_tiles[i] : H_COUNT;
	}
	switch (i) {
	case H_COUNT: break;
	case H_MAIL: ui_push(SCR_TBC_MAIL, 0); break;
	case H_CHAT: chat_open(); break;
	case H_BULLETINS: ui_push(SCR_TBC_RUBRICS, 0); break;
	case H_STATIONS: ui_push(SCR_TBC_STATIONS, 0); break;
	case H_WRITE: ui_push(SCR_TBC_TO, 0); break;
	case H_SYNC:
		if (p.state == AX25_LINK_OFF) {
			ui_push(SCR_PACKET_CONNECT, 0);		// connecting ends in an exchange of its own
			break;
		}
		if (v.state == TBC_READY) {
			tbc_sync();
		}
		ui_push(SCR_TBC_SYNC, 0);
		break;
	case H_MONITOR: ui_push(SCR_PACKET_MON, 0); break;
	case H_TERMINAL: ui_push(SCR_PACKET_TERM, 0); break;
	case H_CONNECT:
		if (p.state != AX25_LINK_OFF) {
			ui_svc_packet_disconnect();
			ui_dirty();
		} else {
			ui_push(SCR_PACKET_CONNECT, 0);
		}
		break;
	default: ui_push(SCR_PACKET, 0); break;
	}
}

static const char *home_title(void)
{
	static char t[32];
	static packet_view_t p;
	if (!caller()) {
		return tr(TRX(TBC_TITLE, "TBClient"));
	}
	sbuf_t b;
	ui_svc_packet_view(&p);
	sb_init(&b, t, sizeof t);
	sb_str(&b, TR(PACKET_TITLE_CONNECTED, "Connected:"));
	sb_chr(&b, ' ');
	sb_str(&b, p.peer);
	return t;
}

// Three tiles as wide as the page
static void call_draw(void)
{
	int y = top(NULL, home_title()), w = gfx_width(), h = (bottom() - y) / (int)CALL_TILES;
	if (ui_frame()->focus >= CALL_TILES) {
		ui_frame()->focus = 0;
	}
	for (uint16_t i = 0; i < CALL_TILES; i++, y += h) {
		ui_item_t it = { 0 };
		bool f = i == ui_frame()->focus;
		color_t c = f ? ui_col.focus_fg : ui_col.fg;
		char key[2] = { (char)('1' + i), '\0' };
		home_item(i, &it);
		if (f) {
			gfx_fill(0, y, w, h, ui_col.focus);
		}
		gfx_rect(0, y, w, h + 1, ui_col.line);
		gfx_text(F_SMALL, 4, y + 2, key, f ? c : ui_col.dim);
		icon((icon_t)home_tiles[call_tiles[i]].ic, 36, y + h / 2 - 12, c, f ? ui_col.focus : ui_col.bg);
		gfx_text(ui_layout.medium, 90, y + (h - ui_layout.medium->h) / 2, it.label, c);
		if (it.value[0] != '\0') {
			int bw = gfx_text_width(F_SMALL, it.value) + 6;
			gfx_round_fill(w - bw - 4, y + 3, bw, F_SMALL->h, ui_col.warn);
			gfx_text(F_SMALL, w - bw - 1, y + 3, it.value, ui_col.pill_dark_fg);
		}
	}
	finish(TR(TBC_HINT_CALL, "1-3 pick  Back"));
}

static bool home_key(const input_event_t *ev)
{
	return !caller() && tile_key(ev);	// a column of tiles: the list's own keys
}

static void home_draw(void)
{
	static packet_view_t p;
	tbc_view_t v;
	char t[12];
	sbuf_t b;
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	if (caller()) {
		call_draw();
		return;
	}
	int y = top(NULL, home_title());
	tbc_view(&v);
	ui_svc_packet_view(&p);
	bool up = p.state == AX25_LINK_UP || p.state == AX25_LINK_RECOVERING;
	int x = text(F_SMALL, 3, y + 1, gfx_width() - 80, ui_packet_state(&p), up ? ui_col.rx : ui_col.dim);
	if (up) {
		sb_init(&b, t, sizeof t);
		sb_mmss(&b, (ui_st.now_ms - p.up_ms) / 1000u);
		gfx_text(F_SMALL, x + F_SMALL->w, y + 1, t, ui_col.dim);
	}
	if (v.drafts > 0) {	// what waits to be sent
		sb_init(&b, t, sizeof t);
		sb_str(&b, GLYPH_ARROW);
		sb_u32(&b, v.drafts, 1);
		text_right(F_SMALL, gfx_width() - 4, y + 1, t, ui_col.warn);
	}
	tiles_draw(home_tiles, y + F_SMALL->h + 2, TR(TBC_HINT_HOME, "0 more  Back"));
}

const ui_scr_def_t ui_tbc_screen = {
	.name = "tbc", .flags = SF_LIST | SF_NUMBERED, .title = home_title, .hint = HINT_PICK,
	.count = home_count, .item = home_item, .select = home_select, .draw = home_draw, .key = home_key,
};

// ======================= Login and exchange =======================

static void sync_draw(void)
{
	static packet_view_t p;
	tbc_view_t v;
	char t[48];
	sbuf_t b;
	tbc_view(&v);
	ui_svc_packet_view(&p);
	int w = gfx_width(), end = bottom();
	const font_t *f = big() ? F_SMALL : F_TINY;
	int y = top(TR(TBC_TILE_SYNC, "Sync"), p.state != AX25_LINK_OFF ? p.peer : NULL) + (big() ? 6 : 1);
	int step = big() ? f->h + 6 : f->h;
	bool up = p.state == AX25_LINK_UP || p.state == AX25_LINK_RECOVERING;
	bool end_ok = v.sync == TBC_SYNC_DONE;
	const char *say = NULL;
	if (!up) {
		say = ui_packet_state(&p);
	} else if (!v.key) {
		say = packet_key_state() == PACKET_KEY_UNSAVED ?
			TR(TBC_BODY_KEY_UNSAVED, "The radio's key can't be saved now. Trying again.") :
			TR(TBC_BODY_KEY_MAKING, "Making the radio's key from receiver noise...");
	} else if (v.state == TBC_WAITING) {
		say = TR(TBC_BODY_KEY_WAITING, "This radio's key is new to the mailbox. Ask its operator to release it, then press OK.");
	} else if (v.state == TBC_REFUSED) {
		say = TR(TBC_BODY_REFUSED, "The mailbox refused this radio's key.");
	} else if (v.state == TBC_OTHER) {
		say = TR(TBC_TOAST_TERMINAL_ONLY, "No TinyBox: use the terminal");
	}
	if (say != NULL) {
		if (up && v.key && (v.state == TBC_WAITING || v.state == TBC_REFUSED)) {	// the key's number, or why
			const char *s = v.state == TBC_WAITING ? v.print : v.why;
			const font_t *m = gfx_text_width(ui_layout.medium, s) <= w - 6 ? ui_layout.medium : f;
			gfx_text(m, 3, y, s, gfx_bpp() > 1 ? ui_col.warn : ui_col.fg);
			y += m->h + (big() ? 6 : 1);
		}
		(void)wrapped(f, say, 3, y, w - 6, end, ui_col.fg);
		finish(v.state == TBC_WAITING || v.state == TBC_REFUSED ? TR(TBC_HINT_ASK_AGAIN, "OK ask again  Back") :
			TR(HINT_BACK, "Back"));
		return;
	}
	static const tr_id_t steps[] = { TRN(PACKET_EVENT_CONNECTED, "Connected"), TRN(TBC_STEP_KEY, "Key accepted"),
		TRN(TBC_STEP_OUTBOX, "Outbox sent"), TRN(TBC_STEP_MAIL, "Mail fetched") };
	int at = v.state != TBC_READY ? 1 : v.sync == TBC_SYNC_SENDING ? 2 : v.sync == TBC_SYNC_MAIL ? 3 : 4;
	if (v.sync == TBC_SYNC_FAILED && at == 4) {
		at = 3;
	}
	for (int i = 0; i < 4; i++, y += step) {
		bool done = i < at || end_ok;
		color_t c = done ? ui_col.fg : i == at ? ui_col.fg : dim();
		int x = f->w * 2 + 6;
		if (done && big()) {
			check(5, y + 3, ui_col.rx);
		} else if (done) {
			gfx_text(f, 3, y, "+", ui_col.fg);
		} else if (i == at) {
			gfx_text(f, 3, y, GLYPH_ARROW, gfx_bpp() > 1 ? ui_col.warn : ui_col.fg);
		}
		gfx_text(f, x, y, tr(steps[i]), c);
		uint32_t n = i == 2 ? v.sent : i == 3 ? v.got : 0u;
		if (i >= 2 && (done || n > 0)) {
			sb_init(&b, t, sizeof t);
			sb_u32(&b, n, 1);
			if (i == 3 && v.left > 0 && !end_ok) {
				sb_chr(&b, '/');
				sb_u32(&b, (uint32_t)v.got + v.left, 1);
			}
			text_right(f, w - 4, y, t, c);
		}
	}
	y += 4;
	if (big()) {
		uint32_t all = (uint32_t)v.got + v.left;
		uint32_t part = end_ok ? 100u : at < 3 ? 10u * (uint32_t)at : 30u + (all > 0 ? 70u * v.got / all : 0u);
		gfx_rect(4, y, w - 8, 16, ui_col.dim);
		gfx_fill(6, y + 2, (w - 12) * (int)part / 100, 12, ui_col.focus);
		y += 22;
	}
	sb_init(&b, t, sizeof t);
	if (v.sync == TBC_SYNC_FAILED) {
		sb_str(&b, TR(TBC_BODY_STOPPED, "Stopped. "));
		sb_str(&b, v.why);
	} else if (end_ok) {
		sb_str(&b, v.unread > 0 ? TR(TBC_BODY_UNREAD, "Unread mail: ") : TR(TBC_BODY_NOTHING_NEW, "Done, nothing unread"));
		if (v.unread > 0) {
			sb_u32(&b, v.unread, 1);
		}
	} else {
		sb_size(&b, v.sync_bytes);
	}
	y += (wrapped(f, t, 4, y, w - 8, end, ui_col.fg) + 0) * f->h + 6;
	if (big() && end_ok) {
		(void)wrapped(F_TINY, TR(TBC_BODY_LONG_TEXTS, "Long texts come when you open them."), 4, y, w - 8, end, ui_col.dim);
	}
	finish(end_ok && v.unread > 0 ? TR(TBC_HINT_TO_MAIL, "OK mail  Back") : !ready(&v) || end_ok || v.sync == TBC_SYNC_FAILED ?
		TR(HINT_BACK, "Back") : TR(TBC_HINT_STOP, "OK stop  Back"));
}

static bool sync_key(const input_event_t *ev)
{
	tbc_view_t v;
	if (!is_key(ev, ACT_SELECT)) {
		return false;
	}
	tbc_view(&v);
	if (v.state == TBC_WAITING || v.state == TBC_REFUSED) {
		tbc_sync();
	} else if (v.state == TBC_READY && (v.sync == TBC_SYNC_SENDING || v.sync == TBC_SYNC_MAIL)) {
		tbc_abort();
	} else {
		ui_pop();
		if (ready(&v) && v.unread > 0) {
			ui_push(SCR_TBC_MAIL, 0);
		}
	}
	ui_dirty();
	return true;
}

const ui_scr_def_t ui_tbc_sync_screen = {
	.name = "tbc-sync", .draw = sync_draw, .key = sync_key,
};

// ======================= Writing =======================

static struct {
	char to[TBC_CALL_MAX + 1];
	char subject[TBC_SUBJECT_MAX + 1];
	char text[TBC_DRAFT_MAX + 1];
	uint32_t from_draft;		// the outbox's mail that is changed, 0: a new one
} ed;
static bool for_chat;			// the phrases go to the chat, not into the mail
static uint16_t chat_ref = TBC_NO_SEQ;	// the line it answers

static void ed_start(const char *to, const char *subject)
{
	memset(&ed, 0, sizeof ed);
	str_copy(ed.to, sizeof ed.to, to);
	if (subject[0] != '\0') {
		sbuf_t b;
		sb_init(&b, ed.subject, sizeof ed.subject);
		if (strncmp(subject, "Re:", 3) != 0) {
			sb_str(&b, "Re: ");
		}
		sb_str(&b, subject);
	}
	for_chat = false;
}

static void ed_add(const char *s)
{
	size_t n = strlen(ed.text), k = strlen(s);
	if (k == 0) {
		return;
	}
	if (n + k + 1u > TBC_DRAFT_MAX) {
		ui_toast(TR(TEXT_TOAST_FULL, "That's the most it can hold"));
		return;
	}
	if (n > 0) {
		ed.text[n++] = '\n';
	}
	memcpy(ed.text + n, s, k + 1u);
}

// A line for the chat or the mail is there
static void line_done(const char *s)
{
	if (s[0] == '\0') {
		return;
	}
	if (for_chat) {
		if (!tbc_say(s, chat_ref) && need_box()) {
			ui_toast(TR(PACKET_TOAST_WAIT, "Wait: still sending"));
		}
		chat_ref = TBC_NO_SEQ;
		ui_dirty();
		return;
	}
	ed_add(s);
	if (ui_frame()->scr != SCR_TBC_CHECK) {
		ui_push(SCR_TBC_CHECK, 0);
	}
	ui_dirty();
}

// Phrases: what a mail is mostly made of. They are sent, so they come in the language of who reads them, not in the
// menus': # changes it. Marks: a time, a frequency, our callsign
#define PH_TIME		'\x01'
#define PH_FREQ		'\x02'
#define PH_CALL		'\x03'
#define PHRASES		8u

static const char *const phrases[2][PHRASES] = {
	{ "Thanks for the mail.", "Yes, that works for me.", "No, sorry, I can't.", "QRV at \x01.", "QRV on \x02.",
	  "I'll get back to you.", "QSL via bureau, please.", "73 de \x03" },
	{ "Danke f\xFCr die Mail.", "Ja, passt. Bin dabei.", "Nein, geht leider nicht.", "Bin um \x01 QRV.", "QRV auf \x02.",
	  "Melde mich sp\xE4ter.", "Bitte QSL via B\xFCro.", "73 de \x03" },
};
static uint16_t ph_min = 19u * 60u;	// the time offered, minutes
static uint32_t ph_hz;

static void sb_phrase(sbuf_t *b, const char *s, int *from, int *to)
{
	aprs_view_t a;
	char *start = b->p;
	*from = *to = 0;
	(void)ui_svc_aprs_view(&a);
	if (ph_hz == 0) {
		ph_hz = a.packet_hz;
	}
	for (; *s != '\0'; s++) {
		bool field = *s == PH_TIME || *s == PH_FREQ;
		*from = field ? (int)(b->p - start) : *from;
		switch (*s) {
		case PH_TIME:
			sb_u32(b, ph_min / 60u, 2);
			sb_chr(b, ':');
			sb_u32(b, ph_min % 60u, 2);
			break;
		case PH_FREQ: sb_freq(b, ph_hz); break;
		case PH_CALL: {
			size_t n = strcspn(a.call, "-");
			for (size_t i = 0; i < n; i++) {
				sb_chr(b, a.call[i]);
			}
			break;
		}
		default: sb_chr(b, *s); break;
		}
		*to = field ? (int)(b->p - start) : *to;
	}
}

// The words the typing page offers (ui_menus.c)
bool ui_tbc_word(uint8_t i, char *out, size_t cap)
{
	static const char *const words[2][5] = { { "QRV", "SWR", "QTH", "repeater", "antenna" },
		{ "QRV", "SWR", "QTH", "Relais", "Antenne" } };
	static const char freq[] = { PH_FREQ, '\0' };
	sbuf_t b;
	int from, to;
	sb_init(&b, out, cap);
	if (i == 0) {
		sb_phrase(&b, freq, &from, &to);
	} else if (i <= 5u) {
		sb_str(&b, words[ui_svc_packet_phrases()][i - 1u]);
	} else if (i == 6u) {
		sb_phrase(&b, "73 de \x03", &from, &to);
	}
	return i <= 6u;
}

static uint16_t phrase_count(void) { return PHRASES + 1u; }

static void phrase_item(uint16_t i, ui_item_t *it)
{
	sbuf_t b;
	int from, to;
	it->num = (char)(i < PHRASES ? '1' + i : '0');
	if (i >= PHRASES) {
		str_copy(it->label, sizeof it->label, TR(TBC_ROW_TYPE, "Type it yourself"));
		return;
	}
	sb_init(&b, it->label, sizeof it->label);
	sb_phrase(&b, phrases[ui_svc_packet_phrases()][i], &from, &to);
}

static void typed(void)
{
	line_done(ui_menus_packet_typed());
}

static void type_line(void)
{
	ui_menus_packet_text(for_chat ? TRN(TBC_TILE_CHAT, "Chat") : TRN(TBC_TITLE_MAIL, "Mail"), TBC_SAY_MAX,
		for_chat ? UI_PACKET_TEXT_LINE : UI_PACKET_TEXT_PART, typed);
}

static void phrase_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_item_t it = { 0 };
	phrase_item(i, &it);
	ui_pop();
	if (i >= PHRASES) {
		type_line();
	} else {
		line_done(it.label);
	}
}

static bool phrase_key(const input_event_t *ev)
{
	uint16_t i = ui_frame()->focus;
	if (is_key(ev, ACT_CONTEXT)) {
		ui_svc_packet_set_phrases(!ui_svc_packet_phrases());
		ui_dirty();
		return true;
	}
	int dir = ev->action == ACT_NAV_LEFT ? -1 : ev->action == ACT_NAV_RIGHT ? 1 : 0;
	if (dir == 0 || ev->gesture == GESTURE_UP || i >= PHRASES) {
		return false;
	}
	if (strchr(phrases[0][i], PH_TIME) != NULL) {
		ph_min = (uint16_t)((ph_min + 1440 + dir * 30) % 1440);
	} else if (strchr(phrases[0][i], PH_FREQ) != NULL) {
		ph_hz = (uint32_t)((int32_t)ph_hz + dir * 12500);
	}
	ui_dirty();
	return true;
}

static const char *phrase_title(void)
{
	return for_chat ? TR(TBC_TILE_CHAT, "Chat") : ed.to;
}

static void phrase_draw(void)
{
	char t[40];
	sbuf_t b;
	int from, to;
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	int y = top(TR(TBC_TITLE_PHRASE, "Phrase"), phrase_title()) + 1, w = gfx_width();
	int h = (bottom() - y - 4) / (int)(PHRASES + 1u);
	h = h < F_SMALL->h + 8 ? h : F_SMALL->h + 8;
	for (uint16_t i = 0; i <= PHRASES; i++, y += h) {
		bool f = i == ui_frame()->focus;
		color_t c = f ? ui_col.focus_fg : ui_col.fg;
		char k[2] = { (char)(i < PHRASES ? '1' + i : '0'), '\0' };
		if (i == PHRASES) {
			gfx_hline(0, y + 1, w, ui_col.line);
			y += 3;
		}
		if (f) {
			gfx_fill(0, y, w, h, ui_col.focus);
		}
		int ty = y + (h - F_SMALL->h) / 2, x = F_SMALL->w * 2;
		gfx_text(F_SMALL, 3, ty, k, f ? c : ui_col.dim);
		if (i == PHRASES) {
			text(F_SMALL, x, ty, w - x, TR(TBC_ROW_TYPE, "Type it yourself"), c);
			break;
		}
		sb_init(&b, t, sizeof t);
		sb_phrase(&b, phrases[ui_svc_packet_phrases()][i], &from, &to);
		if (to > from) {	// what Left and Right change
			char field[12];
			size_t n = (size_t)(to - from) < sizeof field - 1u ? (size_t)(to - from) : sizeof field - 1u;
			memcpy(field, t + from, n);
			field[n] = '\0';
			gfx_text(F_SMALL, x, ty, t, c);
			gfx_fill(x + from * F_SMALL->w - 1, ty - 1, (int)n * F_SMALL->w + 2, F_SMALL->h + 1, ui_col.warn);
			gfx_text(F_SMALL, x + from * F_SMALL->w, ty, field, ui_col.pill_dark_fg);
		} else {
			text(F_SMALL, x, ty, w - x, t, c);
		}
	}
	finish(ui_svc_packet_phrases() ? TR(TBC_HINT_PHRASE_DE, "# English  Back") : TR(TBC_HINT_PHRASE_EN, "# Deutsch  Back"));
}

const ui_scr_def_t ui_tbc_phrase_screen = {
	.name = "tbc-phrase", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TITLE_PHRASE, "Phrase"), .hint = HINT_PICK,
	.count = phrase_count, .item = phrase_item, .select = phrase_select, .title = phrase_title, .key = phrase_key,
	.draw = phrase_draw,
};

// --- Looking it over ---

enum { CK_SEND, CK_PHRASE, CK_TYPE, CK_UNDO, CK_SUBJECT, CK_DISCARD, CK_COUNT };

static const tr_id_t check_rows[CK_COUNT] = { TRN(TBC_ROW_SEND, "Send"), TRN(TBC_ROW_ADD_PHRASE, "Add a phrase"),
	TRN(TBC_ROW_ADD_LINE, "Type a line"), TRN(TBC_ROW_UNDO_LINE, "Delete the last line"), TRN(TBC_ROW_SUBJECT, "Subject"),
	TRN(TBC_ROW_DISCARD, "Discard") };

static uint16_t check_count(void) { return CK_COUNT; }

static void check_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	str_copy(it->label, sizeof it->label, tr(check_rows[i < CK_COUNT ? i : 0u]));
}

// The subject: what was typed, else how the text starts
static void sb_subject(sbuf_t *b)
{
	size_t n = strcspn(ed.text, "\n");
	if (ed.subject[0] != '\0') {
		sb_str(b, ed.subject);
		return;
	}
	for (size_t i = 0; i < n && i < 30u; i++) {
		sb_chr(b, ed.text[i]);
	}
}

// The outbox's row of a mail, by its number that stays: -1 gone
static int draft_row(uint32_t id, tbc_draft_t *d)
{
	for (uint8_t i = 0; tbc_draft(i, d); i++) {
		if (d->id == id) {
			return i;
		}
	}
	return -1;
}

static tbc_draft_t draft_tmp;		// too big for the UI task's stack

static void drop_changed(void)
{
	int i = ed.from_draft != 0 ? draft_row(ed.from_draft, &draft_tmp) : -1;
	if (i >= 0) {
		tbc_draft_drop((uint8_t)i);
	}
	ed.from_draft = 0;
}

static void subject_typed(void)
{
	str_copy(ed.subject, sizeof ed.subject, ui_menus_packet_typed());
	ui_dirty();
}

static void check_send(void)
{
	char subject[TBC_SUBJECT_MAX + 1];
	sbuf_t b;
	tbc_view_t v;
	if (ed.text[0] == '\0') {
		ui_toast(TR(TBC_TOAST_NO_TEXT, "There is no text yet"));
		return;
	}
	sb_init(&b, subject, sizeof subject);
	sb_subject(&b);
	tbc_view(&v);
	if (v.drafts >= TBC_DRAFTS && ed.from_draft == 0) {
		ui_toast(TR(TBC_TOAST_OUTBOX_FULL, "The outbox is full"));
		return;
	}
	drop_changed();
	if (!tbc_draft_add(ed.to, subject, ed.text)) {
		ui_toast(TR(PACKET_TOAST_BAD_CALL, "Not a callsign"));
		return;
	}
	memset(&ed, 0, sizeof ed);
	ui_pop();
	if (ready(&v)) {
		tbc_sync();
		ui_toast(TR(TBC_TOAST_SENDING, "Sending"));
	} else {
		ui_toast(TR(TBC_TOAST_KEPT, "In the outbox until you connect"));
	}
}

static void check_select(uint16_t i, bool hold)
{
	(void)hold;
	char *last;
	switch (i) {
	case CK_SEND: check_send(); break;
	case CK_PHRASE: ui_push(SCR_TBC_PHRASE, 0); break;
	case CK_TYPE: type_line(); break;
	case CK_UNDO:
		last = strrchr(ed.text, '\n');
		*(last != NULL ? last : ed.text) = '\0';
		ui_dirty();
		break;
	case CK_SUBJECT: ui_menus_packet_text(TRN(TBC_ROW_SUBJECT, "Subject"), TBC_SUBJECT_MAX, UI_PACKET_TEXT_PART,
		subject_typed); break;
	default:
		drop_changed();
		memset(&ed, 0, sizeof ed);
		ui_pop();
		ui_toast(TR(TBC_TOAST_DISCARDED, "Discarded"));
		break;
	}
}

static const char *check_title(void) { return ed.to; }

static const char *check_body(void)
{
	sbuf_t b;
	const char *t = ui_page_text(&b);
	sb_subject(&b);
	sb_chr(&b, '\n');
	sb_str(&b, ed.text);
	return t;
}

static void check_draw(void)
{
	char t[TBC_SUBJECT_MAX + 1];
	sbuf_t b;
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	int y = top(NULL, TR(TBC_TITLE_CHECK, "Check mail")) + 2, w = gfx_width();
	const char *to = TR(TBC_LABEL_TO, "To"), *subject = TR(TBC_ROW_SUBJECT, "Subject");
	int x = gfx_text_width(F_SMALL, subject) + F_SMALL->w + 3;
	gfx_text(F_SMALL, 3, y, to, ui_col.dim);
	gfx_text(F_SMALL, x, y, ed.to, ui_col.priv);
	gfx_text(F_SMALL, 3, y + F_SMALL->h, subject, ui_col.dim);
	sb_init(&b, t, sizeof t);
	sb_subject(&b);
	text(F_SMALL, x, y + F_SMALL->h, w - x, t, ui_col.fg);
	y += 2 * F_SMALL->h + 1;
	gfx_hline(0, y, w, ui_col.line);
	y += 3;
	int h = F_SMALL->h + 2, rows = bottom() - CK_COUNT * h;
	// The text's end: what was added last. Its first lines go when there is no room
	const char *from = ed.text;
	while (y + wrapped(F_TINY, from, 3, 0, w - 6, -1, 0) * F_TINY->h > rows - 2 && strchr(from, '\n') != NULL) {
		from = strchr(from, '\n') + 1;
	}
	(void)wrapped(F_TINY, from, 3, y, w - 6, rows - 2, ui_col.fg);
	gfx_hline(0, rows - 2, w, ui_col.line);
	for (uint16_t i = 0; i < CK_COUNT; i++) {
		bool f = i == ui_frame()->focus;
		char k[2] = { (char)('1' + i), '\0' };
		if (f) {
			gfx_fill(0, rows + i * h, w, h, ui_col.focus);
		}
		gfx_text(F_SMALL, 3, rows + i * h + 1, k, f ? ui_col.focus_fg : ui_col.dim);
		text(F_SMALL, F_SMALL->w * 2, rows + i * h + 1, w - F_SMALL->w * 2, tr(check_rows[i]),
			f ? ui_col.focus_fg : ui_col.fg);
	}
	finish(tr(HINT_PICK));
}

const ui_scr_def_t ui_tbc_check_screen = {
	.name = "tbc-check", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TITLE_CHECK, "Check mail"), .hint = HINT_PICK,
	.count = check_count, .item = check_item, .select = check_select, .title = check_title, .body = check_body,
	.draw = check_draw,
};

// --- To whom ---

#define CALLS_MAX	9u
static char calls[CALLS_MAX][TBC_CALL_MAX + 1];
static uint8_t ncalls;

static void call_add(const char *call)
{
	char base[TBC_CALL_MAX + 1];
	aprs_view_t a;
	size_t n = strcspn(call, "-");
	(void)ui_svc_aprs_view(&a);
	if (n == 0 || n >= sizeof base || ncalls >= CALLS_MAX) {
		return;
	}
	memcpy(base, call, n);
	base[n] = '\0';
	if (strncmp(base, a.call, n) == 0 && (a.call[n] == '\0' || a.call[n] == '-')) {
		return;
	}
	for (uint8_t i = 0; i < ncalls; i++) {
		if (strcmp(calls[i], base) == 0) {
			return;
		}
	}
	memcpy(calls[ncalls++], base, sizeof base);
}

// Who wrote or was written to last, then who is in the chat, then who was heard
static void to_enter(void)
{
	static tbc_mail_t m;
	tbc_member_t w;
	aprs_station_t s;
	ncalls = 0;
	for (uint8_t i = 0; i < 12u; i++) {
		if (tbc_mail(TBC_BOX_IN, NULL, i, &m)) {
			call_add(m.from);
		}
		if (tbc_mail(TBC_BOX_SENT, NULL, i, &m)) {
			call_add(m.to);
		}
	}
	for (uint8_t i = 0; tbc_member(i, &w); i++) {
		call_add(w.call);
	}
	for (uint8_t i = 0; i < ui_svc_aprs_station_count(); i++) {
		if (ui_svc_aprs_station(i, &s)) {
			call_add(s.call);
		}
	}
}

static uint16_t to_count(void) { return (uint16_t)(ncalls + 1u); }

static void to_item(uint16_t i, ui_item_t *it)
{
	it->num = (char)(i < ncalls ? '1' + i : '0');
	str_copy(it->label, sizeof it->label, i < ncalls ? calls[i] : TR(PACKET_ROW_TYPE_CALL, "Type a callsign"));
}

static void to_typed(void)
{
	if (ui_menus_packet_typed()[0] != '\0') {
		ed_start(ui_menus_packet_typed(), "");
		ui_push(SCR_TBC_PHRASE, 0);
	}
}

static void to_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_pop();
	if (i >= ncalls) {
		ui_menus_packet_text(TRN(TBC_LABEL_TO, "To"), TBC_CALL_MAX, UI_PACKET_TEXT_CALL, to_typed);
		return;
	}
	ed_start(calls[i], "");
	ui_push(SCR_TBC_PHRASE, 0);
}

const ui_scr_def_t ui_tbc_to_screen = {
	.name = "tbc-to", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TITLE_WRITE_TO, "Write to"), .hint = HINT_PICK,
	.count = to_count, .item = to_item, .select = to_select, .enter = to_enter,
};

// ======================= Mail =======================

enum { TAB_IN, TAB_SENT, TAB_OUT, TABS };
static uint8_t mail_tab;
static const tr_id_t tab_names[TABS] = { TRN(TBC_TAB_INBOX, "Inbox"), TRN(TBC_TAB_SENT, "Sent"), TRN(TBC_TAB_OUTBOX, "Outbox") };

// The list a mail was opened from, for the next and the last one
static uint8_t list_box;		// tbc_box_t
static char list_rubric[TBC_CALL_MAX + 1];	// "": all
static uint32_t read_nr;

static const char *rubric(void)
{
	return list_rubric[0] != '\0' ? list_rubric : NULL;
}

static void mail_set_row(const tbc_mail_t *m, row_t *r)
{
	sbuf_t b;
	bool sent = list_box == TBC_BOX_SENT;
	str_copy(r->a, sizeof r->a, sent ? m->to : m->from);
	set_when(r->ar, sizeof r->ar, m->time);
	sb_init(&b, r->b, sizeof r->b);
	if (m->flags & TBC_MAIL_KEEP) {
		sb_str(&b, GLYPH_DOT " ");
	}
	sb_str(&b, m->subject);
	sb_init(&b, r->br, sizeof r->br);
	if (!(m->flags & TBC_MAIL_TEXT)) {
		sb_size(&b, m->size);
		r->flags |= ROW_GET;
	}
	if (!(m->flags & TBC_MAIL_READ) && !sent) {
		r->flags |= ROW_NEW;
	} else {
		r->flags |= ROW_DIM;
	}
}

static void mail_enter(void)
{
	mail_tab = TAB_IN;
}

static uint16_t mail_count(void)
{
	tbc_view_t v;
	if (mail_tab == TAB_OUT) {
		tbc_view(&v);
		return v.drafts;
	}
	return tbc_mail_count(mail_tab == TAB_IN ? TBC_BOX_IN : TBC_BOX_SENT, NULL);
}

static void mail_row(uint16_t i, row_t *r)
{
	static tbc_mail_t m;
	list_box = mail_tab == TAB_SENT ? TBC_BOX_SENT : TBC_BOX_IN;
	list_rubric[0] = '\0';
	if (mail_tab != TAB_OUT) {
		if (tbc_mail((tbc_box_t)list_box, NULL, (uint8_t)i, &m)) {
			mail_set_row(&m, r);
		}
		return;
	}
	if (!tbc_draft((uint8_t)i, &draft_tmp)) {
		return;
	}
	str_copy(r->a, sizeof r->a, draft_tmp.to);
	sbuf_t b;
	sb_init(&b, r->b, sizeof r->b);
	if (draft_tmp.state == TBC_DRAFT_FAILED) {
		r->flags |= ROW_BAD;
		sb_str(&b, TR(TBC_VALUE_REFUSED, "Refused: "));
		sb_str(&b, draft_tmp.why);
	} else {
		sb_str(&b, draft_tmp.subject);
	}
	str_copy(r->ar, sizeof r->ar, draft_tmp.state == TBC_DRAFT_SENDING ? TR(TBC_VALUE_SENDING, "sends") :
		draft_tmp.state == TBC_DRAFT_FAILED ? "" : TR(TBC_VALUE_WAITING, "waits"));
}

static void mail_item(uint16_t i, ui_item_t *it) { row_item(mail_row, i, it); }

static void read_open(uint32_t nr)
{
	read_nr = nr;
	ui_push(SCR_TBC_READ, 0);
}

static void mail_select(uint16_t i, bool hold)
{
	(void)hold;
	tbc_mail_t m;
	if (mail_tab != TAB_OUT) {
		if (tbc_mail((tbc_box_t)list_box, NULL, (uint8_t)i, &m)) {
			read_open(m.nr);
		}
		return;
	}
	if (!tbc_draft((uint8_t)i, &draft_tmp)) {
		return;
	}
	if (draft_tmp.state == TBC_DRAFT_SENDING) {
		ui_toast(TR(PACKET_TOAST_WAIT, "Wait: still sending"));
		return;
	}
	memset(&ed, 0, sizeof ed);
	memcpy(ed.to, draft_tmp.to, sizeof ed.to);
	memcpy(ed.subject, draft_tmp.subject, sizeof ed.subject);
	memcpy(ed.text, draft_tmp.text, sizeof ed.text);
	ed.from_draft = draft_tmp.id;
	for_chat = false;
	ui_push(SCR_TBC_CHECK, 0);
}

static void tab_step(int by)
{
	mail_tab = (uint8_t)((mail_tab + TABS + by) % TABS);
	ui_frame()->focus = ui_frame()->top = 0;
	ui_dirty();
}

static bool mail_key(const input_event_t *ev)
{
	tbc_mail_t m;
	if (is_key(ev, ACT_CONTEXT) || is_key(ev, ACT_NAV_RIGHT) || is_key(ev, ACT_NAV_LEFT)) {
		tab_step(ev->action == ACT_NAV_LEFT ? -1 : 1);
		return true;
	}
	if (is_key(ev, ACT_QUICK)) {
		if (mail_tab != TAB_OUT && tbc_mail((tbc_box_t)list_box, NULL, (uint8_t)ui_frame()->focus, &m)) {
			read_nr = m.nr;
			ui_push(SCR_TBC_MENU, 0);
		} else {
			ui_push(SCR_TBC_TO, 0);
		}
		return true;
	}
	return false;
}

static const char *mail_title(void) { return tr(tab_names[mail_tab]); }

static const char *mail_empty(void)
{
	return mail_tab == TAB_OUT ? TR(TBC_EMPTY_OUTBOX, "Nothing to send") : TR(TBC_EMPTY_MAIL, "No mail here yet");
}

static void mail_draw(void)
{
	tbc_view_t v;
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	int y = top(NULL, TR(TBC_TITLE_MAIL, "Mail")), w = gfx_width();
	tbc_view(&v);
	for (int i = 0; i < TABS; i++) {
		char t[20];
		sbuf_t b;
		int x0 = w * i / TABS, x1 = w * (i + 1) / TABS;
		sb_init(&b, t, sizeof t);
		sb_str(&b, tr(tab_names[i]));
		uint8_t n = i == TAB_IN ? v.unread : i == TAB_OUT ? v.drafts : 0u;
		if (n > 0) {
			sb_chr(&b, ' ');
			sb_u32(&b, n, 1);
		}
		int tw = gfx_text_width(F_TINY, t);
		tw = tw < x1 - x0 ? tw : x1 - x0;
		text(F_TINY, (x0 + x1 - tw) / 2, y + 2, x1 - x0, t, i == mail_tab ? ui_col.fg : ui_col.dim);
		gfx_fill(x0, y + F_TINY->h + 3, x1 - x0, i == mail_tab ? 2 : 1, i == mail_tab ? ui_col.warn : ui_col.line);
	}
	(void)rows_draw(mail_row, mail_count(), y + F_TINY->h + 5, mail_empty());
	finish(mail_tab == TAB_OUT ? TR(TBC_HINT_OUTBOX, "OK change  * new  Back") : TR(TBC_HINT_MAIL, "OK read  * menu  Back"));
}

const ui_scr_def_t ui_tbc_mail_screen = {
	.name = "tbc-mail", .flags = SF_LIST | SF_OWN_QUICK, .prefix = TRN(TBC_TITLE_MAIL, "Mail"),
	.hint = TRN(TBC_HINT_TABS, "OK read  # box  Back"), .empty = TRN(TBC_EMPTY_MAIL, "No mail here yet"),
	.count = mail_count, .item = mail_item, .select = mail_select, .key = mail_key, .title = mail_title, .draw = mail_draw,
	.enter = mail_enter,
};

// --- One mail ---

static uint16_t read_top, read_max;	// the first row shown, the last it can be
static uint8_t read_font;		// 0 small letters, 1 larger, 2 largest

static void read_enter(void)
{
	tbc_mail_t m;
	read_top = 0;
	if (!tbc_mail_nr(read_nr, &m)) {
		return;
	}
	if (!(m.flags & TBC_MAIL_TEXT)) {
		tbc_mail_fetch(read_nr);
	} else if (!(m.flags & TBC_MAIL_READ)) {
		tbc_mail_mark(read_nr, true);
	}
}

static int read_index(void)
{
	tbc_mail_t m;
	for (uint8_t i = 0; tbc_mail((tbc_box_t)list_box, rubric(), i, &m); i++) {
		if (m.nr == read_nr) {
			return i;
		}
	}
	return -1;
}

static void read_step(int by)
{
	tbc_mail_t m;
	int i = read_index() + by;
	if (i < 0 || !tbc_mail((tbc_box_t)list_box, rubric(), (uint8_t)i, &m)) {
		ui_toast(TR(TBC_TOAST_LAST_MAIL, "That was the last one"));
		return;
	}
	read_nr = m.nr;
	read_enter();
	ui_dirty();
}

static void read_reply(void)
{
	tbc_mail_t m;
	if (tbc_mail_nr(read_nr, &m)) {
		ed_start(list_box == TBC_BOX_SENT ? m.to : m.from, m.subject);
		ui_push(SCR_TBC_PHRASE, 0);
	}
}

static size_t read_text(uint32_t at, char *out, size_t max)
{
	return tbc_mail_text(read_nr, at, out, max);
}

static void read_draw(void)
{
	tbc_mail_t m;
	tbc_view_t v;
	char t[68];
	sbuf_t b;
	int w = gfx_width(), end = bottom();
	const font_t *f = read_font == 0 || !big() ? F_TINY : read_font == 1u ? F_SMALL : ui_layout.medium;
	uint8_t n = tbc_mail_count((tbc_box_t)list_box, rubric());
	sb_init(&b, t, sizeof t);
	sb_u32(&b, (uint32_t)(read_index() + 1), 1);
	sb_chr(&b, '/');
	sb_u32(&b, n, 1);
	int y = top(list_box == TBC_BOX_BULLETINS ? TR(TBC_TILE_BULLETINS, "Bulletins") : TR(TBC_TITLE_MAIL, "Mail"), t) + 1;
	if (!tbc_mail_nr(read_nr, &m)) {
		finish(TR(HINT_BACK, "Back"));
		return;
	}
	const font_t *h = big() ? F_SMALL : F_TINY;
	sb_init(&b, t, sizeof t);
	if (m.time != 0) {
		sb_day(&b, m.time, false);
		sb_chr(&b, ' ');
		sb_u32(&b, m.time / 3600u % 24u, 2);
		sb_chr(&b, ':');
		sb_u32(&b, m.time / 60u % 60u, 2);
		sb_str(&b, "z");
	}
	gfx_text(h, 3, y, list_box == TBC_BOX_SENT ? m.to : m.from, gfx_bpp() > 1 ? ui_col.priv : ui_col.fg);
	text_right(F_TINY, w - 3, y + h->h - F_TINY->h, t, dim());
	text(h, 3, y + h->h, w - 3, m.subject, ui_col.fg);
	y += 2 * h->h + 2;
	gfx_hline(0, y - 1, w, big() ? ui_col.line : ui_col.fg);
	y += 1;
	tbc_view(&v);
	read_max = 0;
	if (!(m.flags & TBC_MAIL_TEXT)) {
		sb_init(&b, t, sizeof t);
		sb_str(&b, ready(&v) ? TR(TBC_BODY_FETCHING, "Fetching the text: ") :
			TR(TBC_BODY_TEXT_AT_BOX, "The text is still at the mailbox: "));
		sb_size(&b, m.size);
		(void)wrapped(F_TINY, t, 3, y, w - 6, end, dim());
		finish(TR(HINT_BACK, "Back"));
		return;
	}
	// The text is read row by row: a long one has no copy here
	static text_rows_t from;	// static: too large for the UI task's stack
	static text_row_t row;
	int rows = (end - y) / f->h;
	uint16_t total = 0;
	text_rows_start(&from, read_text, 0, (w - 6) / f->w);
	for (; text_rows_next(&from, &row); total++) {
		if (total >= read_top && total < read_top + rows) {
			ui_draw_text_row(f, 3, y + (total - read_top) * f->h, &row, ui_col.fg);
		}
	}
	if (m.flags & TBC_MAIL_CUT) {
		if (total >= read_top && total < read_top + rows) {
			gfx_text(f, 3, y + (total - read_top) * f->h, GLYPH_ELLIPSIS, dim());
		}
		total++;
	}
	read_max = (uint16_t)(total > rows ? total - rows : 0);
	if (read_top > read_max) {
		read_top = read_max;
		ui_dirty();
	}
	if (read_top > 0) {
		gfx_fill(w - 3, y, 3, 2, dim());
	}
	if (read_top < read_max) {
		gfx_fill(w - 3, y + rows * f->h - 2, 3, 2, dim());
	}
	finish(TR(TBC_HINT_READ, "OK reply  * menu  Back"));
}

static bool read_key(const input_event_t *ev)
{
	int dir = ev->action == ACT_NAV_UP ? -1 : ev->action == ACT_NAV_DOWN ? 1 :
		ev->action == ACT_ENC_STEP ? (ev->value > 0 ? 1 : -1) : 0;
	if (dir != 0 && (ev->gesture != GESTURE_UP || ev->action == ACT_ENC_STEP)) {
		int to = read_top + dir * (ev->action == ACT_ENC_STEP ? 1 : 3);
		read_top = (uint16_t)(to < 0 ? 0 : to > read_max ? read_max : to);
		ui_dirty();
		return true;
	}
	if (is_key(ev, ACT_NAV_LEFT) || is_key(ev, ACT_NAV_RIGHT)) {
		read_step(ev->action == ACT_NAV_LEFT ? -1 : 1);
		return true;
	}
	if (is_key(ev, ACT_SELECT)) {
		if (ui_has_action(ACT_QUICK)) {
			read_reply();
		} else {
			ui_push(SCR_TBC_MENU, 0);	// few keys: everything is in the menu
		}
		return true;
	}
	if (is_key(ev, ACT_QUICK) || is_key(ev, ACT_CONTEXT)) {
		ui_push(SCR_TBC_MENU, 0);
		return true;
	}
	return false;
}

const ui_scr_def_t ui_tbc_read_screen = {
	.name = "tbc-read", .flags = SF_OWN_QUICK, .draw = read_draw, .key = read_key, .enter = read_enter,
};

// --- Its menu ---

enum { MM_REPLY, MM_WRITE, MM_DELETE, MM_PREV, MM_FONT, MM_NEXT, MM_UNREAD, MM_KEEP, MM_CALL };

static const tile_t mail_tiles[9] = {
	{ TRN(TBC_TILE_REPLY, "Reply"), IC_REPLY, NULL }, { TRN(TBC_TILE_WRITE, "Write"), IC_PEN, NULL },
	{ TRN(TBC_TILE_DELETE, "Delete"), IC_BIN, NULL }, { TRN(TBC_TILE_PREVIOUS, "Previous"), IC_UP, NULL },
	{ TRN(TBC_TILE_FONT, "Letters"), IC_FONT, NULL }, { TRN(TBC_TILE_NEXT, "Next"), IC_DOWN, NULL },
	{ TRN(TBC_TILE_UNREAD, "Unread"), IC_UNREAD, NULL }, { TRN(TBC_TILE_KEEP, "Mark"), IC_KEEP, NULL },
	{ TRN(TBC_TILE_CALL, "Call"), IC_PLUG, NULL },
};

static uint16_t nine(void) { return 9; }
static void mm_item(uint16_t i, ui_item_t *it) { tile_item(mail_tiles, i, it); }

static void mm_select(uint16_t i, bool hold)
{
	(void)hold;
	tbc_mail_t m;
	if (!tbc_mail_nr(read_nr, &m)) {
		ui_pop();
		return;
	}
	ui_pop();
	bool reading = ui_frame()->scr == SCR_TBC_READ;
	switch (i) {
	case MM_REPLY: read_reply(); break;
	case MM_WRITE: ui_push(SCR_TBC_TO, 0); break;
	case MM_DELETE:
		tbc_mail_kill(read_nr);
		if (reading) {
			ui_pop();
		}
		ui_toast(TR(TBC_TOAST_DELETED, "Deleted"));
		break;
	case MM_PREV:
	case MM_NEXT:
		if (!reading) {
			ui_push(SCR_TBC_READ, 0);
		}
		read_step(i == MM_PREV ? -1 : 1);
		break;
	case MM_FONT:
		read_font = (uint8_t)((read_font + 1u) % 3u);
		if (!reading) {
			ui_push(SCR_TBC_READ, 0);
		}
		break;
	case MM_UNREAD:
		tbc_mail_mark(read_nr, false);
		if (reading) {
			ui_pop();
		}
		break;
	case MM_KEEP: tbc_mail_keep(read_nr, !(m.flags & TBC_MAIL_KEEP)); break;
	default: ui_packet_dial(list_box == TBC_BOX_SENT ? m.to : m.from); break;
	}
	ui_dirty();
}

static const char *mm_title(void)
{
	static tbc_mail_t m;
	return tbc_mail_nr(read_nr, &m) ? (list_box == TBC_BOX_SENT ? m.to : m.from) : NULL;
}

static void mm_draw(void)
{
	if (big()) {
		tiles_draw(mail_tiles, top(TR(TBC_TITLE_MAIL, "Mail"), mm_title()), tr(HINT_PICK));
	} else {
		ui_draw_this_list();
	}
}

const ui_scr_def_t ui_tbc_menu_screen = {
	.name = "tbc-mail-menu", .flags = SF_LIST | SF_NUMBERED | SF_OWN_QUICK, .prefix = TRN(TBC_TITLE_MAIL, "Mail"),
	.hint = HINT_PICK, .count = nine, .item = mm_item, .select = mm_select, .title = mm_title, .key = menu_key, .draw = mm_draw,
};

// ======================= Bulletins =======================

static void rubrics_enter(void)
{
	tbc_ask_rubrics();
}

static uint16_t rubrics_count(void)
{
	tbc_view_t v;
	tbc_view(&v);
	return v.rubrics;
}

static void rubrics_row(uint16_t i, row_t *r)
{
	tbc_rubric_t k;
	if (!tbc_rubric((uint8_t)i, &k)) {
		return;
	}
	r->num = (char)(i < 9u ? '1' + i : i == 9u ? '0' : '\0');
	str_copy(r->a, sizeof r->a, k.name);
	num(r->ar, sizeof r->ar, k.count);
	sbuf_t b;
	sb_init(&b, r->b, sizeof r->b);
	uint8_t here = tbc_mail_count(TBC_BOX_BULLETINS, k.name);
	if (here > 0) {
		sb_u32(&b, here, 1);
		sb_str(&b, TR(TBC_VALUE_ON_RADIO, " on the radio"));
	}
}

static void rubrics_item(uint16_t i, ui_item_t *it) { row_item(rubrics_row, i, it); }

static void rubrics_select(uint16_t i, bool hold)
{
	(void)hold;
	tbc_rubric_t k;
	if (tbc_rubric((uint8_t)i, &k)) {
		memcpy(list_rubric, k.name, sizeof list_rubric);
		list_box = TBC_BOX_BULLETINS;
		tbc_ask_bulletins((uint8_t)i);
		ui_push(SCR_TBC_BULLETINS, 0);
	}
}

static const char *fetch_empty(tr_id_t none)
{
	tbc_view_t v;
	tbc_view(&v);
	return !ready(&v) ? TR(PACKET_STATE_NOT_CONNECTED, "Not connected") : v.busy ? TR(TBC_EMPTY_ASKING, "Asking the mailbox...") :
		tr(none);
}

static void rubrics_draw(void)
{
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	(void)rows_draw(rubrics_row, rubrics_count(), top(NULL, TR(TBC_TILE_BULLETINS, "Bulletins")) + 1,
		fetch_empty(TRN(TBC_EMPTY_BULLETINS, "No bulletins")));
	finish(tr(HINT_PICK));
}

const ui_scr_def_t ui_tbc_rubrics_screen = {
	.name = "tbc-rubrics", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TILE_BULLETINS, "Bulletins"), .hint = HINT_PICK,
	.empty = TRN(TBC_EMPTY_BULLETINS, "No bulletins"), .count = rubrics_count, .item = rubrics_item, .select = rubrics_select,
	.enter = rubrics_enter, .draw = rubrics_draw,
};

static uint16_t bulletins_count(void) { return tbc_mail_count(TBC_BOX_BULLETINS, rubric()); }

static void bulletins_row(uint16_t i, row_t *r)
{
	static tbc_mail_t m;
	if (tbc_mail(TBC_BOX_BULLETINS, rubric(), (uint8_t)i, &m)) {
		mail_set_row(&m, r);
	}
}

static void bulletins_item(uint16_t i, ui_item_t *it) { row_item(bulletins_row, i, it); }

static void bulletins_select(uint16_t i, bool hold)
{
	(void)hold;
	tbc_mail_t m;
	if (tbc_mail(TBC_BOX_BULLETINS, rubric(), (uint8_t)i, &m)) {
		read_open(m.nr);
	}
}

static const char *bulletins_title(void) { return list_rubric; }

static void bulletins_draw(void)
{
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	(void)rows_draw(bulletins_row, bulletins_count(), top(TR(TBC_TILE_BULLETINS, "Bulletins"), list_rubric) + 1,
		fetch_empty(TRN(TBC_EMPTY_BULLETINS, "No bulletins")));
	finish(TR(HINT_OK_CHOOSE_BACK, "OK choose  Back"));
}

const ui_scr_def_t ui_tbc_bulletins_screen = {
	.name = "tbc-bulletins", .flags = SF_LIST, .prefix = TRN(TBC_TILE_BULLETINS, "Bulletins"),
	.hint = TRN(HINT_OK_CHOOSE_BACK, "OK choose  Back"), .empty = TRN(TBC_EMPTY_BULLETINS, "No bulletins"),
	.count = bulletins_count, .item = bulletins_item, .select = bulletins_select, .title = bulletins_title,
	.draw = bulletins_draw,
};

// ======================= Stations =======================

// Who is in the chat board, as well as the mailbox hears them, then who the radio heard itself
static uint16_t stations_count(void)
{
	tbc_view_t v;
	tbc_view(&v);
	return (uint16_t)(v.members + ui_svc_aprs_station_count());
}

static void stations_row(uint16_t i, row_t *r)
{
	tbc_view_t v;
	tbc_member_t m;
	aprs_station_t s;
	tbc_board_t k;
	sbuf_t b;
	tbc_view(&v);
	r->num = (char)(i < 9u ? '1' + i : i == 9u ? '0' : '\0');
	sb_init(&b, r->b, sizeof r->b);
	if (i < v.members) {
		if (!tbc_member((uint8_t)i, &m)) {
			return;
		}
		str_copy(r->a, sizeof r->a, m.call);
		r->bars = m.bars <= 5u ? m.bars : NO_BARS;
		sb_str(&b, TR(TBC_VALUE_IN_BOARD, "In "));
		for (uint8_t n = 0; tbc_board(n, &k); n++) {
			if (k.n == v.board) {
				sb_str(&b, k.name);
			}
		}
		return;
	}
	if (!ui_svc_aprs_station((uint8_t)(i - v.members), &s)) {
		return;
	}
	str_copy(r->a, sizeof r->a, s.call);
	uint32_t sec = (ui_st.now_ms - s.heard_ms) / 1000u;
	sb_str(&b, TR(TBC_VALUE_HEARD, "Heard "));
	sb_str(&b, s.text);
	sb_init(&b, r->ar, sizeof r->ar);
	sb_u32(&b, sec < 60u ? sec : sec < 3600u ? sec / 60u : sec / 3600u, 1);
	sb_chr(&b, sec < 60u ? 's' : sec < 3600u ? 'm' : 'h');
	uint32_t far;
	uint16_t deg;
	if (s.has_pos && ui_svc_aprs_range(&s, &far, &deg)) {
		sb_init(&b, r->br, sizeof r->br);
		sb_range(&b, far, deg);
	}
}

static void stations_item(uint16_t i, ui_item_t *it) { row_item(stations_row, i, it); }

static void stations_select(uint16_t i, bool hold)
{
	(void)hold;
	static row_t r;
	char call[TBC_CALL_MAX + 1];
	row_get(stations_row, i, &r);
	size_t n = strcspn(r.a, "-");
	if (n > 0 && n < sizeof call) {
		memcpy(call, r.a, n);
		call[n] = '\0';
		ed_start(call, "");
		ui_push(SCR_TBC_PHRASE, 0);
	}
}

static void stations_draw(void)
{
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	(void)rows_draw(stations_row, stations_count(), top(NULL, TR(TBC_TILE_STATIONS, "Stations")) + 1,
		TR(APRS_EMPTY_NOTHING_HEARD, "Nothing heard yet"));
	finish(TR(TBC_HINT_STATIONS, "OK write a mail  Back"));
}

const ui_scr_def_t ui_tbc_stations_screen = {
	.name = "tbc-stations", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TILE_STATIONS, "Stations"),
	.hint = TRN(TBC_HINT_STATIONS, "OK write a mail  Back"), .empty = TRN(APRS_EMPTY_NOTHING_HEARD, "Nothing heard yet"),
	.count = stations_count, .item = stations_item, .select = stations_select, .draw = stations_draw,
};

// ======================= Chat =======================

static void boards_enter(void)
{
	tbc_ask_boards();
}

static uint16_t boards_count(void)
{
	tbc_view_t v;
	tbc_view(&v);
	return v.boards;
}

static void boards_row(uint16_t i, row_t *r)
{
	tbc_board_t k;
	tbc_view_t v;
	sbuf_t b;
	if (!tbc_board((uint8_t)i, &k)) {
		return;
	}
	tbc_view(&v);
	r->num = (char)(i < 9u ? '1' + i : '\0');
	str_copy(r->a, sizeof r->a, k.name);
	str_copy(r->b, sizeof r->b, k.about);
	if (k.n == v.board && v.chat_new > 0) {
		num(r->ar, sizeof r->ar, v.chat_new);
		r->flags |= ROW_BADGE;
	}
	sb_init(&b, r->br, sizeof r->br);
	sb_u32(&b, k.users, 1);
	sb_str(&b, TR(TBC_VALUE_HERE, " here"));
}

static void boards_item(uint16_t i, ui_item_t *it) { row_item(boards_row, i, it); }

static uint16_t chat_up;		// bubbles scrolled back

static void boards_select(uint16_t i, bool hold)
{
	(void)hold;
	tbc_board_t k;
	tbc_view_t v;
	tbc_view(&v);
	if (need_box() && tbc_board((uint8_t)i, &k)) {
		if (k.n != v.board) {
			tbc_join(k.n);
		}
		ui_pop();
		ui_push(SCR_TBC_CHAT, 0);
	}
}

static void boards_draw(void)
{
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	(void)rows_draw(boards_row, boards_count(), top(NULL, TR(TBC_TITLE_BOARDS, "Chat boards")) + 1,
		fetch_empty(TRN(TBC_EMPTY_BOARDS, "No chat boards")));
	finish(TR(TBC_HINT_BOARDS, "OK enter  Back"));
}

const ui_scr_def_t ui_tbc_boards_screen = {
	.name = "tbc-boards", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TITLE_BOARDS, "Chat boards"),
	.hint = TRN(TBC_HINT_BOARDS, "OK enter  Back"), .empty = TRN(TBC_EMPTY_BOARDS, "No chat boards"),
	.count = boards_count, .item = boards_item, .select = boards_select, .enter = boards_enter, .draw = boards_draw,
};

// The name of the board we are in, "" none
static const char *board_name(const tbc_view_t *v)
{
	static tbc_board_t k;
	for (uint8_t i = 0; tbc_board(i, &k); i++) {
		if (k.n == v->board) {
			return k.name;
		}
	}
	return "";
}

// One line of the chat with its lower edge at y; returns its height
static int bubble(const tbc_line_t *l, int y)
{
	const font_t *f = big() ? F_SMALL : F_TINY;
	bool color = gfx_bpp() > 1;
	int w = gfx_width(), pad = big() ? 5 : 1;
	if (l->kind == TBC_LINE_SYSTEM) {
		int n = gfx_text_width(F_TINY, l->text);
		n = n < w - 4 ? n : w - 4;
		text(F_TINY, (w - n) / 2, y - F_TINY->h, w - 4, l->text, dim());
		return F_TINY->h + 1;
	}
	char head[32];
	sbuf_t b;
	sb_init(&b, head, sizeof head);
	if (l->reactions > 0) {
		sb_str(&b, l->reaction);
		if (l->reactions > 1u) {
			sb_u32(&b, l->reactions, 1);
		}
		sb_chr(&b, ' ');
	}
	sb_when(&b, l->time);
	int room = w - 2 * pad - (big() ? 14 : 2);
	int rows = wrapped(f, l->text, 0, 0, room, -1, 0);
	int tw = rows > 1 ? room : gfx_text_width(f, l->text);
	int hw = gfx_text_width(F_TINY, l->who) + gfx_text_width(F_TINY, head) + 2 * F_TINY->w + (l->mine ? 14 : 0);
	tw = tw > hw ? tw : hw;
	tw = tw < room ? tw : room;
	int bw = tw + 2 * pad, h = F_TINY->h + rows * f->h + (big() ? 3 : 1);
	int x = l->mine ? w - bw - 1 : 1;
	y -= h;
	color_t bg = l->mine ? ui_col.focus : l->mention ? ui_col.warn : ui_col.line;
	color_t fg = !color ? ui_col.fg : l->mine ? ui_col.focus_fg : l->mention ? ui_col.pill_dark_fg : ui_col.fg;
	if (big()) {
		gfx_round_fill(x, y, bw, h, bg);
	} else if (color) {
		fg = l->mine ? ui_col.focus : l->mention ? ui_col.warn : ui_col.fg;
	}
	gfx_text(F_TINY, x + pad, y + 1, l->who, color && !l->mine && !l->mention ? ui_col.priv : fg);
	int hx = x + bw - pad - (l->mine ? 13 : 0);
	text_right(F_TINY, hx, y + 1, head, color && !l->mine && !l->mention ? ui_col.dim : fg);
	if (l->mine && !l->waiting) {
		if (big()) {
			check(hx + 2, y + 3, fg);
		} else {
			gfx_text(F_TINY, hx + 3, y + 1, "+", fg);
		}
	}
	(void)wrapped(f, l->text, x + pad, y + F_TINY->h + 1, room, gfx_height(), fg);
	return h + (big() ? 4 : 1);
}

static uint16_t chat_max;

static void chat_draw(void)
{
	static tbc_line_t l;
	tbc_view_t v;
	char t[32];
	sbuf_t b;
	tbc_view(&v);
	sb_init(&b, t, sizeof t);
	sb_u32(&b, v.members, 1);
	sb_str(&b, TR(TBC_VALUE_HERE, " here"));
	const char *name = board_name(&v);
	int y = top(name[0] != '\0' ? name : TR(TBC_TILE_CHAT, "Chat"), v.board != 0 ? t : NULL) + 1;
	int end = bottom(), w = gfx_width();
	if (v.board == 0) {
		text(F_TINY, 3, y + 2, w - 3, v.joining ? TR(TBC_BODY_JOINING, "Entering the board...") :
			fetch_empty(TRN(TBC_BODY_NO_BOARD, "Not in a board")), dim());
		finish(TR(HINT_BACK, "Back"));
		return;
	}
	if (big()) {		// where a line is typed
		int h = F_SMALL->h + 5;
		end -= h;
		gfx_rect(0, end, w, h - 1, ui_col.priv);
		text(F_SMALL, 5, end + 2, w - 10, chat_ref != TBC_NO_SEQ ? TR(TBC_BODY_ANSWER, "OK: your answer") :
			TR(TBC_BODY_WRITE, "OK: write a line"), ui_col.dim);
		end -= 2;
	}
	chat_max = v.lines > 0 ? (uint16_t)(v.lines - 1u) : 0u;
	if (chat_up > chat_max) {
		chat_up = chat_max;
	}
	if (chat_up == 0) {
		tbc_chat_seen();
	}
	gfx_clip(0, y, w, end - y);
	int at = end;
	for (uint8_t i = (uint8_t)chat_up; at > y && tbc_line(i, &l); i++) {
		at -= bubble(&l, at);
	}
	gfx_clip_off();
	if (v.lines == 0) {
		text(F_TINY, 3, y + 2, w - 3, TR(TBC_EMPTY_CHAT, "Nothing said yet"), dim());
	}
	if (chat_up > 0) {
		gfx_fill(w - 3, end - 2, 3, 2, dim());
	}
	finish(TR(TBC_HINT_CHAT, "OK write  * menu  Back"));
}

enum { CM_73, CM_TNX, CM_SMILE, CM_PHRASE, CM_REACT, CM_QUOTE, CM_WHO, CM_HISTORY, CM_LEAVE };
static void cm_run(uint16_t i);

static bool chat_key(const input_event_t *ev)
{
	tbc_view_t v;
	bool press = ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG;
	int dir = ev->action == ACT_NAV_UP ? 1 : ev->action == ACT_NAV_DOWN ? -1 :
		ev->action == ACT_ENC_STEP ? (ev->value > 0 ? -1 : 1) : 0;
	if (dir != 0 && (ev->gesture != GESTURE_UP || ev->action == ACT_ENC_STEP)) {
		int to = chat_up + dir;
		chat_up = (uint16_t)(to < 0 ? 0 : to > chat_max ? chat_max : to);
		ui_dirty();
		return true;
	}
	tbc_view(&v);
	if (is_key(ev, ACT_BACK) || !press) {
		return false;
	}
	if (v.board == 0) {
		ui_toast(TR(TBC_BODY_NO_BOARD, "Not in a board"));
		return true;
	}
	if (ev->action >= ACT_DIGIT_1 && ev->action <= ACT_DIGIT_9) {	// the menu's digits without the menu
		cm_run((uint16_t)(ev->action - ACT_DIGIT_1));
		return true;
	}
	if (ev->action == ACT_SELECT && ui_has_action(ACT_QUICK)) {
		for_chat = true;
		type_line();
		return true;
	}
	if (ev->action == ACT_SELECT || ev->action == ACT_QUICK || ev->action == ACT_CONTEXT) {
		ui_push(SCR_TBC_CHATMENU, 0);
		return true;
	}
	return false;
}

static void chat_enter(void)
{
	chat_up = 0;
	chat_ref = TBC_NO_SEQ;
}

const ui_scr_def_t ui_tbc_chat_screen = {
	.name = "tbc-chat", .flags = SF_OWN_QUICK, .draw = chat_draw, .key = chat_key, .enter = chat_enter,
};

static const tile_t chat_tiles[9] = {
	{ TR_NONE, IC_TEXT, "73" }, { TR_NONE, IC_TEXT, "TNX" }, { TR_NONE, IC_TEXT, ":-)" },
	{ TRN(TBC_TITLE_PHRASE, "Phrase"), IC_PHRASE, NULL }, { TRN(TBC_TILE_REACT, "React"), IC_SMILE, NULL },
	{ TRN(TBC_TILE_ANSWER, "Answer"), IC_QUOTE, NULL }, { TRN(TBC_TILE_WHO, "Who"), IC_WHO, NULL },
	{ TRN(TBC_TILE_HISTORY, "History"), IC_CLOCK, NULL }, { TRN(TBC_TILE_LEAVE, "Leave"), IC_LEAVE, NULL },
};

static bool pick_react;			// the line picked gets a reaction, else an answer

// The chat is on top when this runs
static void cm_run(uint16_t i)
{
	for_chat = true;
	switch (i) {
	case CM_73: case CM_TNX: case CM_SMILE: line_done(chat_tiles[i].word); break;
	case CM_PHRASE: ui_push(SCR_TBC_PHRASE, 0); break;
	case CM_REACT:
	case CM_QUOTE:
		pick_react = i == CM_REACT;
		ui_push(SCR_TBC_LINES, 0);
		break;
	case CM_WHO: ui_push(SCR_TBC_STATIONS, 0); break;
	case CM_HISTORY: tbc_history(8); ui_toast(TR(TBC_TOAST_HISTORY, "Asking for earlier lines")); break;
	case CM_LEAVE: tbc_leave(); ui_pop(); break;
	default: break;
	}
	ui_dirty();
}

static void cm_item(uint16_t i, ui_item_t *it) { tile_item(chat_tiles, i, it); }

static void cm_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_pop();
	cm_run(i);
}

static void cm_draw(void)
{
	tbc_view_t v;
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	tbc_view(&v);
	tiles_draw(chat_tiles, top(NULL, board_name(&v)), tr(HINT_PICK));
}

const ui_scr_def_t ui_tbc_chatmenu_screen = {
	.name = "tbc-chat-menu", .flags = SF_LIST | SF_NUMBERED | SF_OWN_QUICK, .prefix = TRN(TBC_TILE_CHAT, "Chat"),
	.hint = HINT_PICK, .count = nine, .item = cm_item, .select = cm_select, .key = menu_key, .draw = cm_draw,
};

// --- The line a reaction or an answer is for ---

// Row i: the others' lines, the newest first
static bool lines_at(uint16_t i, tbc_line_t *l)
{
	for (uint8_t k = 0; tbc_line(k, l); k++) {
		if (l->kind == TBC_LINE_SAID && !l->mine && l->seq != TBC_NO_SEQ && i-- == 0) {
			return true;
		}
	}
	return false;
}

static uint16_t lines_count(void)
{
	static tbc_line_t l;
	uint16_t n = 0;
	while (n < 9u && lines_at(n, &l)) {
		n++;
	}
	return n;
}

static void lines_row(uint16_t i, row_t *r)
{
	static tbc_line_t l;
	if (lines_at(i, &l)) {
		r->num = (char)('1' + i);
		str_copy(r->a, sizeof r->a, l.who);
		str_copy(r->b, sizeof r->b, l.text);
		set_when(r->ar, sizeof r->ar, l.time);
	}
}

static void lines_item(uint16_t i, ui_item_t *it) { row_item(lines_row, i, it); }

static uint16_t react_seq;

static void lines_select(uint16_t i, bool hold)
{
	(void)hold;
	static tbc_line_t l;
	if (!lines_at(i, &l)) {
		return;
	}
	ui_pop();
	if (pick_react) {
		react_seq = l.seq;
		ui_push(SCR_TBC_REACT, 0);
	} else {
		chat_ref = l.seq;
		for_chat = true;
		ui_push(SCR_TBC_PHRASE, 0);
	}
}

static void lines_draw(void)
{
	if (!big()) {
		ui_draw_this_list();
		return;
	}
	(void)rows_draw(lines_row, lines_count(), top(NULL, TR(TBC_TITLE_TO_LINE, "To which line?")) + 1,
		TR(TBC_EMPTY_CHAT, "Nothing said yet"));
	finish(tr(HINT_PICK));
}

const ui_scr_def_t ui_tbc_lines_screen = {
	.name = "tbc-lines", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TITLE_TO_LINE, "To which line?"), .hint = HINT_PICK,
	.empty = TRN(TBC_EMPTY_CHAT, "Nothing said yet"), .count = lines_count, .item = lines_item, .select = lines_select,
	.draw = lines_draw,
};

// The codes the clients show as pictures
static const char *const reactions[] = { ":+1", ":-)", "<3", ":-D", ":-O", ":-(", ":-1" };
#define REACTIONS	((uint16_t)(sizeof reactions / sizeof reactions[0]))

static uint16_t react_count(void) { return REACTIONS; }

static void react_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t names[REACTIONS] = { TRN(TBC_REACT_GOOD, "Thumb up"), TRN(TBC_REACT_SMILE, "Smile"),
		TRN(TBC_REACT_HEART, "Heart"), TRN(TBC_REACT_LAUGH, "Laugh"), TRN(TBC_REACT_WOW, "Wow"), TRN(TBC_REACT_SAD, "Sad"),
		TRN(TBC_REACT_BAD, "Thumb down") };
	if (i < REACTIONS) {
		item_num_set(it, (uint16_t)(i + 1u));
		str_copy(it->label, sizeof it->label, tr(names[i]));
		str_copy(it->value, sizeof it->value, reactions[i]);
	}
}

static void react_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_pop();
	if (i < REACTIONS && !tbc_react(react_seq, reactions[i])) {
		ui_toast(TR(PACKET_TOAST_WAIT, "Wait: still sending"));
	}
}

const ui_scr_def_t ui_tbc_react_screen = {
	.name = "tbc-react", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TBC_TILE_REACT, "React"), .hint = HINT_PICK,
	.count = react_count, .item = react_item, .select = react_select,
};

// ======================= Every tick =======================

uint8_t ui_tbc_unread(void)
{
	static tbc_view_t v;
	tbc_view(&v);
	return v.unread;
}

void ui_tbc_tick(void)
{
	static uint32_t seen, mails;
	static uint8_t mentions, state;
	static tbc_view_t v;
	static tbc_mail_t m;
	tbc_view(&v);
	if (v.serial == seen) {
		return;
	}
	seen = v.serial;
	uint8_t scr = ui_frame()->scr;
	if (scr >= SCR_TBC && scr <= SCR_TBC_LAST) {
		ui_dirty();
	}
	if (scr == SCR_TBC_READ && tbc_mail_nr(read_nr, &m) && (m.flags & (TBC_MAIL_TEXT | TBC_MAIL_READ)) == TBC_MAIL_TEXT) {
		tbc_mail_mark(read_nr, true);		// its text came in while the page waited for it
	}
	if (v.state != state) {
		state = v.state;
		if (v.state == TBC_OTHER && scr == SCR_TBC_SYNC) {	// a node, another mailbox, a station
			ui_pop();
			ui_push(SCR_PACKET_TERM, 0);
		} else if (v.state == TBC_WAITING && scr != SCR_TBC_SYNC) {
			ui_toast(TR(TBC_TOAST_KEY_NEW, "The mailbox doesn't know this radio's key yet"));
		}
	}
	if (v.new_mail != mails) {
		mails = v.new_mail;
		if (scr != SCR_TBC_SYNC) {
			ui_toast(TR(TBC_TOAST_NEW_MAIL, "New mail"));
		}
		if (ui_st.message_tone) {
			ui_svc_beep(UI_BEEP_MESSAGE);
		}
	}
	if (v.mentions != mentions) {
		mentions = v.mentions;
		if (scr != SCR_TBC_CHAT) {
			ui_toast(TR(TBC_TOAST_MENTIONED, "Somebody in the chat means you"));
		}
		if (ui_st.message_tone) {
			ui_svc_beep(UI_BEEP_MESSAGE);
		}
	}
}
#endif
