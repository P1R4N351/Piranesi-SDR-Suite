/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoRange v1.0.0: SoftSIM-gated LTE/NR two-way TA ranging & crystal drift tracker. */
#ifndef NORANGE_H_
#define NORANGE_H_

#include <stdbool.h>
#include <stdint.h>
#include "softsim_gate.h"

typedef struct {
	uint16_t rar_ta;
	uint16_t current_ta;
	uint32_t ta_cmd_count;
	float    oneway_range_m;
	float    rtt_ns;
	int32_t  pre_xtal_ppb;
	int32_t  post_xtal_ppb;
	bool     xtal_save_due;
	int8_t   nr_ramp_gains[3];
} norange_state_t;

void norange_reset(norange_state_t *st, int32_t pre_xtal_ppb);
int norange_on_rar(const softsim_gate_t *g, norange_state_t *st, uint16_t rar_ta);
int norange_on_ta_ce(const softsim_gate_t *g, norange_state_t *st, uint8_t ta_cmd, float crs_ns);
int norange_on_xtal(norange_state_t *st, int32_t xtal_ppb, int32_t threshold_ppb);

#endif /* NORANGE_H_ */
