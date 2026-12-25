/* osmo-demo-euse: An External USSD Entity (EUSE) for demo purpose */

/* (C) 2018 by Harald Welte <laforge@gnumonks.org>
 *
 * All Rights Reserved
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Affero General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU Affero General Public License for more details.
 *
 * You should have received a copy of the GNU Affero General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>

#include <osmocom/core/msgb.h>
#include <osmocom/core/select.h>
#include <osmocom/core/application.h>
#include <osmocom/core/utils.h>
#include <osmocom/core/logging.h>

#include <osmocom/gsm/gsup.h>
#include <osmocom/gsm/gsm0480.h>
#include <osmocom/gsm/protocol/gsm_04_80.h>

#include <osmocom/gsupclient/gsup_client.h>

#include <osmocom/hlr/logging.h>

static struct osmo_gsup_client *g_gc;

/* ---- user additions: rules engine ---- */

#define RULES_FILE "/etc/euse/rules.conf"

static void run_cmd(const char *cmd, char *buf, size_t len)
{
	FILE *fp;
	char raw[512];

	fp = popen(cmd, "r");
	if (!fp) {
		snprintf(buf, len, "Error");
		return;
	}
	if (!fgets(raw, sizeof(raw), fp)) {
		pclose(fp);
		snprintf(buf, len, "Error: no output");
		return;
	}
	pclose(fp);
	raw[strcspn(raw, "\r\n")] = '\0';
	snprintf(buf, len, "%s", raw);
	if (!buf[0])
		snprintf(buf, len, "Error: empty");
}

/* returns 1 if a rule matched and buf is filled, 0 otherwise */
static int route_ussd(const char *code, char *buf, size_t len)
{
	FILE *fp;
	char line[512];
	char *p, *sep;

	fp = fopen(RULES_FILE, "r");
	if (!fp) {
		snprintf(buf, len, "No rules file");
		return 1;
	}
	while (fgets(line, sizeof(line), fp)) {
		p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (*p == '#' || *p == '\0' || *p == '\n')
			continue;
		line[strcspn(line, "\r\n")] = '\0';
		sep = strchr(p, ' ');
		if (!sep)
			continue;
		*sep = '\0';
		if (strcmp(p, code) && strcmp(p, "*"))
			continue;
		fclose(fp);
		if (!strncmp(sep + 1, "text ", 5)) {
			snprintf(buf, len, "%s", sep + 6);
		} else if (!strncmp(sep + 1, "exec ", 5)) {
			run_cmd(sep + 6, buf, len);
		} else {
			snprintf(buf, len, "Bad rule");
		}
		return 1;
	}
	fclose(fp);
	return 0;
}

/* ---- end user additions ---- */

/* ==== UCS-2: кириллица в USSD (HOWTO 1.10) ==== */

#define USSD_DCS_GSM7 0x0F   /* GSM 7-bit default alphabet, class 0 */
#define USSD_DCS_UCS2 0x48   /* UCS-2, class 0 (TS 23.038) */

#define UCS2_MAX_BYTES 158   /* 79 символов * 2 — лимит USSD-строки */

/* Обернуть ВСЁ содержимое msgb (от data до tail) тегом и длиной.
 * msgb_length, а не msgb_l3len: байты от msgb_push лежат левее l3h
 * и в l3len не попадают. Строим с конца, data..tail — готовая конструкция. */
static void wrap_tl(struct msgb *msg, uint8_t tag)
{
	unsigned int len = msgb_length(msg);

	if (len < 128) {
		msgb_push(msg, 1)[0] = len;
	} else if (len < 256) {
		msgb_push(msg, 1)[0] = len;
		msgb_push(msg, 1)[0] = 0x81;
	} else {
		msgb_push(msg, 1)[0] = len & 0xFF;
		msgb_push(msg, 1)[0] = (len >> 8) & 0xFF;
		msgb_push(msg, 1)[0] = 0x82;
	}
	msgb_push(msg, 1)[0] = tag;
}

