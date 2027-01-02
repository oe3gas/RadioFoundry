// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Packet radio without a computer (docs/spec/aprs.md 9.3, CONFIG_PACKET_TERM): the overview, the stations to connect to,
// the terminal with its menu of commands on *, and the monitor. A command is a row of a table: what a mailbox is asked
// most is picked, not typed, and a number in a command is picked from the list the mailbox just sent. Another protocol
// over the same connection brings a table of its own.
#include "config.h"
#if CONFIG_PACKET_TERM
#include <string.h>
#include "ui_nav.h"
#include "ui_svc_aprs.h"
#include "ui_svc_packet.h"
#include "fmt.h"
#include "i18n.h"

static bool connected(const packet_view_t *v)
{
	return v->state == AX25_LINK_UP || v->state == AX25_LINK_RECOVERING;
}

static uint8_t unseen;	// what ui_packet_unseen counts
static void term_bottom(void);

// What happened to the connection, by ax25_link_event_t
static const tr_id_t events[] = { TRN(PACKET_EVENT_CONNECTED, "Connected"), TRN(PACKET_EVENT_RESET, "Restarted: check last line"),
	TRN(PACKET_EVENT_DISCONNECTED, "Disconnected"), TRN(PACKET_EVENT_PEER_CLOSED, "The station disconnected"),
	TRN(PACKET_EVENT_REFUSED, "The station is busy"), TRN(PACKET_EVENT_NO_ANSWER, "No answer"),
	TRN(PACKET_EVENT_LOST, "Connection lost") };
#define EVENTS	(sizeof events / sizeof events[0])
_Static_assert(EVENTS == AX25_LINK_EV_LOST + 1u, "a text for every ax25_link_event_t");

const char *ui_packet_state(const packet_view_t *v)
{
	switch (v->state) {
	case AX25_LINK_CONNECTING: return TR(PACKET_STATE_CALLING, "Calling");
	case AX25_LINK_UP: return TR(PACKET_EVENT_CONNECTED, "Connected");
	case AX25_LINK_RECOVERING: return TR(PACKET_STATE_REPEATING, "Repeating");
	case AX25_LINK_RELEASING: return TR(PACKET_STATE_DISCONNECTING, "Disconnecting");
	default: return v->ended ? tr(events[v->last < EVENTS ? v->last : 0u]) :
		TR(PACKET_STATE_NOT_CONNECTED, "Not connected");
	}
}

// Why nothing can be sent, NULL when it can
static const char *why_not(const aprs_view_t *a)
{
	if (a->call[0] == '\0') {
		return TR(APRS_WHY_NO_CALLSIGN, "Set your callsign (the radio name) in qdmr.");
	}
	if (a->packet_block == APRS_NO_AFSK) {
		return TR(PACKET_WHY_RECEIVE_ONLY, "This radio can only receive packets.");
	}
	return a->packet_block != APRS_OK ? TR(APRS_WHY_PACKET_CHANNEL, "Packet: pick an FM channel in a ham band.") : NULL;
}

void ui_packet_dial(const char *path)
{
	aprs_view_t a;
	(void)ui_svc_aprs_view(&a);
	const char *why = why_not(&a);
	if (why != NULL) {
		ui_toast(why);
		return;
	}
	switch (ui_svc_packet_connect(path)) {
	case PACKET_OK: break;
	case PACKET_IN_USE: ui_toast(TR(PACKET_TOAST_IN_USE, "Disconnect first")); return;
	case PACKET_NO_CALL: ui_toast(TR(APRS_TOAST_SET_CALLSIGN_FIRST, "Set your callsign first")); return;
	default: ui_toast(TR(PACKET_TOAST_BAD_CALL, "Not a callsign")); return;
	}
	// The list goes, the terminal comes: Back leaves to where the list was opened from
	if (ui_frame()->scr == SCR_PACKET_CONNECT) {
		ui_pop();
	}
#if CONFIG_PACKET_TBC
	if (ui_frame()->scr != SCR_PACKET_TERM) {	// it goes on to the terminal when the station is no TinyBox
		ui_push(SCR_TBC_SYNC, 0);
	}
#else
	if (ui_frame()->scr != SCR_PACKET_TERM) {
		ui_push(SCR_PACKET_TERM, 0);
	}
#endif
}

static void send(const char *line)
{
	packet_view_t v;
	ui_svc_packet_view(&v);
	if (!connected(&v)) {
		ui_toast(TR(PACKET_STATE_NOT_CONNECTED, "Not connected"));
	} else if (!ui_svc_packet_send(line)) {
		ui_toast(TR(PACKET_TOAST_WAIT, "Wait: still sending"));
	}
}

// ======================= Overview =======================

enum { PK_TERM, PK_CONNECT, PK_MONITOR, PK_HEARD, PK_TNC, PK_APRS, PK_COUNT };

