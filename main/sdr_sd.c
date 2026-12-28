/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* SenseCAP Watcher microSD card support for Piranesi-SDR-Suite v7.0.0.
 * - Latch-before-dir TCA9555 power sequence preserves BSP_PWR_SYSTEM (bit 10).
 * - Parks Himax WE2 CS (GPIO21) HIGH before SPI2_HOST init; pull-up on MISO (GPIO6).
 * - Atomic tmp -> fflush/fsync/fclose -> rename for lossless JSON and NDJSON manifest.
 * - Canary-verified SD app staging into the inactive OTA slot only. */
#include "sdr_sd.h"
#include "sdr_sd_model.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void write_fnum(FILE *fp, float v, int prec)
{
	char b[24];
	(void)sdr_json_finite_or_null(b, sizeof(b), v, prec);
	(void)fputs(b, fp);
}

static void write_farr(FILE *fp, const float *arr, int n, int prec)
{
	(void)fputc('[', fp);
	for (int i = 0; i < n; i++) {
		if (i > 0) (void)fputc(',', fp);
		write_fnum(fp, arr[i], prec);
	}
	(void)fputc(']', fp);
}

static void write_pres_section(FILE *fp, const sdr_run_result_t *res)
{
	const nopres_result_t *p = &res->pres;
	fprintf(fp, ",\"pres\":{\"state\":\"%s\",\"ch\":%u,\"mhz\":%u,\"gain\":%d"
		",\"tri_ok\":%u,\"tri_try\":%u,\"tri_hits\":[%u,%u,%u],\"tri_db\":",
		nopres_state_name(p->state), (unsigned)p->ch, (unsigned)p->mhz, (int)p->gain,
		(unsigned)p->tri_ok, (unsigned)p->tri_try,
		(unsigned)p->tri_hits[0], (unsigned)p->tri_hits[1], (unsigned)p->tri_hits[2]);
	write_farr(fp, p->tri_db, NOPRES_TRI_CH, 2);
	fprintf(fp, ",\"caps_40m\":%" PRIu32 ",\"frames_total\":%" PRIu32
		",\"diag\":[%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 "]"
		",\"n_links\":%u,\"dom_link\":%u,\"dom_frames\":%u,\"dwell_s\":",
		p->caps_40m, p->frames_total,
		p->diag_stf, p->diag_rej_snr, p->diag_rej_grd, p->diag_rej_sm,
		(unsigned)p->n_links,
		(unsigned)p->dom_link, (unsigned)p->dom_frames);
	write_fnum(fp, p->dwell_s, 3);
	(void)fputs(",\"eff_rate_hz\":", fp); write_fnum(fp, p->eff_rate_hz, 2);
	(void)fputs(",\"csi_rms_diff\":", fp); write_fnum(fp, p->csi_rms_diff, 4);
	(void)fputs(",\"amp_cv\":", fp); write_fnum(fp, p->amp_cv, 4);
	(void)fputs(",\"eigen_ratio\":", fp); write_fnum(fp, p->eigen_ratio, 4);
	(void)fputs(",\"corr_drop\":", fp); write_fnum(fp, p->corr_drop, 4);
	(void)fputs(",\"resp_hz\":", fp); write_fnum(fp, p->resp_hz, 3);
	(void)fputs(",\"resp_bpm\":", fp); write_fnum(fp, p->resp_bpm, 2);
	(void)fputs(",\"resp_snr_db\":", fp); write_fnum(fp, p->resp_snr_db, 2);
	(void)fputs(",\"resp_fap\":", fp); write_fnum(fp, p->resp_fap, 5);
	(void)fputs(",\"hr_hz\":", fp); write_fnum(fp, p->hr_hz, 3);
	(void)fputs(",\"hr_bpm\":", fp); write_fnum(fp, p->hr_bpm, 2);
	(void)fputs(",\"hr_snr_db\":", fp); write_fnum(fp, p->hr_snr_db, 2);
	(void)fputs(",\"hr_fap\":", fp); write_fnum(fp, p->hr_fap, 5);
	(void)fputs(",\"mot_hz\":", fp); write_fnum(fp, p->mot_hz, 3);
	(void)fputs(",\"mot_snr_db\":", fp); write_fnum(fp, p->mot_snr_db, 2);
	(void)fputs(",\"links\":[", fp);
	int lk_out = 0;
	for (int l = 0; l < NOPRES_MAX_LINKS; l++) {
		if (!p->links[l].active) continue;
		fprintf(fp, "%s{\"id\":%d,\"frames\":%u,\"cfo_ppm\":", lk_out ? "," : "", l,
			(unsigned)p->links[l].frames);
		write_fnum(fp, p->links[l].cfo_ppm, 2);
		(void)fputs(",\"snr_db\":", fp); write_fnum(fp, p->links[l].snr_db_avg, 2);
		(void)fputc('}', fp);
		lk_out++;
	}
	(void)fputs("],\"h_mag_52\":", fp); write_farr(fp, p->h_mag_52, NOPRES_SUBCARRIERS, 4);
	(void)fputs(",\"h_std_52\":", fp); write_farr(fp, p->h_std_52, NOPRES_SUBCARRIERS, 4);
	(void)fputs(",\"psd_ls\":", fp); write_farr(fp, p->psd_ls, NOPRES_PSD_BINS, 3);
	(void)fputs(",\"ts_s\":", fp); write_farr(fp, p->ts_s, (int)p->n_series, 3);
	(void)fputs(",\"y_pca1\":", fp); write_farr(fp, p->y_pca1, (int)p->n_series, 4);
	(void)fputc('}', fp);
}

void sdr_dump_pres_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"12.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_pres_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

