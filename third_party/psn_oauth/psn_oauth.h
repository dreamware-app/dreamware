/* SPDX-License-Identifier: AGPL-3.0-only
 * Costanti OAuth del client Remote Play di Sony e del protocollo PSN, solo PS5
 * (dati pubblici, letti da chiaki-ng, AGPL-3.0): accesso (passo 0), elenco console,
 * canale push, sessione e avvio (passi 1-3), messaggi di sessione del holepunch (passi
 * 4-5). Vedi psn_oauth.c e THIRD_PARTY.md
 * per la provenienza.
 */
#ifndef DW_PSN_OAUTH_H
#define DW_PSN_OAUTH_H

typedef struct {
	const char *name;
	const char *value;
} dw_psn_param;

/* Server di autenticazione e percorsi */
extern const char dw_psn_auth_host[];
extern const char dw_psn_authorize_path[];
extern const char dw_psn_token_path[];   /* POST: scambio del codice e rinnovo */
                                         /* GET <token_path>/<access token>: dati del token */

/* Client dell'app Remote Play ufficiale (identificano l'app, non l'utente) */
extern const char dw_psn_client_id[];
extern const char dw_psn_client_secret[];
extern const char dw_psn_redirect_uri[];
/* I 4 scope del gioco via Internet, separati da spazi */
extern const char dw_psn_scopes[];

/* Parametri fissi dell'URL di accesso (oltre a client_id, redirect_uri, scope, duid) */
extern const dw_psn_param dw_psn_authorize_params[];
extern const int dw_psn_authorize_params_count;

/* Prefisso del duid del client: prefisso + 16 byte casuali in esadecimale = 48 caratteri */
extern const char dw_psn_duid_prefix[];

/* Server dei passi successivi */
extern const char dw_psn_web_host[];
extern const char dw_psn_push_host[];

/* Passo 1: elenco delle console dell'account (GET su dw_psn_web_host, Bearer) */
extern const char dw_psn_clients_path[];
extern const char dw_psn_clients_query_platform[]; /* seguito da "PS5" o "PS4" */
extern const char dw_psn_clients_query_rest[];
extern const char dw_psn_clients_language[];       /* header Accept-Language */
extern const char dw_psn_feature_remote_play[];    /* voce di device.enabledFeatures */

/* Passo 2: indirizzo del server push e WebSocket */
extern const char dw_psn_serveraddr_path[];        /* GET su dw_psn_push_host, Bearer */
extern const char dw_psn_push_domain[];            /* dominio dei nodi push (fqdn) */
extern const char dw_psn_push_ws_path[];
extern const char dw_psn_push_protocol[];          /* Sec-WebSocket-Protocol */
extern const char *const dw_psn_push_headers[];    /* User-Agent e X-PSN-* dell'upgrade */
extern const int dw_psn_push_headers_count;
extern const char dw_psn_retry_min_header[];       /* attesa chiesta da Sony dopo un rifiuto */
extern const char dw_psn_retry_max_header[];

/* Passo 3: sessione Remote Play e comando di avvio (dw_psn_web_host, Bearer) */
extern const char dw_psn_sessions_path[];          /* POST: crea; DELETE <id>/members/me: esce */
extern const char dw_psn_commands_path[];          /* POST: comando alla console */
extern const char dw_psn_command_user_agent[];
extern const char dw_psn_command_type[];           /* commandType */
extern const char dw_psn_command_destination[];    /* messageDestination */
extern const char dw_psn_command_platform[];
extern const char dw_psn_client_type[];            /* clientType dentro initialParams */

/* Passi 4-5: messaggi di sessione con la console (holepunch) */
extern const char dw_psn_session_message_suffix[]; /* POST <sessions_path>/<id><suffix> */
extern const char dw_psn_msg_channel[];            /* campo "channel" della busta */
extern const char dw_psn_msg_payload_prefix[];     /* inizio del campo "payload" */
extern const char dw_psn_msg_body_marker[];        /* il corpo segue questo testo */
extern const char dw_psn_msg_peer_platform[];      /* localPeerAddr.platform del client */

/* Tipi delle notifiche del canale push (campo dataType) */
extern const char dw_psn_push_session_created[];
extern const char dw_psn_push_member_created[];
extern const char dw_psn_push_custom_data1[];
extern const char dw_psn_push_session_message[];
extern const char dw_psn_push_member_deleted[];
extern const char dw_psn_push_session_deleted[];

#endif