// The packet TNC always on and APRS in the main menu: the last two rows go
static uint16_t pk_count(void) { return CONFIG_PACKET_FIRST ? PK_TNC : PK_COUNT; }

static const char *pk_body(void)
{
	sbuf_t b;
	const char *t = ui_page_text(&b);
	aprs_view_t a;
	packet_view_t v;
	(void)ui_svc_aprs_view(&a);
	ui_svc_packet_view(&v);
	const char *why = why_not(&a);
	if (why != NULL) {
		sb_str(&b, why);
	} else {
		sb_str(&b, a.call);
		sb_str(&b, TR(APRS_BODY_ON, " on "));
		sb_freq(&b, a.packet_hz);
	}
	sb_chr(&b, '\n');
	sb_str(&b, ui_packet_state(&v));
	if (v.state != AX25_LINK_OFF) {
		sb_chr(&b, ' ');
		sb_str(&b, v.peer);
	}
	if (connected(&v)) {
		sb_chr(&b, ' ');
		sb_mmss(&b, (ui_st.now_ms - v.up_ms) / 1000u);
	}
	sb_chr(&b, '\n');
	sb_str(&b, TR(PACKET_BODY_FRAMES_HEARD, "Frames heard "));
	sb_u32(&b, v.rx_frames, 1);
	sb_str(&b, TR(PACKET_BODY_FRAMES_SENT, ", sent "));
	sb_u32(&b, v.tx_frames, 1);
	if (v.retries > 0) {
		sb_str(&b, TR(PACKET_BODY_FRAMES_REPEATED, ", repeated "));
		sb_u32(&b, v.retries, 1);
	}
	return t;
}

static void pk_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t names[PK_COUNT] = { TRN(PACKET_TITLE_TERMINAL, "Terminal"), TRN(PACKET_ROW_CONNECT, "Connect to..."),
		TRN(PACKET_TITLE_MONITOR, "Monitor"), TRN(APRS_ROW_STATIONS_HEARD, "Stations heard"),
		TRN(APRS_LABEL_PACKET_TNC, "Packet TNC"), TRX(WORD_APRS, "APRS") };
	aprs_view_t a;
	aprs_cfg_t c;
	packet_view_t v;
	if (i >= PK_COUNT) {
		return;
	}
	(void)ui_svc_aprs_view(&a);
	ui_svc_packet_view(&v);
	item_num_set(it, (uint16_t)(i + 1u));
	str_copy(it->label, sizeof it->label, i == PK_CONNECT && v.state != AX25_LINK_OFF ?
		TR(PACKET_ROW_DISCONNECT, "Disconnect") : tr(names[i]));
	sbuf_t b;
	sb_init(&b, it->value, sizeof it->value);
	switch (i) {
	case PK_MONITOR: sb_u32(&b, v.monitored, 1); break;
	case PK_HEARD: sb_u32(&b, a.stations, 1); break;
	case PK_TNC:
		ui_svc_aprs_cfg(&c);
		sb_str(&b, c.packet && c.kiss ? TR(VALUE_ON, "On") : TR(VALUE_OFF, "Off"));
		break;
	default: break;
	}
}

static void pk_select(uint16_t i, bool hold)
{
	(void)hold;
	aprs_cfg_t c;
	packet_view_t v;
	switch (i) {
	case PK_TERM: ui_push(SCR_PACKET_TERM, 0); break;
	case PK_CONNECT:
		ui_svc_packet_view(&v);
		if (v.state != AX25_LINK_OFF) {
			ui_svc_packet_disconnect();
			ui_dirty();
		} else {
			ui_push(SCR_PACKET_CONNECT, 0);
		}
		break;
	case PK_MONITOR: ui_push(SCR_PACKET_MON, 0); break;
	case PK_HEARD: ui_push(SCR_APRS_HEARD, 0); break;
	case PK_TNC:
		ui_svc_aprs_cfg(&c);
		c.packet = !(c.packet && c.kiss);
		c.kiss = c.kiss || c.packet;
		c.rx_on = c.rx_on || c.packet;
		ui_svc_aprs_set_cfg(&c);
		ui_dirty();
		break;
	case PK_APRS: ui_push(SCR_APRS, 0); break;
	default: break;
	}
}

const ui_scr_def_t ui_packet_screen = {
	.name = "packet", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(PACKET_TITLE, "Packet radio"),
	.hint = TRN(HINT_0_9_PICK_BACK, "0-9 pick  Back"),
	.count = pk_count, .item = pk_item, .select = pk_select, .body = pk_body,
};

// ======================= Connect =======================

