/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* NoRange v1.0.0 core (pure C11, P10, 0 B static .data/.bss). */
#include "norange.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void norange_reset(norange_state_t *st, int32_t pre_xtal_ppb)
{
	if (!st) return;
	memset(st, 0, sizeof(*st));
	st->pre_xtal_ppb = pre_xtal_ppb;
	st->post_xtal_ppb = pre_xtal_ppb;
	st->nr_ramp_gains[0] = 12;
	st->nr_ramp_gains[1] = 15;
	st->nr_ramp_gains[2] = 17;
}

int norange_on_rar(const softsim_gate_t *g, norange_state_t *st, uint16_t rar_ta)
{
	const int rc = softsim_gate_require_tx(g);
	if (rc != 0) return rc;
	if (!st || rar_ta > 1282U) return -EINVAL;
	st->rar_ta = rar_ta;
	st->current_ta = rar_ta;
	st->oneway_range_m = softsim_ta_to_range_m(rar_ta);
	st->rtt_ns = softsim_ta_to_rtt_ns(rar_ta);
	return 0;
}

int norange_on_ta_ce(const softsim_gate_t *g, norange_state_t *st, uint8_t ta_cmd, float crs_ns)
{
	const int rc = softsim_gate_require_tx(g);
	if (rc != 0) return rc;
	if (!st || ta_cmd > 63U || !isfinite(crs_ns)) return -EINVAL;
	st->current_ta = softsim_apply_ta_cmd(st->current_ta, ta_cmd);
	st->ta_cmd_count++;
	st->oneway_range_m = softsim_ta_to_range_m(st->current_ta) + crs_ns * 0.299792458f;
	st->rtt_ns = softsim_ta_to_rtt_ns(st->current_ta) + 2.0f * crs_ns;
	return 0;
}

int norange_on_xtal(norange_state_t *st, int32_t xtal_ppb, int32_t threshold_ppb)
{
	if (!st || threshold_ppb < 0) return -EINVAL;
	st->post_xtal_ppb = xtal_ppb;
	st->xtal_save_due = (labs((long)(xtal_ppb - st->pre_xtal_ppb)) > (long)threshold_ppb);
	return st->xtal_save_due ? 1 : 0;
}
