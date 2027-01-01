// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// A mailbox's side of the protocol core/packet/tbc.h speaks, as small as the tests need it: it takes the client's bytes
// and answers from a fixed stock of mails, bulletins and one chat board. Included by one file of a test.
#ifndef TBC_BOX_H
#define TBC_BOX_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "packet/tbc.h"

#define BOX_TIME	1830000000u	// its clock when the connection starts

static struct {
	char in[1200];		// the command being received
	size_t n;
	int more;		// lines of it still to come
	char out[6000];		// answers the client hasn't read
	size_t from, to;
	bool unknown_key;	// it waits for the operator
	bool deaf;		// it doesn't answer deletions
	bool busy;		// the link takes nothing
	char last[1200];	// the last command, its lines and all
	char log[4000];		// every command's first line
	unsigned seq, sent;
} box;

static void box_say(const char *s)
{
	size_t n = strlen(s);
	if (box.from == box.to) {
		box.from = box.to = 0;
	}
	if (box.to + n + 1 < sizeof box.out) {
		memcpy(box.out + box.to, s, n);
		box.to += n;
		box.out[box.to++] = '\n';
	}
}

static void box_chat(const char *what)
{
	char t[300];
	snprintf(t, sizeof t, "#%X %s", ++box.seq, what);
	box_say(t);
}

static void box_command(const char *s)
{
	char t[300];
	if (strncmp(s, "//TB? ", 6) == 0) {
		box_say("//TB BOX call=Q9BOX-8 v=2026.12.31");
	} else if (strncmp(s, "//CLIENT ", 9) == 0) {
		box_say("//AUTH? n=5uWnBq3vXk2L8a7Z box=Q9BOX-8");
	} else if (strncmp(s, "//AUTH ", 7) == 0) {
		box_say(box.unknown_key ? "//AUTHWAIT" : "//OK TB1 v=2026.12.31 caps=CHAT,SYNC,SYNC2,CMD");
	} else if (strncmp(s, "//SYNC ", 7) == 0) {
		if (strstr(s, "seq=0 ") != NULL) {
			box_say("//M 41 P N - 96 Q1ABC Q0SIM - b41 1829999000 Meeting on Friday");
			box_say("//M 40 P N - 1430 Q3XYZ Q0SIM - b40 1829990000 The antenna is up");
			box_say("//M 37 P Y - 88 Q4WAB Q0SIM - b37 1829600000 Re: Sked 80m");
			box_say("//M 36 P Y - 20 Q0SIM Q1ABC - b36 1829500000 Hello");
			box_say("//MSG 41 3\nHello,\nwe meet on Friday at 19:00 on 144.950. Do you have time? Then bring the meter.\n73, Ann");
		}
		const char *k = strstr(s, " k=");
		for (k = k != NULL && !box.deaf ? k + 3 : ""; *k >= '0' && *k <= '9'; k += strspn(k, "0123456789"), k += *k == ',') {
			snprintf(t, sizeof t, "//K %d ok", atoi(k));
			box_say(t);
		}
		box_say("//SYNCEND 0 seq=77");
	} else if (strncmp(s, "//GET ", 6) == 0) {
		int nr = atoi(s + 6);
		snprintf(t, sizeof t, "//MSG %d 31", nr);
		box_say(t);
		for (int i = 1; i <= 30; i++) {
			snprintf(t, sizeof t, "Line %d of a long mail about the antenna", i);
			box_say(t);
		}
		box_say("The end\n//GEND");
	} else if (strncmp(s, "//SEND ", 7) == 0) {
		if (strstr(s, " Q9NO ") != NULL) {
			box_say("//ERR send invalid_call Q9NO");
		} else {
			snprintf(t, sizeof t, "//SENT %u", 50u + box.sent++);
			box_say(t);
		}
	} else if (strncmp(s, "//READ", 6) == 0) {
		box_say("//REND");
	} else if (strcmp(s, "//BOARDS") == 0) {
		box_say("//B 1 MEET keep 4 For everybody\n//B 2 DX keep 1 DX spots and news\n//B 3 ROUND live 0 Nothing is kept\n//BEND");
	} else if (strncmp(s, "C ", 2) == 0 || strncmp(s, "/J ", 3) == 0) {
		box.seq = 0x10;
		snprintf(t, sizeof t, "//IN %d MEET keep 10 hist=3 last=1829999900 now=%u", atoi(strchr(s, ' ')), BOX_TIME);
		box_say(t);
		box_say("//WHO 1 Q1ABC=/- 2 Q3XYZ 3 Q4WAB");
		box_chat("+4 Q0SIM");
		box_chat("%1 5 2 4 3 1");
	} else if (strncmp(s, "//HIST ", 7) == 0) {
		box_say("//H 1829999700 Q4WAB: Good evening everybody\n//H 1829999760 Q0SIM: Hello Doris! 73\n"
			"//H 1829999900 Q3XYZ: The antenna is up, SWR 1.2\n//HEND 3 5");
	} else if (strcmp(s, "/Q") == 0) {
		box_say("//OUT MEET");
	} else if (strncmp(s, "/R ", 3) == 0) {
		snprintf(t, sizeof t, "Q0SIM *%s", s + 3);
		box_chat(t);
	} else if (strcmp(s, "//RUBRICS") == 0) {
		box_say("//RU ALL 2 39\n//RU TECH 1 35\n//RUEND");
	} else if (strncmp(s, "//BLIST ALL=", 12) == 0) {
		box_say("//M 39 B N - 640 Q9BOX ALL - b39 1829900000 Welcome to the mailbox\n"
			"//M 38 B N - 2100 Q1ABC ALL - b38 1829800000 Field day pictures\n//MEND 2 0");
	} else if (strncmp(s, "//BLIST TECH=", 13) == 0) {
		box_say("//M 35 B N - 812 Q3XYZ TECH - b35 1829700000 Notes on the decoder\n//MEND 1 0");
	} else if (strncmp(s, "//CMD ", 6) == 0) {
		snprintf(t, sizeof t, "You typed %s\nTinyBox (A,B,H) >", s + 6);
		box_say(t);
	} else if (strncmp(s, "//", 2) != 0) {		// said in the board: everybody gets it, the sender too
		snprintf(t, sizeof t, "Q0SIM: %s", s);
		box_chat(t);
	}
}