// Row i: the stations connected to before, then the packet stations heard. False past them: the row to type one
static bool conn_row(uint16_t i, char out[PACKET_PEER_MAX + 1], uint32_t *heard_ms)
{
	uint8_t n = 0;
	char peer[PACKET_PEER_MAX + 1];
	*heard_ms = 0;
	while (ui_svc_packet_peer(n, out)) {
		if (n++ == i) {
			return true;
		}
	}
	i = (uint16_t)(i - n);
	for (uint8_t k = 0; k < ui_svc_aprs_station_count(); k++) {
		aprs_station_t s;
		bool known = false;
		if (!ui_svc_aprs_station(k, &s) || !s.packet) {
			continue;
		}
		for (uint8_t p = 0; !known && ui_svc_packet_peer(p, peer); p++) {
			known = strcmp(peer, s.call) == 0;
		}
		if (!known && i-- == 0) {
			str_copy(out, PACKET_PEER_MAX + 1u, s.call);
			*heard_ms = s.heard_ms;
			return true;
		}
	}
	return false;
}

static uint16_t conn_count(void)
{
	char call[PACKET_PEER_MAX + 1];
	uint32_t ms;
	uint16_t n = 0;
	while (conn_row(n, call, &ms)) {
		n++;
	}
	return (uint16_t)(n + 1u);
}

static void conn_item(uint16_t i, ui_item_t *it)
{
	char call[PACKET_PEER_MAX + 1];
	uint32_t ms;
	item_num_set(it, (uint16_t)(i + 1u));
	if (!conn_row(i, call, &ms)) {
		str_copy(it->label, sizeof it->label, TR(PACKET_ROW_TYPE_CALL, "Type a callsign"));
		return;
	}
	str_copy(it->label, sizeof it->label, call);
	if (ms != 0) {
		ui_sb_age(it->value, sizeof it->value, ui_st.now_ms - ms);
	}
}

static void call_typed(void)
{
	ui_packet_dial(ui_menus_packet_typed());
}

static void conn_select(uint16_t i, bool hold)
{
	(void)hold;
	char call[PACKET_PEER_MAX + 1];
	uint32_t ms;
	if (conn_row(i, call, &ms)) {
		ui_packet_dial(call);
	} else {
		ui_menus_packet_text(TRN(PACKET_TITLE_CALL, "Callsign, digipeater"), PACKET_PEER_MAX, UI_PACKET_TEXT_CALL, call_typed);
	}
}

const ui_scr_def_t ui_packet_connect_screen = {
	.name = "packet-connect", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(PACKET_TITLE_CONNECT, "Connect"),
	.hint = TRN(HINT_0_9_PICK_BACK, "0-9 pick  Back"),
	.count = conn_count, .item = conn_item, .select = conn_select,
};

// ======================= Commands =======================

enum {
	C_SEND,			// the text as it is
	C_PICK,			// the text and a number picked from the mailbox's last list
	C_CALL,			// the text and a callsign typed
	C_TYPE,			// whatever is typed
	C_DISCONNECT,
};

typedef struct {
	tr_id_t name;
	char text[4];
	uint8_t kind;
} command_t;

// What a mailbox of the W0RLI kind takes (TinyBox, BPQ, FBB and others)
static const command_t commands[] = {
	{ TRN(PACKET_CMD_MY_MAIL, "List my mail"), "LM", C_SEND },
	{ TRN(PACKET_CMD_LIST, "List all mail"), "L", C_SEND },
	{ TRN(PACKET_CMD_READ, "Read number..."), "R", C_PICK },
	{ TRN(PACKET_CMD_READ_NEW, "Read my new mail"), "RM", C_SEND },
	{ TRN(PACKET_CMD_BULLETINS, "List bulletins"), "LB", C_SEND },
	{ TRN(PACKET_CMD_WRITE, "Write mail to..."), "SP", C_CALL },
	{ TRN(PACKET_CMD_END, "End the mail"), "/EX", C_SEND },
	{ TRN(PACKET_CMD_TYPE, "Type a line..."), "", C_TYPE },
	{ TRN(PACKET_CMD_CHAT, "Chat boards"), "C", C_SEND },
	{ TRN(PACKET_ROW_DISCONNECT, "Disconnect"), "", C_DISCONNECT },
	// Without a digit
	{ TRN(PACKET_CMD_DELETE, "Delete number..."), "K", C_PICK },
	{ TRN(PACKET_CMD_STATIONS, "Stations logged"), "J", C_SEND },
	{ TRN(PACKET_CMD_INFO, "Info"), "I", C_SEND },
	{ TRN(PACKET_CMD_STOP, "Stop the output"), "A", C_SEND },
	{ TRN(PACKET_CMD_HELP, "Help"), "H", C_SEND },
};
#define COMMANDS	((uint16_t)(sizeof commands / sizeof commands[0]))

static char command[4];		// the one that waits for its number or callsign

static void send_command(const char *arg)
{
	char line[PACKET_LINE_MAX + 1];
	sbuf_t b;
	sb_init(&b, line, sizeof line);
	sb_str(&b, command);
	sb_chr(&b, ' ');
	sb_str(&b, arg);
	send(line);
}

static void line_typed(void)
{
	if (ui_menus_packet_typed()[0] != '\0') {
		send(ui_menus_packet_typed());
	}
}