static void write_dect_section(FILE *fp, const sdr_run_result_t *res)
{
	const nodect_run_result_t *d = &res->dect;
	const int nch = d->band_eu ? (int)NODECT_NUM_CH_EU : (int)NODECT_NUM_CH_US;
	fprintf(fp, ",\"dect\":{\"band\":\"%s\",\"g\":%d,\"c16\":%u,\"c40\":%u,\"lkc\":%u"
		",\"sync\":%" PRIu32 ",\"crc\":%" PRIu32 ",\"rfp\":%" PRIu32 ",\"pp\":%" PRIu32
		",\"jit_us\":",
		d->band_eu ? "EU" : "US6", (int)d->gain, (unsigned)d->caps_16m,
		(unsigned)d->caps_40m, (unsigned)d->lock_caps,
		d->sync_hits, d->crc_ok, d->rfp_crc, d->pp_crc);
	write_fnum(fp, d->frame_jitter_us, 2);
	(void)fputs(",\"ch_db\":", fp); write_farr(fp, d->ch_db, nch, 2);
	(void)fputs(",\"ch_pk_db\":", fp); write_farr(fp, d->ch_pk_db, nch, 2);
	(void)fputs(",\"ch_bursts\":[", fp);
	for (int i = 0; i < nch; i++) fprintf(fp, "%s%u", i ? "," : "", (unsigned)d->ch_bursts[i]);
	(void)fputs("],\"ch_sync\":[", fp);
	for (int i = 0; i < nch; i++) fprintf(fp, "%s%u", i ? "," : "", (unsigned)d->ch_sync[i]);
	(void)fputs("],\"ch_crc\":[", fp);
	for (int i = 0; i < nch; i++) fprintf(fp, "%s%u", i ? "," : "", (unsigned)d->ch_crc[i]);
	(void)fputs("],\"ta\":[", fp);
	for (int i = 0; i < 8; i++) fprintf(fp, "%s%" PRIu32, i ? "," : "", d->ta_counts[i]);
	fprintf(fp, "],\"qt\":{\"valid\":%s,\"sn\":%u,\"cn\":%u,\"pscn\":%u,\"mask\":%u},\"clusters\":[",
		d->qt_valid ? "true" : "false", (unsigned)d->qt_sn, (unsigned)d->qt_cn,
		(unsigned)d->qt_pscn, (unsigned)d->qt_carriers);
	for (uint8_t i = 0u; i < d->n_clusters; i++) {
		const nodect_cluster_t *cl = &d->clusters[i];
		fprintf(fp, "%s{\"id\":\"0x%04x\",\"ari\":%u,\"ch\":%u,\"n\":%u,\"snr\":",
			i ? "," : "", (unsigned)cl->rfpi_hash16, (unsigned)cl->ari_class,
			(unsigned)cl->ch, (unsigned)cl->frames);
		write_fnum(fp, cl->snr_db, 2);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, cl->cfo_hz, 0);
		(void)fputs(",\"dev\":", fp); write_fnum(fp, cl->dev_khz, 1);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"frames\":[", fp);
	for (uint8_t i = 0u; i < d->n_frames; i++) {
		const nodect_frame_t *fr = &d->frames[i];
		fprintf(fp, "%s{\"ch\":%u,\"rfp\":%s,\"dum\":%s,\"ta\":\"%s\",\"id\":\"0x%04x\",\"rho\":",
			i ? "," : "", (unsigned)fr->ch, fr->is_rfp ? "true" : "false",
			fr->is_dummy ? "true" : "false", nodect_ta_name(fr->ta),
			(unsigned)fr->rfpi_hash16);
		write_fnum(fp, fr->sync_rho, 3);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, fr->snr_db, 2);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, fr->cfo_hz, 0);
		(void)fputs(",\"dev\":", fp); write_fnum(fp, fr->dev_khz, 1);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

void sdr_dump_dect_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"12.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_dect_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