/* TLV из одиночного байта-значения: tag, длина (=1), значение */
static void wrap_u8(struct msgb *msg, uint8_t tag, uint8_t v)
{
	msgb_push(msg, 1)[0] = v;    /* значение — окажется справа */
	msgb_push(msg, 1)[0] = 1;    /* длина всегда 1 */
	msgb_push(msg, 1)[0] = tag;
}

/* UTF-8 -> UCS-2 big-endian. Возвращает число записанных байтов. */
static size_t utf8_to_ucs2(const char *utf8, uint8_t *out, size_t out_max)
{
	const unsigned char *p = (const unsigned char *)utf8;
	size_t n = 0;

	while (*p && n + 2 <= out_max) {
		uint32_t cp;

		if (p[0] < 0x80) {                          /* ASCII */
			cp = p[0]; p += 1;
		} else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
			cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			p += 2;
		} else if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
			   (p[2] & 0xC0) == 0x80) {         /* кириллица живёт тут */
			cp = ((uint32_t)(p[0] & 0x0F) << 12) |
			     ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			p += 3;
		} else {                                    /* эмодзи и прочее — '?' */
			cp = '?'; p += 1;
		}

		out[n++] = (cp >> 8) & 0xFF;                /* старший байт первым */
		out[n++] = cp & 0xFF;
	}
	return n;
}

/* Есть ли в строке что-то вне ASCII -> нужен UCS-2 */
static bool needs_ucs2(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s >= 0x80)
			return true;
	return false;
}

/* returnResult с USSD-String в UCS-2. Раскладка — зеркально дампу
 * 7-битного ответа libosmocore (эталон из лога):
 *   a2 43 02 01 10 30 3e 02 01 3b 30 39 04 01 0f 04 34 ...
 *   a2 <len> | 02 01 <id> | 30 <len> | 02 01 3b | 30 <len> | 04 01 48 | 04 <N> <UCS-2>
 * Строим с конца: данные -> DCS -> внутр. SEQUENCE -> opCode -> внешн. SEQUENCE
 * -> invokeID -> 0xA2. */
static struct msgb *gsm0480_gen_ussd_resp_ucs2(uint8_t invoke_id, const char *text)
{
	uint8_t ucs2[UCS2_MAX_BYTES];
	size_t ucs2_len;
	struct msgb *msg;
	uint8_t *ptr;

	msg = gsm0480_msgb_alloc_name(__func__);
	if (!msg)
		return NULL;

	ucs2_len = utf8_to_ucs2(text, ucs2, sizeof(ucs2));

	/* data OCTET STRING — правый элемент внутренней SEQUENCE */
	ptr = msgb_put(msg, ucs2_len);
	memcpy(ptr, ucs2, ucs2_len);
	wrap_tl(msg, 0x04);

	/* DCS OCTET STRING — push кладёт слева, поэтому байты в обратном
	 * порядке: в буфере получится 04 01 48 (как у MSC: 04 01 0f) */
	msgb_push(msg, 1)[0] = USSD_DCS_UCS2;
	msgb_push(msg, 1)[0] = 0x01;
	msgb_push(msg, 1)[0] = 0x04;

	/* внутренняя SEQUENCE (USSD-String) */
	wrap_tl(msg, 0x30);

	/* opCode: 02 01 3b — значение внутри TLV */
	wrap_u8(msg, 0x02, GSM0480_OP_CODE_PROCESS_USS_REQ);

	/* внешняя SEQUENCE: opCode + USSD-String */
	wrap_tl(msg, 0x30);

	/* invokeID: 02 01 <id> */
	wrap_u8(msg, 0x02, invoke_id);

	/* returnResult */
	wrap_tl(msg, GSM0480_CTYPE_RETURN_RESULT);

	return msg;
}