static void arg_typed(void)
{
	if (ui_menus_packet_typed()[0] != '\0') {
		send_command(ui_menus_packet_typed());
	}
}

static void type_line(void)
{
	ui_menus_packet_text(TRN(PACKET_TITLE_TERMINAL, "Terminal"), PACKET_LINE_MAX, UI_PACKET_TEXT_LINE, line_typed);
}

// The terminal is on top when this runs
static void run_command(uint16_t i)
{
	packet_view_t v;
	ui_svc_packet_view(&v);
	if (i >= COMMANDS) {
		return;
	}
	const command_t *c = &commands[i];
	if (c->kind == C_DISCONNECT) {
		ui_svc_packet_disconnect();
		ui_dirty();
		return;
	}
	if (!connected(&v)) {
		ui_toast(TR(PACKET_STATE_NOT_CONNECTED, "Not connected"));
		return;
	}
	memcpy(command, c->text, sizeof command);
	switch (c->kind) {
	case C_PICK: ui_push(SCR_PACKET_PICK, 0); break;
	case C_CALL: ui_menus_packet_text(c->name, 40, UI_PACKET_TEXT_CALL, arg_typed); break;
	case C_TYPE: type_line(); break;
	default: send(c->text); break;
	}
	ui_dirty();
}

static uint16_t menu_count(void) { return COMMANDS; }

static void menu_item(uint16_t i, ui_item_t *it)
{
	packet_view_t v;
	ui_svc_packet_view(&v);
	if (i >= COMMANDS) {
		return;
	}
	item_num_set(it, (uint16_t)(i + 1u));
	str_copy(it->label, sizeof it->label, tr(commands[i].name));
	str_copy(it->value, sizeof it->value, commands[i].text);
	if (commands[i].kind == C_DISCONNECT ? v.state == AX25_LINK_OFF : !connected(&v)) {
		it->flags |= UI_ITEM_DIM;
	}
}

static void menu_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_pop();
	run_command(i);
}

// The key that opened the menu closes it
static bool menu_key(const input_event_t *ev)
{
	if ((ev->action != ACT_QUICK && ev->action != ACT_CONTEXT) || ev->gesture != GESTURE_PRESS) {
		return false;
	}
	ui_pop();
	return true;
}

const ui_scr_def_t ui_packet_menu_screen = {
	.name = "packet-menu", .flags = SF_LIST | SF_NUMBERED | SF_OWN_QUICK, .prefix = TRN(PACKET_TITLE_COMMANDS, "Commands"),
	.hint = TRN(HINT_0_9_PICK_BACK, "0-9 pick  Back"),
	.count = menu_count, .item = menu_item, .select = menu_select, .key = menu_key,
};

// ======================= What to send a station that called =======================

// It is a person, not a mailbox: a digit sends a text, the user's own (ui_svc_packet.h) or one of these. They are in the
// language of who reads them, not in the menus'
static const char *const texts[2][UI_PACKET_TEXTS] = {
	{ "Hello!", "One moment, please.", "Yes.", "No.", "Please repeat.", "Good copy, thanks.", "I'm on the road.",
	  "I'll call you later.", "See you on the air.", "73 and goodbye!" },
	{ "Hallo!", "Einen Moment, bitte.", "Ja.", "Nein.", "Bitte wiederholen.", "Gut gelesen, danke.", "Bin unterwegs.",
	  "Melde mich sp\xE4ter.", "Bis bald am Band.", "73 und tsch\xFCss!" },
};

static uint8_t texts_language(void)
{
#if CONFIG_PACKET_TBC
	return ui_svc_packet_phrases();
#else
	return 0;
#endif
}

static const char *say_text(uint16_t i)
{
	const char *own = ui_svc_packet_own_text((uint8_t)i);
	return own[0] != '\0' ? own : texts[texts_language()][i];
}

static uint16_t say_count(void) { return UI_PACKET_TEXTS; }

static void say_item(uint16_t i, ui_item_t *it)
{
	if (i < UI_PACKET_TEXTS) {
		item_num_set(it, (uint16_t)(i + 1u));
		str_copy(it->label, sizeof it->label, say_text(i));
		it->flags |= UI_ITEM_PREVIEW;
	}
}

static void say_select(uint16_t i, bool hold)
{
	(void)hold;
	ui_pop();
	if (i < UI_PACKET_TEXTS) {
		term_bottom();
		send(say_text(i));
	}
}

static bool say_key(const input_event_t *ev)
{
#if CONFIG_PACKET_TBC
	if (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS) {
		ui_svc_packet_set_phrases(!ui_svc_packet_phrases());
		ui_dirty();
		return true;
	}
#endif
	return menu_key(ev);
}

