/* SPDX-License-Identifier: AGPL-3.0-only
 * Tabelle di chiavi costanti del protocollo Remote Play, solo PS5
 * (dati da chiaki-ng, AGPL-3.0). Vedi rp_keys.c e THIRD_PARTY.md per la provenienza.
 */
#ifndef DW_RP_KEYS_H
#define DW_RP_KEYS_H

#include <stdint.h>

#define DW_RP_SESSION_BLOCK_SIZE 0x70
#define DW_RP_SESSION_TABLE_SIZE (DW_RP_SESSION_BLOCK_SIZE * 0x20)
#define DW_RP_REGIST_STRIDE 0x20
#define DW_RP_REGIST_TABLE_SIZE 512
#define DW_RP_HMAC_KEY_SIZE 16

extern const uint8_t dw_rp_session_keys_a[DW_RP_SESSION_TABLE_SIZE];
extern const uint8_t dw_rp_session_keys_b[DW_RP_SESSION_TABLE_SIZE];
extern const uint8_t dw_rp_regist_keys_0[DW_RP_REGIST_TABLE_SIZE];
extern const uint8_t dw_rp_regist_keys_1[DW_RP_REGIST_TABLE_SIZE];
extern const uint8_t dw_rp_hmac_key[DW_RP_HMAC_KEY_SIZE];
extern const char dw_rp_regist_client_type[];

#endif