/* ==== конец UCS-2 ==== */


/*! send a SS/USSD response to a given imsi/session. */
static int euse_tx_ss(struct osmo_gsup_client *gsupc, const char *imsi, uint32_t session_id,
		      enum osmo_gsup_message_type gsup_msg_type, bool final, struct msgb *ss_msg)
{
	struct osmo_gsup_message resp = {0};
	struct msgb *resp_msg;

	switch (gsup_msg_type) {
	case OSMO_GSUP_MSGT_PROC_SS_REQUEST:
	case OSMO_GSUP_MSGT_PROC_SS_RESULT:
	case OSMO_GSUP_MSGT_PROC_SS_ERROR:
		break;
	default:
		msgb_free(ss_msg);
		return -EINVAL;
	}

	resp.message_type = gsup_msg_type;
	OSMO_STRLCPY_ARRAY(resp.imsi, imsi);
	if (final)
		resp.session_state = OSMO_GSUP_SESSION_STATE_END;
	else
		resp.session_state = OSMO_GSUP_SESSION_STATE_CONTINUE;
	resp.session_id = session_id;
	if (ss_msg) {
		resp.ss_info = msgb_data(ss_msg);
		resp.ss_info_len = msgb_length(ss_msg);
	}

	resp_msg = gsm0480_msgb_alloc_name(__func__);
	OSMO_ASSERT(resp_msg);
	osmo_gsup_encode(resp_msg, &resp);
	msgb_free(ss_msg);
	return osmo_gsup_client_send(gsupc, resp_msg);
}

/*! send a SS/USSD reject to a given IMSI/session. */
static int euse_tx_ussd_reject(struct osmo_gsup_client *gsupc, const char *imsi, uint32_t session_id,
				int invoke_id, uint8_t problem_tag, uint8_t problem_code)
{
	struct msgb *msg = gsm0480_gen_reject(invoke_id, problem_tag, problem_code);
	LOGP(DMAIN, LOGL_NOTICE, "Tx %s/0x%08x: Reject(%d, 0x%02x, 0x%02x)\n", imsi, session_id,
		invoke_id, problem_tag, problem_code);
	OSMO_ASSERT(msg);
	return euse_tx_ss(gsupc, imsi, session_id, OSMO_GSUP_MSGT_PROC_SS_RESULT, true, msg);
}

/*! send a SS/USSD response to a given imsi/session (7-bit or UCS-2). */
static int euse_tx_ussd_resp_7bit(struct osmo_gsup_client *gsupc, const char *imsi, uint32_t session_id,
				  bool final, uint8_t invoke_id, const char *text)
{
	struct msgb *ss_msg;

	/* === UCS-2 === */
	if (needs_ucs2(text))
		ss_msg = gsm0480_gen_ussd_resp_ucs2(invoke_id, text);
	else
		/* encode response; remove L3 header */
		ss_msg = gsm0480_gen_ussd_resp_7bit(invoke_id, text);
	/* === конец UCS-2 === */

	LOGP(DMAIN, LOGL_DEBUG, "Tx %s/0x%08x: USSD Result(%d, %s, '%s')\n", imsi, session_id,
		invoke_id, final ? "END" : "CONTINUE", text);
	LOGP(DMAIN, LOGL_DEBUG, "  facility: %s\n", msgb_hexdump(ss_msg));
	OSMO_ASSERT(ss_msg);
	return euse_tx_ss(gsupc, imsi, session_id, OSMO_GSUP_MSGT_PROC_SS_RESULT, final, ss_msg);
}