static const char *say_hint(void)
{
#if CONFIG_PACKET_TBC
	return ui_svc_packet_phrases() ? TR(PACKET_HINT_SAY_DE, TEXT_ALT_OPEN "0-9 send  # English  Back" TEXT_ALT_NEXT
		"0-9 send  # English" TEXT_ALT_CLOSE) : TR(PACKET_HINT_SAY_EN, TEXT_ALT_OPEN "0-9 send  # Deutsch  Back"
		TEXT_ALT_NEXT "0-9 send  # Deutsch" TEXT_ALT_CLOSE);
#else
	return TR(PACKET_HINT_SAY, "0-9 send  Back");
#endif
}

const ui_scr_def_t ui_packet_say_screen = {
	.name = "packet-say", .flags = SF_LIST | SF_NUMBERED | SF_OWN_QUICK | SF_HINT_FN,
	.prefix = TRN(PACKET_TITLE_SAY, "Send"), .hint_fn = say_hint,
	.count = say_count, .item = say_item, .select = say_select, .key = say_key, .enter = ui_svc_packet_texts_load,
};

// ======================= A number from the last list =======================

#define PICK_MAX	24u

static uint32_t pick_at[PICK_MAX];	// where in the text each line starts
static uint8_t pick_n;

// The line at character at, without its end: its length, 0 at the end of the text. *next: the following line's start
static size_t line_at(uint32_t at, char *out, size_t cap, uint32_t *next)
{
	size_t n = ui_svc_packet_text(at, out, cap - 1u);
	size_t k = 0;
	while (k < n && out[k] != '\n') {
		k++;
	}
	out[k] = '\0';
	*next = at + (uint32_t)(k < n ? k + 1u : k);
	return n;
}

// Splits at spaces: the start of each word in w[], how many
static uint8_t words(char *s, char *w[], uint8_t max)
{
	uint8_t n = 0;
	while (n < max) {
		while (*s == ' ') {
			s++;
		}
		if (*s == '\0') {
			break;
		}
		w[n++] = s;
		if (n == max) {
			break;		// the last one keeps the rest of the line
		}
		while (*s != '\0' && *s != ' ') {
			s++;
		}
		if (*s == ' ') {
			*s++ = '\0';
		}
	}
	return n;
}

static bool is_number(const char *s)
{
	size_t n = strspn(s, "0123456789");
	return n > 0 && n <= 7u && s[n] == '\0';
}

// A mail in a list: its number, then its type and status ("PN", "B$")
static bool is_mail(char *w[], uint8_t n)
{
	return n >= 3u && is_number(w[0]) && strchr("PBT", w[1][0]) != NULL && strlen(w[1]) <= 3u;
}

static void pick_enter(void)
{
	packet_view_t v;
	char line[80];
	char *w[7];
	uint32_t next;
	ui_svc_packet_view(&v);
	pick_n = 0;
	for (uint32_t at = v.text_start; line_at(at, line, sizeof line, &next) > 0; at = next) {
		if (!is_mail(w, words(line, w, 7))) {
			continue;
		}
		if (pick_n == PICK_MAX) {	// the newest lines
			memmove(&pick_at[0], &pick_at[1], sizeof pick_at - sizeof pick_at[0]);
			pick_n--;
		}
		pick_at[pick_n++] = at;
	}
}

static uint16_t pick_count(void) { return (uint16_t)(pick_n + 1u); }

static void number_typed(void)
{
	if (is_number(ui_menus_packet_typed())) {
		send_command(ui_menus_packet_typed());
	}
}

// The last list's order, as the mailbox sent it; words of row i's line in w[]: how many, 0 once the text has moved on
static uint8_t pick_words(uint16_t i, char *line, size_t cap, char *w[7])
{
	uint32_t next;
	if (i >= pick_n || line_at(pick_at[i], line, cap, &next) == 0) {
		return 0;
	}
	uint8_t n = words(line, w, 7);
	return is_mail(w, n) ? n : 0u;
}

static void pick_item(uint16_t i, ui_item_t *it)
{
	char line[80];
	char *w[7];
	if (i >= pick_n) {
		str_copy(it->label, sizeof it->label, TR(PACKET_ROW_TYPE_NUMBER, "Type a number"));
		return;
	}
	uint8_t n = pick_words(i, line, sizeof line, w);
	if (n == 0) {
		it->flags |= UI_ITEM_DIM;
		return;
	}
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	sb_str(&b, w[0]);
	// "12 PN 340 TO FROM 260927 Subject": who it is from and what about. Any other order: as it came
	bool full = n == 7u && is_number(w[2]) && is_number(w[5]);
	for (uint8_t k = full ? 4u : 1u; k < n; k++) {
		if (!full || k != 5u) {
			sb_chr(&b, ' ');
			sb_str(&b, w[k]);
		}
	}
	it->flags |= UI_ITEM_PREVIEW;
}

static void pick_select(uint16_t i, bool hold)
{
	(void)hold;
	char line[80];
	char *w[7];
	if (i < pick_n && pick_words(i, line, sizeof line, w) == 0) {
		return;
	}
	ui_pop();
	if (i >= pick_n) {
		ui_menus_packet_text(TRN(PACKET_TITLE_NUMBER, "Number"), 7, UI_PACKET_TEXT_NUMBER, number_typed);
	} else {
		send_command(w[0]);
	}
}

