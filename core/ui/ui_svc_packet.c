// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The UI's packet services over core/packet (ui_svc_packet.h)
#include "config.h"
#if CONFIG_PACKET_TERM
#include <string.h>
#include "ui_svc_packet.h"
#include "aprs/aprs.h"
#include "storage/storage.h"
#include "packet/packet_key.h"
#include "codeplug/codeplug_kv.h"
#include "hal_time.h"

void ui_svc_packet_view(packet_view_t *v)
{
	packet_get_view(v);
}

size_t ui_svc_packet_text(uint32_t at, char *out, size_t max)
{
	return packet_text(at, out, max);
}

bool ui_svc_packet_monitor(uint8_t i, packet_mon_t *out)
{
	return packet_monitor(i, out);
}

uint8_t ui_svc_packet_connect(const char *path)
{
	aprs_cfg_t c;
	aprs_get_cfg(&c);
	if (!(c.packet && c.kiss && c.rx_on)) {
		c.packet = c.kiss = c.rx_on = true;
		aprs_set_cfg(&c, hal_millis());
	}
	return (uint8_t)packet_connect(path, hal_millis());
}

void ui_svc_packet_disconnect(void)
{
	packet_disconnect(hal_millis());
}

bool ui_svc_packet_send(const char *line)
{
	return packet_send(line, hal_millis());
}

bool ui_svc_packet_peer(uint8_t i, char out[PACKET_PEER_MAX + 1])
{
	packet_peers_load();
	return packet_peer(i, out);
}

static char own[UI_PACKET_TEXTS][PACKET_LINE_MAX + 1];

void ui_svc_packet_texts_load(void)
{
	codeplug_kv_cursor_t c;
	uint16_t key;
	char t[PACKET_LINE_MAX];
	int n;
	memset(own, 0, sizeof own);
	codeplug_kv_begin(&c, CODEPLUG_KEY_PACKET_TEXT, CODEPLUG_KEY_PACKET_TEXT + UI_PACKET_TEXTS - 1u);
	while ((n = codeplug_kv_next(&c, &key, t, sizeof t)) >= 0) {
		char *o = own[key - CODEPLUG_KEY_PACKET_TEXT];
		for (int i = 0; i < n && i < (int)sizeof t; i++) {	// a control character would end or garble the line
			*o++ = (uint8_t)t[i] >= 0x20u && (uint8_t)t[i] != 0x7Fu ? t[i] : ' ';
		}
	}
}

const char *ui_svc_packet_own_text(uint8_t i)
{
	return i < UI_PACKET_TEXTS ? own[i] : "";
}

static void store_job(void *ctx)
{
	(void)ctx;
	packet_peers_store();
}

#if CONFIG_PACKET_TBC
static uint8_t phrases;
static bool phrases_read, phrases_dirty;

uint8_t ui_svc_packet_phrases(void)
{
	uint8_t v = 0;
	if (!phrases_read) {
		phrases_read = true;
		phrases = codeplug_kv_get(CODEPLUG_KEY_PACKET_PHRASES, &v, 1) > 0 && v == 1u ? 1u : 0u;
	}
	return phrases;
}

void ui_svc_packet_set_phrases(uint8_t language)
{
	(void)ui_svc_packet_phrases();
	phrases = language == 1u ? 1u : 0u;
	phrases_dirty = true;
}

static void phrases_job(void *ctx)
{
	(void)ctx;
	phrases_dirty = false;		// a write that fails keeps it until the radio is off
	(void)codeplug_kv_set(CODEPLUG_KEY_PACKET_PHRASES, &phrases, 1);
}

static void key_job(void *ctx)
{
	(void)ctx;
	packet_key_job();
}
#endif

void ui_svc_packet_poll(void)
{
	if (packet_peers_changed()) {
		(void)storage_job_post(store_job, NULL);	// busy with another job: the next tick tries again
	}
#if CONFIG_PACKET_TBC
	if (phrases_dirty) {
		(void)storage_job_post(phrases_job, NULL);
	}
	if (packet_key_due(hal_millis())) {
		(void)storage_job_post(key_job, NULL);
	}
#endif
}
#endif