static int euse_rx_proc_ss_req(struct osmo_gsup_client *gsupc, const struct osmo_gsup_message *gsup)
{
	char buf[GSM0480_USSD_7BIT_STRING_LEN+1];
	struct ss_request req = {0};

	if (gsup->ss_info && gsup->ss_info_len) {
		if (gsm0480_parse_facility_ie(gsup->ss_info, gsup->ss_info_len, &req)) {
			return euse_tx_ussd_reject(gsupc, gsup->imsi, gsup->session_id, -1,
						   GSM_0480_PROBLEM_CODE_TAG_GENERAL,
						   GSM_0480_GEN_PROB_CODE_BAD_STRUCTURE);
		}
	}

	LOGP(DMAIN, LOGL_INFO, "Rx %s/0x%08x: USSD SessionState=%s, OpCode=%s, '%s'\n", gsup->imsi,
		gsup->session_id, osmo_gsup_session_state_name(gsup->session_state),
		gsm0480_op_code_name(req.opcode), req.ussd_text);

	/* we only handle single-request-response USSD in this demo */
	if (gsup->session_state != OSMO_GSUP_SESSION_STATE_BEGIN) {
		return euse_tx_ussd_reject(gsupc, gsup->imsi, gsup->session_id, req.invoke_id,
					   GSM_0480_PROBLEM_CODE_TAG_GENERAL,
					   GSM_0480_GEN_PROB_CODE_UNRECOGNISED);
	}

	if (!route_ussd((const char *)req.ussd_text, buf, sizeof(buf)))
		snprintf(buf, sizeof(buf), "You sent \"%s\"", req.ussd_text);
	return euse_tx_ussd_resp_7bit(gsupc, gsup->imsi, gsup->session_id, true, req.invoke_id, buf);
}

static int gsupc_read_cb(struct osmo_gsup_client *gsupc, struct msgb *msg)
{
	struct osmo_gsup_message gsup_msg = {0};
	int rc;

	rc = osmo_gsup_decode(msgb_l2(msg), msgb_l2len(msg), &gsup_msg);
	if (rc < 0) {
		LOGP(DMAIN, LOGL_ERROR, "Error decoding GSUP: %s\n", msgb_hexdump(msg));
		return rc;
	}
	DEBUGP(DMAIN, "Rx GSUP %s: %s\n", osmo_gsup_message_type_name(gsup_msg.message_type),
		msgb_hexdump(msg));

	switch (gsup_msg.message_type) {
	case OSMO_GSUP_MSGT_PROC_SS_REQUEST:
	case OSMO_GSUP_MSGT_PROC_SS_RESULT:
		euse_rx_proc_ss_req(gsupc, &gsup_msg);
		break;
	case OSMO_GSUP_MSGT_PROC_SS_ERROR:
		break;
	default:
		LOGP(DMAIN, LOGL_DEBUG, "Unhandled GSUP message type %s\n",
			osmo_gsup_message_type_name(gsup_msg.message_type));
		break;
	}

	msgb_free(msg);
	return 0;
}

static struct log_info_cat default_categories[] = {
	[DMAIN] = {
		.name = "DMAIN",
		.description = "Main Program",
		.enabled = 1, .loglevel = LOGL_DEBUG,
	},
};

static const struct log_info gsup_log_info = {
	.cat = default_categories,
	.num_cat = ARRAY_SIZE(default_categories),
};

static void print_usage(void)
{
	printf("Usage: osmo-euse-demo [hlr-ip [hlr-gsup-port]]\n");
}

int main(int argc, char **argv)
{
	char *server_host = "127.0.0.1";
	uint16_t server_port = OSMO_GSUP_PORT;
	void *ctx = talloc_named_const(NULL, 0, "demo-euse");

	osmo_init_logging2(ctx, &gsup_log_info);

	printf("argc=%d\n", argc);

	if (argc > 1) {
		if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) {
			print_usage();
			exit(0);
		} else
			server_host = argv[1];
	}
	if (argc > 2)
		server_port = atoi(argv[2]);

	g_gc = osmo_gsup_client_create(ctx, "EUSE-foobar", server_host, server_port, gsupc_read_cb, NULL);

	while (1) {
		osmo_select_main(0);
	}

	exit(0);
}