static const char *pick_title(void) { return command; }

const ui_scr_def_t ui_packet_pick_screen = {
	.name = "packet-pick", .flags = SF_LIST, .prefix = TRN(PACKET_TITLE_NUMBER, "Number"),
	.hint = TRN(HINT_OK_CHOOSE_BACK, "OK choose  Back"),
	.count = pick_count, .item = pick_item, .select = pick_select, .enter = pick_enter, .title = pick_title,
};

// ======================= Terminal =======================

static uint16_t term_up;	// rows scrolled up from the end
static uint16_t term_max;	// the most, from the last draw
static uint16_t term_total;

static void term_bottom(void)
{
	term_up = 0;
}

static void term_enter(void)
{
	term_up = 0;
	unseen = 0;
	ui_svc_packet_texts_load();
}

// Static: too large for the UI task's stack
static text_rows_t term_rows;
static text_row_t term_row;

// The next row; what happened to the connection, which its text has as a number, in words
static bool term_next(void)
{
	if (!text_rows_next(&term_rows, &term_row)) {
		return false;
	}
	if (term_row.mark == PACKET_MARK_NOTE) {
		uint8_t ev = (uint8_t)(term_row.text[0] - '0');
		str_copy(term_row.text, term_rows.cols + 1u, tr(events[ev < EVENTS ? ev : 0u]));
	}
	return true;
}

static void term_draw(void)
{
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->tiny;
	packet_view_t v;
	ui_svc_packet_view(&v);
	gfx_clear(ui_col.bg);
	bool on = connected(&v);
	int y = ui_draw_top(ui_view(), &ui_st, on ? TR(PACKET_TITLE_CONNECTED, "Connected:") :
		v.state != AX25_LINK_OFF ? v.peer : TR(PACKET_TITLE_TERMINAL, "Terminal"), on ? v.peer : ui_packet_state(&v)) + 1;
	int end = ui_st.hints || ui_st.toast != NULL ? L->hint_y : gfx_height();
	int rows = (end - y) / f->h, cols = (gfx_width() - 3) / f->w;
	uint16_t total = 0;
	text_rows_start(&term_rows, ui_svc_packet_text, v.text_start, cols);
	while (term_next()) {
		total++;
	}
	if (term_up > 0 && total > term_total) {
		term_up = (uint16_t)(term_up + total - term_total);	// what is being read stays where it is
	}
	term_total = total;
	term_max = (uint16_t)(total > rows ? total - rows : 0);
	if (term_up > term_max) {
		term_up = term_max;
	}
	uint16_t first = (uint16_t)(term_max - term_up);
	text_rows_start(&term_rows, ui_svc_packet_text, v.text_start, cols);
	for (uint16_t i = 0; i < first + rows && term_next(); i++) {
		if (i >= first) {
			ui_draw_text_row(f, 0, y + (i - first) * f->h, &term_row, gfx_bpp() <= 1 ? ui_col.fg :
				term_row.mark == PACKET_MARK_OURS ? ui_col.warn : term_row.mark == PACKET_MARK_NOTE ? ui_col.dim : ui_col.fg);
		}
	}
	if (total == 0) {
		gfx_text(f, 0, y, TR(PACKET_EMPTY_TERMINAL, "OK: connect to a station"), ui_col.fg);
	}
	if (first > 0) {
		gfx_fill(gfx_width() - 3, y, 3, 2, ui_col.dim);
	}
	if (term_up > 0) {
		gfx_fill(gfx_width() - 3, y + rows * f->h - 2, 3, 2, ui_col.dim);
	}
	ui_draw_banner(&ui_st);
	ui_draw_bottom(&ui_st, on && v.called ? TR(PACKET_HINT_TERMINAL_CALL, TEXT_ALT_OPEN "OK type  * texts  Back"
		TEXT_ALT_NEXT "OK type  * texts" TEXT_ALT_CLOSE) : on ? TR(PACKET_HINT_TERMINAL, TEXT_ALT_OPEN "OK type  * commands  Back" TEXT_ALT_NEXT
		"OK type  * menu" TEXT_ALT_CLOSE) : TR(PACKET_HINT_TERMINAL_OFF, "OK connect  Back"));
}

// The other station called us: a person, whom a mailbox's commands are nothing to
static bool caller(void)
{
	packet_view_t v;
	ui_svc_packet_view(&v);
	return v.called && connected(&v);
}

