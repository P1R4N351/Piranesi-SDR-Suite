#ifndef DSN_RS_H
#define DSN_RS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DSN_RS_N       255U
#define DSN_RS_K       223U
#define DSN_RS_NROOTS  32U
#define DSN_RS_T       16U
#define DSN_RS_FCR     112U
#define DSN_RS_PRIM    11U
#define DSN_RS_POLY    0x187U

/* CCSDS 131.0-B-4 Annex F Berlekamp dual-basis lookup tables */
extern const uint8_t DSN_TO_DUAL_BASIS[256];
extern const uint8_t DSN_FROM_DUAL_BASIS[256];

/*
 * Decode one CCSDS RS(255, 223) codeword in-place (conventional or dual-basis).
 * Returns number of corrected byte errors [0..16], or -1 if uncorrectable.
 */
int dsn_rs255_223_decode(uint8_t cw[DSN_RS_N], bool dual_basis);

/*
 * Decode depth-I byte-interleaved CCSDS RS(255, 223) frame (I = 1..5).
 * block length must be I * 255 bytes. Corrects up to I * 16 consecutive byte errors.
 * Returns total corrected byte errors, or -1 if any codeword is uncorrectable.
 */
int dsn_rs255_223_decode_interleaved(uint8_t *block, uint8_t depth, bool dual_basis);

#ifndef DSN_RX_ONLY
/* Host-only systematic CCSDS RS(255, 223) encoder (encodes cw[0..222] -> cw[223..254]). */
void dsn_rs255_223_encode(uint8_t cw[DSN_RS_N], bool dual_basis);
#endif

#ifdef __cplusplus
}
#endif

#endif /* DSN_RS_H */