// tbc_ops_t.write
static bool box_write(const uint8_t *p, size_t n)
{
	if (box.busy) {
		return false;
	}
	for (size_t i = 0; i < n; i++) {
		if (p[i] != '\r' && p[i] != '\n') {
			if (box.n < sizeof box.in - 1) {
				box.in[box.n++] = (char)p[i];
			}
			continue;
		}
		box.in[box.n] = '\0';
		if (box.more == 0 && strncmp(box.in, "//SEND P ", 9) == 0) {
			box.more = 1 + atoi(strchr(box.in + 9, ' '));
		} else if (box.more > 0) {
			box.more--;
		}
		if (box.more > 0) {
			box.in[box.n++] = '\n';
			continue;
		}
		strcpy(box.last, box.in);
		size_t first = strcspn(box.in, "\n"), used = strlen(box.log);
		if (used + first + 2 < sizeof box.log) {
			memcpy(box.log + used, box.in, first);
			strcpy(box.log + used + first, "\n");
		}
		box_command(box.in);
		box.n = 0;
	}
	return true;
}

// Its answers, to tbc_char; what the client leaves to the terminal goes to rest (NULL: dropped)
static void box_read(uint32_t now, void (*rest)(char c))
{
	for (int guard = 0; box.from < box.to && guard < 20000; guard++) {
		char c = box.out[box.from++];
		if (!tbc_char(c, now) && rest != NULL) {
			rest(c);
		}
	}
}

#endif