static void write_btcl_section(FILE *fp, const sdr_run_result_t *res)
{
	const nobtcl_run_result_t *b = &res->btcl;
	fprintf(fp, ",\"btcl\":{\"g\":%d,\"c80\":%u,\"sp\":%u,\"c40\":%u"
		",\"ac\":%" PRIu32 ",\"giac\":%" PRIu32 ",\"liac\":%" PRIu32
		",\"br\":%" PRIu32 ",\"edr\":%" PRIu32 ",\"id\":%" PRIu32
		",\"odd\":%" PRIu32 ",\"even\":%" PRIu32 ",\"ch_db\":",
		(int)b->gain, (unsigned)b->caps_80m, (unsigned)b->span80_ok,
		(unsigned)b->caps_40m, b->ac_hits, b->giac_hits, b->liac_hits,
		b->br_hits, b->edr_hits, b->id_hits, b->odd_bursts, b->even_bursts);
	write_farr(fp, b->ch_db, (int)NOBTCL_NUM_CH, 1);
	(void)fputs(",\"ch_bursts\":[", fp);
	for (uint32_t i = 0u; i < NOBTCL_NUM_CH; i++) {
		fprintf(fp, "%s%u", i ? "," : "", (unsigned)b->ch_bursts[i]);
	}
	(void)fputs("],\"ch_ac\":[", fp);
	for (uint32_t i = 0u; i < NOBTCL_NUM_CH; i++) {
		fprintf(fp, "%s%u", i ? "," : "", (unsigned)b->ch_ac[i]);
	}
	(void)fputs("],\"pkts\":[", fp);
	for (uint8_t i = 0u; i < b->n_pkts; i++) {
		const nobtcl_pkt_t *p = &b->pkts[i];
		fprintf(fp, "%s{\"ch\":%u,\"kind\":%u,\"cls\":\"%s\",\"fec\":%u,\"err\":%u,\"h16\":\"0x%04x\",\"snr\":",
			i ? "," : "", (unsigned)p->ch, (unsigned)p->kind,
			nobtcl_cls_name(p->cls), (unsigned)p->fec_ok, (unsigned)p->bit_errs,
			(unsigned)p->piconet_hash16);
		write_fnum(fp, p->snr_db, 1);
		(void)fputs(",\"cfo_ppm\":", fp); write_fnum(fp, p->cfo_ppm, 2);
		(void)fputs(",\"h\":", fp); write_fnum(fp, p->mod_h, 3);
		(void)fputs(",\"pv\":", fp); write_fnum(fp, p->pay_var, 3);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"hops\":[", fp);
	for (uint8_t i = 0u; i < b->n_hops; i++) {
		const nobtcl_hop_pair_t *h = &b->hops[i];
		fprintf(fp, "%s{\"a\":%u,\"b\":%u,\"cls\":\"%s\",\"h16\":\"0x%04x\",\"dt_us\":",
			i ? "," : "", (unsigned)h->ch_a, (unsigned)h->ch_b,
			nobtcl_cls_name(h->cls), (unsigned)h->piconet_hash16);
		write_fnum(fp, h->dt_us, 1);
		(void)fputs(",\"cfo_ppm\":", fp); write_fnum(fp, h->cfo_ppm, 2);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_gsm_section(FILE *fp, const sdr_run_result_t *res)
{
	const nogsm_run_result_t *g = &res->gsm;
	fprintf(fp, ",\"gsm\":{\"band\":\"%s\",\"g\":%d,\"n_ch\":%u,\"c16\":%u"
		",\"sc\":%u,\"fc\":%" PRIu32 ",\"sy\":%" PRIu32 ",\"ok\":%" PRIu32
		",\"ch_db\":[",
		g->band_dcs ? "DCS1800" : "PCS1900", (int)g->gain, (unsigned)g->n_ch,
		(unsigned)g->caps_16m, (unsigned)g->sch_caps,
		g->fcch_hits, g->sch_sync, g->sch_ok);
	for (uint16_t i = 0u; i < g->n_ch && i < SDR_GSM_MAX_CH; i++) {
		fprintf(fp, "%s%.1f", i ? "," : "", (double)g->ch_db10[i] * 0.1);
	}
	(void)fputs("],\"ch_fcch\":[", fp);
	for (uint16_t i = 0u; i < g->n_ch && i < SDR_GSM_MAX_CH; i++) {
		fprintf(fp, "%s%u", i ? "," : "", (unsigned)g->ch_fcch[i]);
	}
	(void)fputs("],\"peaks\":[", fp);
	for (uint8_t i = 0u; i < g->n_peaks; i++) {
		const nogsm_peak_t *p = &g->peaks[i];
		fprintf(fp, "%s{\"a\":%u,\"db\":%.1f,\"pr\":%.1f,\"rho\":",
			i ? "," : "", (unsigned)p->arfcn,
			(double)p->db10 * 0.1, (double)p->prom10 * 0.1);
		write_fnum(fp, p->best_rho, 3);
		(void)fputs(",\"hz\":", fp); write_fnum(fp, p->best_hz, 0);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"cells\":[", fp);
	for (uint8_t i = 0u; i < g->n_cells; i++) {
		const nogsm_cell_t *c = &g->cells[i];
		fprintf(fp, "%s{\"a\":%u,\"fc\":%u,\"sy\":%u,\"ok\":%u,\"ncc\":%u,\"bcc\":%u,"
			"\"bsic\":%u,\"fn\":%" PRIu32 ",\"cfo\":",
			i ? "," : "", (unsigned)c->arfcn, (unsigned)c->from_fcch,
			(unsigned)c->sync_found, (unsigned)c->crc_ok,
			(unsigned)c->ncc, (unsigned)c->bcc, (unsigned)c->bsic, c->fn);
		write_fnum(fp, c->cfo_hz, 1);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, c->snr_db, 2);
		(void)fputs(",\"rho\":", fp); write_fnum(fp, c->rho, 3);
		(void)fputs(",\"cir\":", fp); write_farr(fp, c->cir_db, 5, 1);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_nbiot_section(FILE *fp, const sdr_run_result_t *res)
{
	const nonbiot_run_result_t *nb = &res->nbiot;
	fprintf(fp, ",\"nbiot\":{\"band\":%u,\"g\":%d,\"n_wins\":%u,\"n_bins\":%u"
		",\"c16\":%u,\"nb\":%u,\"np\":%" PRIu32 ",\"ns\":%" PRIu32 ",\"ok\":%" PRIu32
		",\"max_ra\":",
		(unsigned)nb->band_id, (int)nb->gain, (unsigned)nb->n_wins, (unsigned)nb->n_bins,
		(unsigned)nb->caps_16m, (unsigned)nb->nb_caps,
		nb->npss_hits, nb->nsss_hits, nb->mib_ok);
	write_fnum(fp, nb->max_rho_a, 3);
	(void)fputs(",\"max_rz\":", fp); write_fnum(fp, nb->max_rho_z, 3);
	(void)fputs(",\"nb_ra\":", fp); write_fnum(fp, nb->nb_max_ra, 3);
	(void)fputs(",\"nb_mf\":", fp); write_fnum(fp, nb->nb_max_mf, 3);
	(void)fputs(",\"wins\":[", fp);
	for (uint8_t i = 0u; i < nb->n_wins && i < SDR_NBIOT_MAX_WINS; i++) {
		fprintf(fp, "%s%" PRIu32, i ? "," : "", nb->win_lo_khz[i]);
	}
	(void)fputs("],\"ch_db\":[", fp);
	for (uint16_t i = 0u; i < nb->n_bins && i < SDR_NBIOT_MAX_BINS; i++) {
		fprintf(fp, "%s%.1f", i ? "," : "", (double)nb->ch_db10[i] * 0.1);
	}
	(void)fputs("],\"cands\":[", fp);
	for (uint8_t i = 0u; i < nb->n_cands; i++) {
		const nonbiot_cand_t *c = &nb->cands[i];
		fprintf(fp, "%s{\"f\":%" PRIu32 ",\"ra\":", i ? "," : "", c->f_khz);
		write_fnum(fp, c->rho_auto, 3);
		(void)fputs(",\"rz\":", fp); write_fnum(fp, c->rho_zc, 3);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, c->snr_db, 1);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, c->cfo_hz, 0);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"cells\":[", fp);
	for (uint8_t i = 0u; i < nb->n_cells; i++) {
		const nonbiot_cell_t *c = &nb->cells[i];
		fprintf(fp, "%s{\"f\":%" PRIu32 ",\"lk\":%u,\"ns\":%u,\"ok\":%u,"
			"\"pci\":%u,\"nf8\":%u,\"p\":%u,\"r14\":%u,\"sfn\":%u,"
			"\"hsfn\":%u,\"sib1\":%u,\"tag\":%u,\"ab\":%u,\"op\":%u,\"opp\":%u,\"rn\":",
			i ? "," : "", c->f_khz, (unsigned)c->npss_locked, (unsigned)c->nsss_found,
			(unsigned)c->mib_ok, (unsigned)c->ncell_id, (unsigned)c->nf_mod8,
			(unsigned)c->ports, (unsigned)c->rel14, (unsigned)c->sfn,
			(unsigned)c->hyper_sfn, (unsigned)c->sched_sib1, (unsigned)c->sys_info_tag,
			(unsigned)c->ab_enabled, (unsigned)c->op_mode, (unsigned)c->op_param);
		write_fnum(fp, c->rho_nsss, 3);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, c->snr_db, 1);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, c->cfo_hz, 0);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_wifi6_section(FILE *fp, const sdr_run_result_t *res)
{
	const nowifi6_run_result_t *w = &res->wifi6;
	fprintf(fp, ",\"wifi6\":{\"req_ch\":%u,\"g\":%d,\"c80\":%u,\"c40\":%u,\"sp80\":%u"
		",\"stf\":%" PRIu32 ",\"lsig\":%" PRIu32 ",\"legacy\":%" PRIu32
		",\"ht\":%" PRIu32 ",\"he\":%" PRIu32 ",\"su\":%" PRIu32 ",\"ersu\":%" PRIu32
		",\"mu\":%" PRIu32 ",\"tb\":%" PRIu32 ",\"ltf\":%" PRIu32 ",\"tri_db\":[",
		(unsigned)w->req_ch, (int)w->gain, (unsigned)w->c80, (unsigned)w->c40,
		(unsigned)w->span80_ok, w->stf_hits, w->lsig_ok, w->legacy_ok,
		w->ht_ok, w->he_ok, w->he_su, w->he_ersu, w->he_mu, w->he_tb, w->he_ltf_ok);
	for (int c = 0; c < 3; c++) {
		fprintf(fp, "%s%.1f", c ? "," : "", (double)w->tri_db10[c] * 0.1);
	}
	fprintf(fp, "],\"ch_cnt\":[%u,%u,%u],\"ch_he\":[%u,%u,%u],\"mcs\":[",
		(unsigned)w->ch_cnt[0], (unsigned)w->ch_cnt[1], (unsigned)w->ch_cnt[2],
		(unsigned)w->ch_he[0], (unsigned)w->ch_he[1], (unsigned)w->ch_he[2]);
	for (int m = 0; m < 12; m++) {
		fprintf(fp, "%s%u", m ? "," : "", (unsigned)w->mcs_hist[m]);
	}
	(void)fputs("],\"colors\":[", fp);
	int nc = 0;
	for (int c = 0; c < 64; c++) {
		if (w->bss_color_cnt[c] > 0u) {
			fprintf(fp, "%s[%d,%u]", nc ? "," : "", c, (unsigned)w->bss_color_cnt[c]);
			nc++;
		}
	}
	(void)fputs("],\"frames\":[", fp);
	for (uint8_t i = 0u; i < w->n_frames; i++) {
		const nowifi6_frame_t *f = &w->frames[i];
		fprintf(fp, "%s{\"ch\":%u,\"w80\":%u,\"fmt\":%u,\"r\":%u,\"bw\":%u,"
			"\"gi\":%u,\"ns\":%u,\"col\":%u,\"ul\":%u,\"ld\":%u,\"st\":%u,"
			"\"bf\":%u,\"tx\":%u,\"len\":%u,\"ltf\":%u,\"snr\":",
			i ? "," : "", (unsigned)f->ch, (unsigned)f->is_80m, (unsigned)f->fmt,
			(unsigned)f->rate_or_mcs, (unsigned)f->bw_code, (unsigned)f->gi_ltf,
			(unsigned)f->nsts, (unsigned)f->bss_color, (unsigned)f->ul_dl,
			(unsigned)f->ldpc, (unsigned)f->stbc, (unsigned)f->txbf,
			(unsigned)f->txop, (unsigned)f->length, (unsigned)f->he_ltf_ok);
		write_fnum(fp, f->snr_db, 1);
		(void)fputs(",\"ppm\":", fp); write_fnum(fp, f->cfo_ppm, 2);
		(void)fputs(",\"lsnr\":", fp); write_fnum(fp, f->he_ltf_snr_db, 1);
		(void)fputs(",\"tau\":", fp); write_fnum(fp, f->tau_rms_ns, 1);
		(void)fputs(",\"rl\":", fp); write_fnum(fp, f->rho_rlsig, 3);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_umts_section(FILE *fp, const sdr_run_result_t *res)
{
	const noumts_run_result_t *u = &res->umts;
	fprintf(fp, ",\"umts\":{\"b\":%u,\"g\":%d,\"c16\":%u,\"sc\":%u"
		",\"psch\":%" PRIu32 ",\"ssch\":%" PRIu32 ",\"cpich\":%" PRIu32
		",\"bch_try\":%" PRIu32 ",\"bch_ok\":%" PRIu32 ",\"max_p\":",
		(unsigned)u->band_id, (int)u->gain, (unsigned)u->caps_16m, (unsigned)u->scans,
		u->psch_hits, u->ssch_hits, u->cpich_locks, u->bch_tries, u->bch_ok);
	write_fnum(fp, u->max_psch_db, 1);
	fprintf(fp, ",\"f0\":%" PRIu32 ",\"step\":%u,\"ch_db\":[",
		u->f0_khz, (unsigned)u->step_khz);
	for (uint16_t i = 0u; i < u->n_bins && i < SDR_UMTS_MAX_BINS; i++) {
		fprintf(fp, "%s%.1f", i ? "," : "", (double)u->ch_db10[i] * 0.1);
	}
	(void)fputs("],\"cells\":[", fp);
	for (uint8_t i = 0u; i < u->n_cells && i < SDR_UMTS_MAX_CELLS; i++) {
		const noumts_cell_t *c = &u->cells[i];
		fprintf(fp, "%s{\"f\":%" PRIu32 ",\"ua\":%u,\"psc\":%u,\"grp\":%u,"
			"\"s0\":%u,\"sc\":%u,\"sttd\":%u,\"bch\":%u,\"rx\":%u,\"sfn\":%u,\"psnr\":",
			i ? "," : "", c->rf_khz, (unsigned)c->uarfcn, (unsigned)c->psc,
			(unsigned)c->code_group, (unsigned)c->slot_idx, (unsigned)c->slot_chip,
			(unsigned)c->sttd, (unsigned)c->bch_ok, (unsigned)c->bch_slots_rx,
			(unsigned)c->sfn);
		write_fnum(fp, c->psch_snr_db, 1);
		(void)fputs(",\"ss\":", fp); write_fnum(fp, c->ssch_score, 0);
		(void)fputs(",\"ecio\":", fp); write_fnum(fp, c->ec_io_db, 1);
		(void)fputs(",\"csnr\":", fp); write_fnum(fp, c->cpich_snr_db, 1);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, c->cfo_hz, 0);
		(void)fputs(",\"ppm\":", fp); write_fnum(fp, c->cfo_ppm, 2);
		(void)fputs(",\"tau\":", fp); write_fnum(fp, c->tau_rms_ns, 1);
		(void)fputs(",\"cir\":", fp); write_farr(fp, c->cir_db, NOUMTS_CIR_TAPS, 1);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_otdoa_section(FILE *fp, const sdr_run_result_t *res)
{
	const nootdoa_run_result_t *o = &res->otdoa;
	fprintf(fp, ",\"otdoa\":{\"b\":%u,\"g\":%d,\"ppb\":%" PRId32
		",\"c16\":%u,\"sc\":%u,\"sic\":%" PRIu32 ",\"prs\":%" PRIu32
		",\"ctrl_sc\":%u,\"ctrl_fc\":%u,\"ctrl_mr\":",
		(unsigned)o->band_id, (int)o->gain, o->xtal_ppb,
		(unsigned)o->caps_16m, (unsigned)o->scans, o->sic_unmasked, o->prs_hits,
		(unsigned)o->ctrl_scans, (unsigned)o->ctrl_false_cells);
	write_fnum(fp, o->ctrl_max_rho, 3);
	(void)fputs(",\"mp\":", fp); write_fnum(fp, o->max_pss_rho, 3);
	(void)fputs(",\"msnr\":", fp); write_fnum(fp, o->max_crs_snr_db, 1);
	(void)fputs(",\"cells\":[", fp);
	for (uint8_t i = 0u; i < o->n_cells && i < SDR_OTDOA_MAX_CELLS; i++) {
		const nootdoa_cell_t *c = &o->cells[i];
		fprintf(fp, "%s{\"f\":%" PRIu32 ",\"ea\":%" PRIu32 ",\"pci\":%u"
			",\"n2\":%u,\"n1\":%u,\"tdd\":%u,\"sf\":%u,\"p\":%u,\"prs\":%u,\"toa\":",
			i ? "," : "", c->rf_khz, c->earfcn, (unsigned)c->pci,
			(unsigned)c->nid2, (unsigned)c->nid1, (unsigned)c->is_tdd,
			(unsigned)c->subframe, (unsigned)c->pass_idx, (unsigned)c->prs_detected);
		write_fnum(fp, c->toa_ns, 1);
		(void)fputs(",\"rstd\":", fp); write_fnum(fp, c->rstd_ns, 1);
		(void)fputs(",\"dm\":", fp); write_fnum(fp, c->range_diff_m, 2);
		(void)fputs(",\"rho\":", fp); write_fnum(fp, c->pss_rho, 3);
		(void)fputs(",\"sr\":", fp); write_fnum(fp, c->sss_ratio, 2);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, c->crs_snr_db, 1);
		(void)fputs(",\"rsrp\":", fp); write_fnum(fp, c->crs_rsrp_rel_db, 1);
		(void)fputs(",\"sic\":", fp); write_fnum(fp, c->sic_cancel_db, 1);
		(void)fputs(",\"cfo\":", fp); write_fnum(fp, c->cfo_hz, 0);
		(void)fputs(",\"ppb\":", fp); write_fnum(fp, c->cfo_ppb, 0);
		(void)fputs(",\"tau\":", fp); write_fnum(fp, c->tau_rms_ns, 1);
		(void)fputs(",\"psnr\":", fp); write_fnum(fp, c->prs_snr_db, 1);
		(void)fputs(",\"pdp\":", fp); write_farr(fp, c->pdp_db, NOOTDOA_PDP_TAPS, 1);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"xband\":[", fp);
	for (uint8_t i = 0u; i < o->n_xband && i < SDR_OTDOA_MAX_XBAND; i++) {
		const nootdoa_xband_pair_t *x = &o->xband[i];
		fprintf(fp, "%s{\"fa\":%" PRIu32 ",\"fb\":%" PRIu32 ",\"pa\":%u,\"pb\":%u"
			",\"ta\":%u,\"tb\":%u,\"n\":%u,\"rstd\":",
			i ? "," : "", x->rf_a_khz, x->rf_b_khz, (unsigned)x->pci_a,
			(unsigned)x->pci_b, (unsigned)x->tdd_a, (unsigned)x->tdd_b, (unsigned)x->n_trials);
		write_fnum(fp, x->rstd_ns, 1);
		(void)fputs(",\"std\":", fp); write_fnum(fp, x->rstd_std_ns, 1);
		(void)fputs(",\"dm\":", fp); write_fnum(fp, x->range_diff_m, 2);
		(void)fputs(",\"bclos\":", fp); write_fnum(fp, x->best_closure_ns, 1);
		(void)fputs(",\"mclos\":", fp); write_fnum(fp, x->mean_closure_ns, 1);
		(void)fputs(",\"bms\":", fp); write_fnum(fp, x->bracket_ms, 2);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

void sdr_dump_otdoa_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"" SDR_FIRMWARE_VERSION "\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_otdoa_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

void sdr_dump_umts_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"14.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_umts_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

void sdr_dump_wifi6_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"13.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_wifi6_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

void sdr_dump_nbiot_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"13.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_nbiot_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

void sdr_dump_gsm_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"12.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_gsm_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

void sdr_dump_btcl_json(const sdr_run_result_t *res, const char *app_name, FILE *fp)
{
	if (!res || !fp) return;
	fprintf(fp, "{\"v\":\"12.0.0\",\"app\":\"%s\"", app_name ? app_name : "piranesi-sdr");
	write_btcl_section(fp, res);
	(void)fputs("}\n", fp);
	(void)fflush(fp);
}

#if defined(SDR_BOARD_WATCHER) && SDR_BOARD_WATCHER

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"

#define W_I2C_SDA       GPIO_NUM_47
#define W_I2C_SCL       GPIO_NUM_48
#define W_SPI2_SCLK     GPIO_NUM_4
#define W_SPI2_MOSI     GPIO_NUM_5
#define W_SPI2_MISO     GPIO_NUM_6
#define W_WE2_CS        GPIO_NUM_21
#define W_SD_CS         GPIO_NUM_46

static bool g_sd_mounted;
static bool g_spi2_inited;
static sdmmc_card_t *g_sd_card;

static bool tca_read16(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t *out)
{
	uint8_t rx[2] = { 0 };
	if (i2c_master_transmit_receive(dev, &reg, 1u, rx, 2u, 200) != ESP_OK) return false;
	*out = (uint16_t)rx[0] | (uint16_t)((uint16_t)rx[1] << 8);
	return true;
}

static bool tca_write16(i2c_master_dev_handle_t dev, uint8_t reg, uint16_t val)
{
	uint8_t tx[3] = { reg, (uint8_t)(val & 0xFFu), (uint8_t)((val >> 8) & 0xFFu) };
	return i2c_master_transmit(dev, tx, 3u, 200) == ESP_OK;
}

static bool watcher_power_sd_latch(bool *det_inserted)
{
	i2c_master_bus_config_t bcfg = {
		.i2c_port = I2C_NUM_0,
		.sda_io_num = W_I2C_SDA,
		.scl_io_num = W_I2C_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags = { .enable_internal_pullup = 1 },
	};
	i2c_master_bus_handle_t bus = NULL;
	if (i2c_new_master_bus(&bcfg, &bus) != ESP_OK) return false;
	i2c_device_config_t dcfg = {
		.dev_addr_length = I2C_ADDR_BIT_LEN_7,
		.device_address = SDR_TCA9555_ADDR,
		.scl_speed_hz = 400000,
	};
	i2c_master_dev_handle_t dev = NULL;
	bool ok = (i2c_master_bus_add_device(bus, &dcfg, &dev) == ESP_OK);
	uint16_t cur_out = 0u, cur_dir = 0u, in_reg = 0xFFFFu;
	uint16_t new_out = 0u, new_dir = 0u;
	if (ok) ok = tca_read16(dev, SDR_TCA9555_REG_OUTPUT, &cur_out) &&
		     tca_read16(dev, SDR_TCA9555_REG_DIR, &cur_dir);
	if (ok) {
		sdr_tca9555_latch_plan(cur_out, cur_dir, &new_out, &new_dir);
		/* CRITICAL: write OUTPUT before DIR so BSP_PWR_SYSTEM never dips LOW. */
		ok = tca_write16(dev, SDR_TCA9555_REG_OUTPUT, new_out) &&
		     tca_write16(dev, SDR_TCA9555_REG_DIR, new_dir);
	}
	if (ok && tca_read16(dev, SDR_TCA9555_REG_INPUT, &in_reg) && det_inserted) {
		*det_inserted = ((in_reg & SDR_EXP_BIT_SD_DET) == 0u);
	}
	if (dev) (void)i2c_master_bus_rm_device(dev);
	(void)i2c_del_master_bus(bus);
	return ok;
}

static bool ensure_dir(const char *path)
{
	struct stat st = { 0 };
	if (stat(path, &st) == 0) return S_ISDIR(st.st_mode);
	return mkdir(path, 0755) == 0;
}

static bool park_we2_and_init_spi2(void)
{
	gpio_config_t we2 = {
		.pin_bit_mask = (1ULL << W_WE2_CS),
		.mode = GPIO_MODE_OUTPUT,
		.pull_up_en = GPIO_PULLUP_ENABLE,
		.pull_down_en = GPIO_PULLDOWN_DISABLE,
		.intr_type = GPIO_INTR_DISABLE,
	};
	if (gpio_config(&we2) != ESP_OK || gpio_set_level(W_WE2_CS, 1) != ESP_OK) return false;
	(void)gpio_set_pull_mode(W_SPI2_MISO, GPIO_PULLUP_ONLY);
	if (g_spi2_inited) return true;
	spi_bus_config_t scfg = {
		.mosi_io_num = W_SPI2_MOSI,
		.miso_io_num = W_SPI2_MISO,
		.sclk_io_num = W_SPI2_SCLK,
		.quadwp_io_num = -1,
		.quadhd_io_num = -1,
		.max_transfer_sz = 4095,
	};
	if (spi_bus_initialize(SPI2_HOST, &scfg, SPI_DMA_CH_AUTO) != ESP_OK) return false;
	g_spi2_inited = true;
	return true;
}

bool sdr_sd_mount(void)
{
	if (g_sd_mounted) return true;
	bool det = true;
	const bool pwr_ok = watcher_power_sd_latch(&det);
	if (!pwr_ok) {
		printf("[SD] TCA9555 latch failed; skipping mount\n");
		return false;
	}
	if (!det) {
		printf("[SD] no card detected (DET high)\n");
		return false;
	}
	if (!park_we2_and_init_spi2()) {
		printf("[SD] SPI2 init failed\n");
		return false;
	}
	sdmmc_host_t host = SDSPI_HOST_DEFAULT();
	host.slot = SPI2_HOST;
	host.max_freq_khz = 10000;
	sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
	slot.gpio_cs = W_SD_CS;
	slot.host_id = SPI2_HOST;
	esp_vfs_fat_sdmmc_mount_config_t mcfg = {
		.format_if_mount_failed = false,
		.max_files = 4,
		.allocation_unit_size = 0,
	};
	esp_err_t err = ESP_FAIL;
	for (int att = 0; att < 3 && err != ESP_OK; att++) {
		if (att > 0) vTaskDelay(pdMS_TO_TICKS(300));
		err = esp_vfs_fat_sdspi_mount(SDR_SD_MOUNT_POINT, &host, &slot, &mcfg, &g_sd_card);
	}
	if (err != ESP_OK) {
		printf("[SD] mount failed: %s\n", esp_err_to_name(err));
		return false;
	}
	g_sd_mounted = true;
	(void)ensure_dir(SDR_SD_ROOT_DIR);
	(void)ensure_dir(SDR_SD_DATA_DIR);
	(void)ensure_dir(SDR_SD_APPS_DIR);
	const uint64_t mb = ((uint64_t)g_sd_card->csd.capacity * g_sd_card->csd.sector_size) / (1024ULL * 1024ULL);
	printf("[SD] mounted %llu MB at %s\n", (unsigned long long)mb, SDR_SD_MOUNT_POINT);
	return true;
}

bool sdr_sd_is_mounted(void)
{
	return g_sd_mounted;
}

void sdr_sd_unmount(void)
{
	if (!g_sd_mounted) return;
	(void)esp_vfs_fat_sdcard_unmount(SDR_SD_MOUNT_POINT, g_sd_card);
	g_sd_card = NULL;
	g_sd_mounted = false;
	if (g_spi2_inited) {
		(void)spi_bus_free(SPI2_HOST);
		g_spi2_inited = false;
	}
}

static void write_ble_section(FILE *fp, const sdr_run_result_t *res)
{
	fprintf(fp, ",\"ble\":{\"c80\":%u,\"sp\":%u,\"c40\":%u,\"m1\":%" PRIu32
		",\"m2\":%" PRIu32 ",\"dh\":%" PRIu32 ",\"adv\":%" PRIu32
		",\"aux\":%" PRIu32 ",\"g\":%d,\"db_logical_0_39\":[",
		(unsigned)res->ble_c80, (unsigned)res->ble_span80_ok, (unsigned)res->ble_c40,
		res->ble_crc1m, res->ble_crc2m, res->ble_dhop, res->ble_adv, res->ble_aux,
		(int)res->ble_gain);
	for (uint32_t i = 0u; i < NOBLE_NUM_CH; i++) {
		fprintf(fp, "%s%d", i ? "," : "", (int)res->ble_ch_db[i]);
	}
	(void)fputs("],\"hits_logical_0_39\":[", fp);
	for (uint32_t i = 0u; i < NOBLE_NUM_CH; i++) {
		fprintf(fp, "%s%u", i ? "," : "", (unsigned)res->ble_ch_hits[i]);
	}
	(void)fputs("],\"pkts\":[", fp);
	for (uint8_t i = 0u; i < res->ble_pkt_n; i++) {
		const noble_pkt_t *p = &res->ble_pkts[i];
		fprintf(fp, "%s{\"rf\":%u,\"ch\":%u,\"phy\":%u,\"type\":%u,\"len\":%u,\"t_us\":",
			i ? "," : "", (unsigned)p->rf_mhz, (unsigned)p->ble_ch,
			(unsigned)p->phy, (unsigned)p->pdu_type, (unsigned)p->pdu_len);
		write_fnum(fp, p->t_us, 1);
		(void)fputs(",\"snr\":", fp); write_fnum(fp, p->snr_db, 1);
		(void)fputs(",\"cfo_hz\":", fp); write_fnum(fp, p->cfo_hz, 0);
		(void)fputs(",\"cfo_ppm\":", fp); write_fnum(fp, p->cfo_ppm, 2);
		(void)fputs(",\"h\":", fp); write_fnum(fp, p->mod_h, 3);
		(void)fputc('}', fp);
	}
	(void)fputs("],\"hops\":[", fp);
	for (uint8_t i = 0u; i < res->ble_hop_n; i++) {
		const noble_hop_pair_t *h = &res->ble_hops[i];
		fprintf(fp, "%s{\"a\":%u,\"b\":%u,\"phy\":%u,\"len\":%u,\"dt_us\":",
			i ? "," : "", (unsigned)h->ch_a, (unsigned)h->ch_b,
			(unsigned)h->phy, (unsigned)h->pdu_len);
		write_fnum(fp, h->dt_us, 1);
		(void)fputs(",\"cfo_ppm\":", fp); write_fnum(fp, h->cfo_ppm, 2);
		(void)fputs(",\"h\":", fp); write_fnum(fp, h->mod_h, 3);
		(void)fputc('}', fp);
	}
	(void)fputs("]}", fp);
}

static void write_ap_section(FILE *fp, const sdr_run_result_t *res)
{
	const noradar_ap_result_t *a = &res->ap;
	fprintf(fp, ",\"ap\":{\"f1\":%ld,\"f2\":%ld,\"p1\":%d,\"p2\":%d,\"ppb\":%ld,"
		"\"g\":%d,\"sp_ok\":%u,\"sp_try\":%u,\"M\":%u,\"dual\":%s,\"xcoh_valid\":%s,\"dR\":",
		(long)res->ap_f1_khz, (long)res->ap_f2_khz, (int)res->ap_pci1,
		(int)res->ap_pci2, (long)res->ap_ppb, (int)res->ap_gain,
		(unsigned)res->ap_span80_ok, (unsigned)res->ap_span80_try, (unsigned)a->pulses,
		a->dual_lock ? "true" : "false", a->xcoh_valid ? "true" : "false");
	write_fnum(fp, a->range_res_m, 4);
	(void)fputs(",\"snr1\":", fp); write_fnum(fp, a->snr1_db, 2);
	(void)fputs(",\"snr2\":", fp); write_fnum(fp, a->snr2_db, 2);
	(void)fputs(",\"coh1\":", fp); write_fnum(fp, a->coh1_db, 2);
	(void)fputs(",\"coh2\":", fp); write_fnum(fp, a->coh2_db, 2);
	(void)fputs(",\"xcoh\":", fp); write_fnum(fp, a->xcoh_db, 2);
	(void)fputs(",\"dt_ns\":", fp); write_fnum(fp, a->sync_dt_ns, 2);
	(void)fputs(",\"dppb\":", fp); write_fnum(fp, a->delta_ppb, 2);
	(void)fputs(",\"fwhm_s\":", fp); write_fnum(fp, a->fwhm_single_m, 2);
	(void)fputs(",\"fwhm_c\":", fp); write_fnum(fp, a->fwhm_clean_m, 2);
	(void)fputs(",\"dirty_db\":", fp); write_farr(fp, a->dirty_db, NORADAR_AP_TAPS, 2);
	(void)fputs(",\"clean_db\":", fp); write_farr(fp, a->clean_db, NORADAR_AP_TAPS, 2);
	(void)fputs(",\"peaks\":[", fp);
	for (uint8_t i = 0u; i < a->n_peaks; i++) {
		(void)fputs(i ? ",[" : "[", fp);
		write_fnum(fp, a->peaks[i].range_m, 2);
		(void)fputc(',', fp);
		write_fnum(fp, a->peaks[i].rel_db, 2);
		(void)fputc(']', fp);
	}
	(void)fputs("]}", fp);
}

static void write_radar_section(FILE *fp, const sdr_run_result_t *res)
{
	const noradar_result_t *r = &res->radar;
	fprintf(fp, ",\"radar\":{\"khz\":%ld,\"pci\":%d,\"tdd\":%u,\"prb\":%u,\"p\":%u,"
		"\"ppb\":%ld,\"g\":%d,\"M\":%u,\"prf\":",
		(long)res->radar_khz, (int)res->radar_pci, (unsigned)res->radar_tdd,
		(unsigned)r->nprb, (unsigned)r->ports, (long)res->radar_ppb,
		(int)res->radar_gain, (unsigned)r->pulses);
	write_fnum(fp, r->prf_hz, 1);
	(void)fputs(",\"snr\":", fp); write_fnum(fp, r->direct_snr_db, 2);
	(void)fputs(",\"coh\":", fp); write_fnum(fp, r->coherence_db, 2);
	(void)fputs(",\"sup\":", fp); write_fnum(fp, r->clutter_supp_db, 2);
	(void)fputs(",\"tau\":", fp); write_fnum(fp, r->tau_rms_ns, 2);
	(void)fputs(",\"mimo\":", fp); write_farr(fp, r->mimo_db, 4, 2);
	(void)fputs(",\"pdp_p0_db\":", fp); write_farr(fp, r->pdp_p0_db, NORADAR_PDP_TAPS, 2);
	(void)fputs(",\"pdp_p1_db\":", fp); write_farr(fp, r->pdp_p1_db, NORADAR_PDP_TAPS, 2);
	(void)fputs(",\"peaks\":[", fp);
	for (uint8_t i = 0u; i < r->n_peaks; i++) {
		(void)fputs(i ? ",[" : "[", fp);
		write_fnum(fp, r->peaks[i].range_m, 2);
		(void)fputc(',', fp);
		write_fnum(fp, r->peaks[i].doppler_hz, 2);
		(void)fputc(',', fp);
		write_fnum(fp, r->peaks[i].snr_db, 2);
		(void)fputc(']', fp);
	}
	(void)fputs("]}", fp);
}

static void write_other_section(FILE *fp, const sdr_run_result_t *res)
{
	if (res->chronos_active) {
		fprintf(fp, ",\"chronos\":{\"pts\":%u,\"n\":%u,\"mean_ppb\":%" PRId32 ",\"cells\":[",
			(unsigned)res->lte_pts, (unsigned)res->lte_n, res->chronos_mean_ppb);
		for (uint8_t i = 0u; i < res->lte_n; i++) {
			const sdr_lte_entry_t *e = &res->lte_cells[i];
			fprintf(fp, "%s[%ld,%d,%u,%u,%u,%d,", i ? "," : "", (long)e->khz,
				(int)e->pci, (unsigned)e->tdd, (unsigned)e->nprb,
				(unsigned)e->ports, (int)e->sfn);
			write_fnum(fp, e->snr_db, 2);
			fprintf(fp, ",%ld]", (long)e->ppb);
		}
		(void)fputs("]}", fp);
	} else if (res->spec_n > 0u) {
		fprintf(fp, ",\"spec\":{\"f0\":%u,\"step\":%u,\"n\":%u,\"locked\":%u,\"q\":[",
			(unsigned)res->spec_f0, (unsigned)res->spec_step,
			(unsigned)res->spec_n, (unsigned)res->spec_locked);
		for (uint16_t i = 0u; i < res->spec_n; i++) {
			fprintf(fp, "%s%u", i ? "," : "", (unsigned)res->spec_q[i]);
		}
		(void)fputs("]}", fp);
	} else if (res->zig_active) {
		fprintf(fp, ",\"zigbee\":{\"c40\":%u,\"c16\":%u,\"sfd\":%" PRIu32
			",\"crc\":%" PRIu32 "}",
			(unsigned)res->zig_c40, (unsigned)res->zig_c16, res->zig_sfd, res->zig_crc);
	} else {
		fprintf(fp, ",\"nr_pts\":%" PRIu32 ",\"nr_cells\":%" PRIu32
			",\"xtal_ppb\":%" PRId32 ",\"dsn_hits\":%" PRIu32,
			res->nr_pts, res->nr_cells, res->xtal_ppb, res->dsn_hits);
	}
}

static const char *pick_run_tag(const sdr_run_result_t *res)
{
	if (res->otdoa_active) return "otdoa";
	if (res->umts_active) return "umts";
	if (res->wifi6_active) return "wifi6";
	if (res->nbiot_active) return "nbiot";
	if (res->gsm_active) return "gsm";
	if (res->btcl_active) return "btcl";
	if (res->dect_active) return "dect";
	if (res->pres_active) return "pres";
	if (res->ble_active) return "ble";
	if (res->ap_active) return "ap80";
	if (res->radar_active) return "radar";
	if (res->chronos_active) return "chronos";
	if (res->zig_active) return "802154";
	if (res->spec_n > 0u) return "spec";
	return sdr_mode_name(res->mode);
}

bool sdr_sd_save_run(const sdr_run_result_t *res, const char *app_name,
		     uint32_t *out_bytes, char *out_file, size_t out_file_cap)
{
	if (!g_sd_mounted || !res) return false;
	const char *tag = pick_run_tag(res);
	char fname[48];
	char tmp_path[64];
	char dst_path[96];
	(void)snprintf(fname, sizeof(fname), "seq_%05" PRIu32 "_%s.json", res->seq, tag);
	(void)snprintf(tmp_path, sizeof(tmp_path), "%s/_write.tmp", SDR_SD_DATA_DIR);
	(void)snprintf(dst_path, sizeof(dst_path), "%s/%s", SDR_SD_DATA_DIR, fname);
	FILE *fp = fopen(tmp_path, "wb");
	if (!fp) return false;
	fprintf(fp, "{\"v\":\"" SDR_FIRMWARE_VERSION "\",\"app\":\"%s\",\"seq\":%" PRIu32
		",\"mode\":\"%s\",\"band\":%u,\"ok\":%s,\"elapsed_ms\":%" PRIu32
		",\"reason\":\"%s\"",
		app_name ? app_name : "piranesi-sdr", res->seq, sdr_mode_name(res->mode),
		(unsigned)res->band, res->ok ? "true" : "false", res->elapsed_ms, res->reason);
	if (res->otdoa_active) write_otdoa_section(fp, res);
	else if (res->umts_active) write_umts_section(fp, res);
	else if (res->wifi6_active) write_wifi6_section(fp, res);
	else if (res->nbiot_active) write_nbiot_section(fp, res);
	else if (res->gsm_active) write_gsm_section(fp, res);
	else if (res->btcl_active) write_btcl_section(fp, res);
	else if (res->dect_active) write_dect_section(fp, res);
	else if (res->pres_active) write_pres_section(fp, res);
	else if (res->ble_active) write_ble_section(fp, res);
	else if (res->ap_active) write_ap_section(fp, res);
	else if (res->radar_active) write_radar_section(fp, res);
	else write_other_section(fp, res);
	(void)fputs("}\n", fp);
	const long sz = ftell(fp);
	bool ok = (fflush(fp) == 0 && fsync(fileno(fp)) == 0);
	if (fclose(fp) != 0) ok = false;
	if (!ok || sz <= 0) { (void)unlink(tmp_path); return false; }
	(void)unlink(dst_path);
	if (rename(tmp_path, dst_path) != 0) { (void)unlink(tmp_path); return false; }
	FILE *mf = fopen(SDR_SD_MANIFEST, "ab");
	if (mf) {
		fprintf(mf, "{\"seq\":%" PRIu32 ",\"app\":\"%s\",\"file\":\"%s\",\"bytes\":%ld,\"ms\":%" PRIu32 "}\n",
			res->seq, app_name ? app_name : "piranesi-sdr", fname, sz, res->elapsed_ms);
		(void)fflush(mf);
		(void)fsync(fileno(mf));
		(void)fclose(mf);
	}
	if (out_bytes) *out_bytes = (uint32_t)sz;
	if (out_file && out_file_cap > 0u) (void)snprintf(out_file, out_file_cap, "%s", fname);
	printf("[SD] saved %s (%ld B)\n", dst_path, sz);
	return true;
}

bool sdr_sd_save_raw_iq(uint32_t mhz, uint32_t rate_msps, const uint32_t *words,
			size_t n_words, char *out_file, size_t out_file_cap)
{
	if (!g_sd_mounted || !words || n_words == 0u) return false;
	char fname[48], path[96];
	(void)snprintf(fname, sizeof(fname), "iq_%" PRIu32 "m_%" PRIu32 "msps.iq32", mhz, rate_msps);
	(void)snprintf(path, sizeof(path), "%s/%s", SDR_SD_DATA_DIR, fname);
	FILE *fp = fopen(path, "wb");
	if (!fp) return false;
	const size_t wr = fwrite(words, sizeof(uint32_t), n_words, fp);
	const bool ok = (wr == n_words && fflush(fp) == 0 && fsync(fileno(fp)) == 0);
	(void)fclose(fp);
	if (ok && out_file && out_file_cap > 0u) (void)snprintf(out_file, out_file_cap, "%s", fname);
	return ok;
}

void sdr_sd_list_apps(void)
{
	if (!g_sd_mounted) { printf("[SD] not mounted\n"); return; }
	DIR *dir = opendir(SDR_SD_APPS_DIR);
	if (!dir) { printf("[SD] no apps dir\n"); return; }
	int count = 0;
	for (struct dirent *de = readdir(dir); de && count < 32; de = readdir(dir)) {
		if (!sdr_sd_valid_app_name(de->d_name)) continue;
		char path[300];
		struct stat st = { 0 };
		const int w = snprintf(path, sizeof(path), "%s/%s", SDR_SD_APPS_DIR, de->d_name);
		if (w > 0 && (size_t)w < sizeof(path) && stat(path, &st) == 0) {
			printf("  %s (%ld B)\n", de->d_name, (long)st.st_size);
			count++;
		}
	}
	(void)closedir(dir);
}

static bool sd_check_app_allowed(const char *proj)
{
	return strcmp(proj, "piranesi-sdr") == 0 ||
	       strcmp(proj, "piranesi-ble") == 0 ||
	       strcmp(proj, "piranesi-radar") == 0;
}

bool sdr_sd_stage_app(const char *filename, char *err, size_t err_cap)
{
	if (!g_sd_mounted || !sdr_sd_valid_app_name(filename)) {
		if (err && err_cap) (void)snprintf(err, err_cap, "bad_app_or_unmounted");
		return false;
	}
	const esp_partition_t *run = esp_ota_get_running_partition();
	const esp_partition_t *dst = esp_ota_get_next_update_partition(run);
	if (!dst || dst == run) {
		if (err && err_cap) (void)snprintf(err, err_cap, "no_inactive_slot");
		return false;
	}
	char path[96];
	struct stat st = { 0 };
	(void)snprintf(path, sizeof(path), "%s/%s", SDR_SD_APPS_DIR, filename);
	if (stat(path, &st) != 0 || st.st_size < 65536 || (uint32_t)st.st_size > dst->size) {
		if (err && err_cap) (void)snprintf(err, err_cap, "bad_app_size");
		return false;
	}
	uint8_t *buf = (uint8_t *)heap_caps_malloc(4096u, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	FILE *fp = fopen(path, "rb");
	if (!buf || !fp) { free(buf); if (fp) fclose(fp); return false; }
	esp_ota_handle_t oh = 0;
	if (esp_ota_begin(dst, OTA_WITH_SEQUENTIAL_WRITES, &oh) != ESP_OK) {
		fclose(fp); free(buf); return false;
	}
	sdr_canary_scan_t scan;
	sdr_canary_init(&scan);
	bool ok = true;
	for (uint32_t i = 0u; i < 2048u; i++) {
		const size_t n = fread(buf, 1u, 4096u, fp);
		if (n == 0u) break;
		(void)sdr_canary_feed(&scan, buf, n);
		if (esp_ota_write(oh, buf, n) != ESP_OK) { ok = false; break; }
	}
	fclose(fp); free(buf);
	esp_app_desc_t desc = { 0 };
	if (!ok || !scan.found) {
		(void)esp_ota_abort(oh);
		if (err && err_cap) (void)snprintf(err, err_cap, !scan.found ? "missing_canary" : "ota_write_failed");
		return false;
	}
	if (esp_ota_end(oh) != ESP_OK ||
	    esp_ota_get_partition_description(dst, &desc) != ESP_OK ||
	    !sd_check_app_allowed(desc.project_name)) {
		if (err && err_cap) (void)snprintf(err, err_cap, "ota_verify_failed");
		return false;
	}
	return true;
}

#else /* !SDR_BOARD_WATCHER */

bool sdr_sd_mount(void) { return false; }
bool sdr_sd_is_mounted(void) { return false; }
void sdr_sd_unmount(void) {}
bool sdr_sd_save_run(const sdr_run_result_t *res, const char *app_name,
		     uint32_t *out_bytes, char *out_file, size_t out_file_cap)
{
	(void)res; (void)app_name; (void)out_bytes; (void)out_file; (void)out_file_cap;
	return false;
}
bool sdr_sd_save_raw_iq(uint32_t mhz, uint32_t rate_msps, const uint32_t *words,
			size_t n_words, char *out_file, size_t out_file_cap)
{
	(void)mhz; (void)rate_msps; (void)words; (void)n_words; (void)out_file; (void)out_file_cap;
	return false;
}
bool sdr_sd_stage_app(const char *filename, char *err, size_t err_cap)
{
	(void)filename;
	if (err && err_cap) (void)snprintf(err, err_cap, "no_sd_board");
	return false;
}
void sdr_sd_list_apps(void) {}

#endif /* SDR_BOARD_WATCHER */
