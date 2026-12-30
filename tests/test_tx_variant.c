/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Host verification for SoftSIM-gated RX/TX variant (synthetic dummy TLV only). */
#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "softsim_gate.h"
#include "norange.h"

static const char DUMMY_TLV[] =
    "0112080910101000000010"
    "021498000000000000000001"
    "032011111111111111111111111111111111"
    "042022222222222222222222222222222222"
    "050400000000";

static int g_fails;
static void chk(bool ok, const char *msg)
{
    printf("  %-56s %s\n", msg, ok ? "ok" : "FAIL");
    if (!ok) g_fails++;
}
static bool nearf(float a, float b, float tol) { return fabsf(a - b) <= tol; }

int main(void)
{

    softsim_gate_t g = {0};
    norange_state_t st;
    norange_reset(&st, -3646);
    chk(norange_on_rar(&g, &st, 24) == -EACCES, "unarmed gate rejects NoRange RAR");
    chk(softsim_gate_load_hex(&g, DUMMY_TLV, sizeof(DUMMY_TLV) - 1U) == 0, "valid dummy TLV arms gate");
    chk(norange_on_rar(&g, &st, 24) == 0 && nearf(st.oneway_range_m, 1873.70f, 0.2f), "TA=24 -> 1873.7 m");
    chk(norange_on_ta_ce(&g, &st, 30, 0.0f) == 0 && st.current_ta == 23, "TA CE 30 -> TA=23");
    chk(norange_on_xtal(&st, -2460, 500) == 1 && st.xtal_save_due, "-3646 -> -2460 ppb triggers save");
    softsim_gate_clear(&g);
    chk(norange_on_rar(&g, &st, 23) == -EACCES, "clear disarms gate");
    printf("Piranesi-SDR-Suite_TX_VARIANT_TEST fails=%d\n", g_fails);
    return g_fails ? 1 : 0;
}
