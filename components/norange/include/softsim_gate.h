/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Fail-closed runtime SoftSIM TLV gate for opt-in RX/TX builds (0 B static .data/.bss). */
#ifndef SOFTSIM_GATE_H_
#define SOFTSIM_GATE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SOFTSIM_TLV_HEX_LEN 130U

typedef struct {
	uint8_t  imsi_bcd[9];
	uint8_t  iccid_bcd[10];
	uint8_t  opc[16];
	uint8_t  ki[16];
	uint16_t mcc;
	uint16_t mnc;
	uint8_t  mnc_digits;
	bool     armed;
} softsim_gate_t;

/* Decode and validate a 130-hex Onomondo/NoModem TLV (0112..0214..0320..0420..).
 * Returns 0 and arms gate on success; wipes gate and returns -EINVAL on error. */
int softsim_gate_load_hex(softsim_gate_t *g, const char *hex, size_t len);

/* Volatile-zeroize all key material and disarm TX. */
void softsim_gate_clear(softsim_gate_t *g);

/* Fail-closed guard: returns 0 iff armed, else -EACCES. */
int softsim_gate_require_tx(const softsim_gate_t *g);

/* 3GPP TS 36.213 §4.2.3 Timing Advance step (one-way metres and RTT ns). */
static inline float softsim_ta_to_range_m(uint16_t n_ta)
{
	return (float)n_ta * 78.070946f;
}

static inline float softsim_ta_to_rtt_ns(uint16_t n_ta)
{
	return (float)n_ta * 520.833333f;
}

static inline uint16_t softsim_apply_ta_cmd(uint16_t cur_ta, uint8_t ta_cmd)
{
	int32_t next = (int32_t)cur_ta + ((int32_t)ta_cmd - 31);
	if (next < 0) next = 0;
	if (next > 1282) next = 1282;
	return (uint16_t)next;
}

#endif /* SOFTSIM_GATE_H_ */
