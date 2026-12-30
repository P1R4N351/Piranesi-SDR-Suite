/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fail-closed runtime SoftSIM TLV gate implementation (pure C11, P10, 0 B .data/.bss). */
#include "softsim_gate.h"

#include <errno.h>
#include <string.h>

static int hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return (int)(c - '0');
	if (c >= 'a' && c <= 'f') return 10 + (int)(c - 'a');
	if (c >= 'A' && c <= 'F') return 10 + (int)(c - 'A');
	return -1;
}

static int parse_hex_bytes(const char *hex, size_t nbytes, uint8_t *out)
{
	for (size_t i = 0; i < nbytes; i++) {
		const int hi = hex_nibble(hex[2U * i]);
		const int lo = hex_nibble(hex[2U * i + 1U]);
		if (hi < 0 || lo < 0) return -EINVAL;
		out[i] = (uint8_t)((hi << 4) | lo);
	}
	return 0;
}

static int check_tag(const char *hex, size_t off, const char *expect)
{
	for (size_t i = 0; i < 4U; i++) {
		if (hex[off + i] != expect[i]) return -EINVAL;
	}
	return 0;
}

static void wipe_volatile(void *ptr, size_t n)
{
	volatile uint8_t *p = (volatile uint8_t *)ptr;
	for (size_t i = 0; i < n; i++) p[i] = 0U;
}

static int parse_imsi_plmn(const uint8_t imsi[9], uint16_t *mcc, uint16_t *mnc, uint8_t *digits)
{
	const uint8_t d0 = (uint8_t)(imsi[1] >> 4);
	const uint8_t d1 = (uint8_t)(imsi[2] & 0x0FU);
	const uint8_t d2 = (uint8_t)(imsi[2] >> 4);
	const uint8_t d3 = (uint8_t)(imsi[3] & 0x0FU);
	const uint8_t d4 = (uint8_t)(imsi[3] >> 4);
	if (imsi[0] != 0x08U || (imsi[1] & 0x0FU) != 0x09U) return -EINVAL;
	if (d0 > 9U || d1 > 9U || d2 > 9U || d3 > 9U || d4 > 9U) return -EINVAL;
	*mcc = (uint16_t)(d0 * 100U + d1 * 10U + d2);
	*mnc = (uint16_t)(d3 * 10U + d4);
	*digits = 2U;
	return 0;
}

void softsim_gate_clear(softsim_gate_t *g)
{
	if (!g) return;
	wipe_volatile(g, sizeof(*g));
}

int softsim_gate_load_hex(softsim_gate_t *g, const char *hex, size_t len)
{
	if (!g || !hex) return -EINVAL;
	softsim_gate_clear(g);
	if (len != SOFTSIM_TLV_HEX_LEN) return -EINVAL;
	/* Exact TLV framing: 0112(18h) 0214(20h) 0320(32h) 0420(32h) = 118h, plus 0504/tail check. */
	if (check_tag(hex, 0U, "0112") != 0 || check_tag(hex, 22U, "0214") != 0 ||
	    check_tag(hex, 46U, "0320") != 0 || check_tag(hex, 82U, "0420") != 0) {
		return -EINVAL;
	}
	if (parse_hex_bytes(hex + 4U, 9U, g->imsi_bcd) != 0 ||
	    parse_hex_bytes(hex + 26U, 10U, g->iccid_bcd) != 0 ||
	    parse_hex_bytes(hex + 50U, 16U, g->opc) != 0 ||
	    parse_hex_bytes(hex + 86U, 16U, g->ki) != 0) {
		softsim_gate_clear(g);
		return -EINVAL;
	}
	/* Validate remaining trailing TLV bytes are valid hex only. */
	uint8_t tail[6];
	if (parse_hex_bytes(hex + 118U, 6U, tail) != 0) {
		softsim_gate_clear(g);
		return -EINVAL;
	}
	if (parse_imsi_plmn(g->imsi_bcd, &g->mcc, &g->mnc, &g->mnc_digits) != 0) {
		softsim_gate_clear(g);
		return -EINVAL;
	}
	g->armed = true;
	return 0;
}

int softsim_gate_require_tx(const softsim_gate_t *g)
{
	return (g && g->armed) ? 0 : -EACCES;
}