static bool term_key(const input_event_t *ev)
{
	packet_view_t v;
	bool press = ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG;
	int dir = ev->action == ACT_NAV_UP ? 1 : ev->action == ACT_NAV_DOWN ? -1 :
		ev->action == ACT_ENC_STEP ? (ev->value > 0 ? -1 : 1) : 0;
	if (dir != 0 && (press || ev->gesture == GESTURE_REPEAT || ev->action == ACT_ENC_STEP)) {
		int up = term_up + dir * (ev->action == ACT_ENC_STEP ? 1 : 3);
		term_up = (uint16_t)(up < 0 ? 0 : up > term_max ? term_max : up);
		ui_dirty();
		return true;
	}
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9 && press) {	// the menu's digits without the menu
		uint16_t i = (uint16_t)((ev->action - ACT_DIGIT_0 + 9) % 10);
		if (caller()) {
			term_up = 0;
			send(say_text(i));
			ui_dirty();
		} else {
			run_command(i);
		}
		return true;
	}
	bool menu = (ev->action == ACT_QUICK || ev->action == ACT_CONTEXT) && press;
	if (ev->action == ACT_SELECT && press) {
		ui_svc_packet_view(&v);
		if (v.state == AX25_LINK_OFF) {
			ui_push(SCR_PACKET_CONNECT, 0);
			return true;
		}
		if (ui_has_action(ACT_QUICK) && ui_has_action(ACT_DIGIT_1)) {
			if (connected(&v)) {
				term_up = 0;
				type_line();
			} else {
				ui_toast(ui_packet_state(&v));
			}
			return true;
		}
		menu = true;		// few keys: everything is in the menu
	}
	if (menu) {
		ui_push(caller() ? SCR_PACKET_SAY : SCR_PACKET_MENU, 0);
		return true;
	}
	return false;
}

const ui_scr_def_t ui_packet_term_screen = {
	.name = "packet-terminal", .flags = SF_OWN_QUICK, .draw = term_draw, .key = term_key, .enter = term_enter,
};

// ======================= Monitor =======================

static uint16_t mon_count(void)
{
	packet_view_t v;
	ui_svc_packet_view(&v);
	return v.monitored;
}

static void mon_item(uint16_t i, ui_item_t *it)
{
	packet_mon_t m;
	char kind[8];
	if (!ui_svc_packet_monitor((uint8_t)i, &m)) {
		return;
	}
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	if (m.tx) {
		sb_str(&b, GLYPH_ARROW);
	}
	sb_str(&b, m.from);
	sb_chr(&b, '>');
	sb_str(&b, m.to);
	ax25_link_kind(m.control, kind);
	sb_init(&b, it->value, sizeof it->value);
	sb_str(&b, kind);
	if (m.via) {
		it->flags |= UI_ITEM_TEMP;
	}
}

static packet_mon_t mon_one;	// the frame its page shows: the list moves on under it

static void mon_select(uint16_t i, bool hold)
{
	(void)hold;
	if (ui_svc_packet_monitor((uint8_t)i, &mon_one)) {
		ui_push(SCR_PACKET_FRAME, 0);
	}
}

const ui_scr_def_t ui_packet_mon_screen = {
	.name = "packet-monitor", .flags = SF_LIST, .prefix = TRN(PACKET_TITLE_MONITOR, "Monitor"),
	.hint = TRN(HINT_OK_CHOOSE_BACK, "OK choose  Back"), .empty = TRN(APRS_EMPTY_NOTHING_HEARD, "Nothing heard yet"),
	.count = mon_count, .item = mon_item, .select = mon_select,
};

static const char *frame_text(void)
{
	sbuf_t b;
	char kind[8];
	const char *t = ui_page_text(&b);
	sb_str(&b, mon_one.from);
	sb_str(&b, " > ");
	sb_str(&b, mon_one.to);
	sb_chr(&b, '\n');
	ax25_link_kind(mon_one.control, kind);
	sb_str(&b, kind);
	sb_str(&b, ", ");
	sb_age_long(&b, ui_st.now_ms - mon_one.ms);
	if (mon_one.via) {
		sb_chr(&b, '\n');
		sb_str(&b, TR(APRS_VALUE_VIA_DIGIPEATER, "Via digipeater"));
	}
	if (mon_one.len > 0) {
		sb_chr(&b, '\n');
		sb_u32(&b, mon_one.len, 1);
		sb_str(&b, TR(PACKET_BODY_BYTES, " bytes: "));
		sb_str(&b, mon_one.text);
	}
	return t;
}

static uint16_t frame_first;

static void frame_enter(void) { frame_first = 0; }

static void frame_draw(void)
{
	(void)ui_draw_text_page(ui_view(), &ui_st, TR(PACKET_TITLE_MONITOR, "Monitor"), frame_text(), &frame_first, false);
}

static bool frame_key(const input_event_t *ev)
{
	int dir = ev->action == ACT_NAV_UP ? -1 : ev->action == ACT_NAV_DOWN ? 1 : 0;
	if (dir == 0 || ev->gesture == GESTURE_UP) {
		return false;
	}
	frame_first = (uint16_t)(dir < 0 && frame_first == 0 ? 0 : frame_first + dir);	// the draw keeps it in range
	ui_dirty();
	return true;
}

const ui_scr_def_t ui_packet_frame_screen = {
	.name = "packet-frame", .flags = SF_NO_STRIP, .draw = frame_draw, .key = frame_key, .enter = frame_enter,
};

// ======================= Every tick =======================

static char last_line[46];		// the caller's last one: its start

uint8_t ui_packet_unseen(void) { return unseen; }

// The text that came since the last call; true when the caller's lines among it are complete. Lines of our own and what
// happened to the connection start with a mark
static bool take_lines(const packet_view_t *v)
{
	static uint32_t at;
	static char cur[sizeof last_line];
	static uint8_t n;
	static bool start = true, skip;
	char t[32];
	bool any = false;
	if (v->text_end - at > PACKET_TEXT_MAX) {
		at = v->text_start;
	}
	while (at != v->text_end) {
		size_t k = ui_svc_packet_text(at, t, sizeof t);
		if (k == 0) {
			break;
		}
		at += (uint32_t)k;
		for (size_t i = 0; i < k; i++) {
			if (start) {
				skip = t[i] == PACKET_MARK_OURS || t[i] == PACKET_MARK_NOTE;
				n = 0;
			}
			start = t[i] == '\n';
			if (!start && n < sizeof cur - 1u) {
				cur[n++] = t[i];
			} else if (start && !skip && n > 0 && v->called) {
				memcpy(last_line, cur, n);
				last_line[n] = '\0';
				unseen += unseen < 99u ? 1u : 0u;
				any = true;
			}
		}
	}
	return any;
}

// What Home shows of the connection (ui_screens.c draw_packet)
static void home_state(const packet_view_t *v)
{
	static char call[sizeof v->peer];
	static uint32_t shown_s;
	bool up = connected(v);
	uint32_t s = (ui_st.now_ms - v->up_ms) / 1000u;
	ui_st.packet_call = up ? call : NULL;
	if (!up) {
		return;
	}
	memcpy(call, v->peer, sizeof call);
	ui_st.packet_line = v->called ? last_line : NULL;
	ui_st.packet_up_ms = v->up_ms;
#if CONFIG_PACKET_TBC
	if (!v->called && ui_tbc_unread() > 0) {
		static char mails[24];
		sbuf_t b;
		sb_init(&b, mails, sizeof mails);
		sb_str(&b, TR(TBC_TITLE_MAIL, "Mail"));
		sb_chr(&b, ' ');
		sb_u32(&b, ui_tbc_unread(), 1);
		ui_st.packet_line = mails;
	}
#endif
	if (s != shown_s && ui_frame()->scr == SCR_HOME) {
		ui_dirty();
	}
	shown_s = s;
}

void ui_packet_tick(void)
{
	static uint32_t seen;
	static uint8_t was;
	packet_view_t v;
	ui_svc_packet_poll();
	ui_svc_packet_view(&v);
	home_state(&v);
	if (v.serial == seen) {
		return;
	}
	seen = v.serial;
	uint8_t scr = ui_frame()->scr;
	// Home shows the connection itself, but for two channels at once and in its large text
	bool home = scr == SCR_HOME && !ui_st.large_text;
#if CONFIG_DUAL_WATCH
	home = home && !ui_st.dual.on;
#endif
	if (home || (scr >= SCR_PACKET && scr <= SCR_PACKET_FRAME)) {
		ui_dirty();
	}
	bool in = v.called && v.state == AX25_LINK_UP && was == AX25_LINK_OFF;
	bool up = in || (v.state == AX25_LINK_UP && was == AX25_LINK_CONNECTING);
	bool down = v.state == AX25_LINK_OFF && was != AX25_LINK_OFF;
	was = v.state;
	if (in) {
		unseen = 0;
		last_line[0] = '\0';
	}
	bool news = take_lines(&v);
	bool shown = scr == SCR_PACKET_TERM || (home && !down);		// says so itself
#if CONFIG_PACKET_TBC
	shown = shown || (scr == SCR_TBC_SYNC && up && !in) || (scr == SCR_TBC && in);
	if (scr == SCR_TBC) {
		ui_dirty();		// other tiles for a station that called
	}
#endif
	if (scr == SCR_PACKET_TERM) {
		unseen = 0;
	}
	if ((in || (news && scr != SCR_PACKET_TERM)) && ui_st.message_tone) {
		ui_svc_beep(UI_BEEP_MESSAGE);
	}
	if ((up || down) && !shown) {
		static char msg[48];
		sbuf_t b;
		sb_init(&b, msg, sizeof msg);
		sb_str(&b, v.peer);
		sb_str(&b, ": ");
		sb_str(&b, ui_packet_state(&v));
		ui_toast(msg);
	} else if (news && (!shown || (home && ui_layout.activity_h < 3 * ui_layout.small->h))) {	// no room for it there
		ui_toast(last_line);
	}
}
#endif
