/* SPDX-License-Identifier: AGPL-3.0-only
 *
 * Costanti OAuth del client Remote Play di Sony e del protocollo PSN (solo PS5).
 *
 * PROVENIENZA: valori pubblici dell'app Remote Play ufficiale di Sony, letti come dati da
 * chiaki-ng (https://github.com/chiaki-ng/chiaki-ng), file gui/include/psnaccountid.h,
 * gui/src/qmlbackend.cpp, gui/src/psntoken.cpp e lib/include/chiaki/remote/holepunch.h,
 * ramo main (dicembre 2026), distribuiti sotto GNU Affero General Public License v3.0.
 * Copyright degli autori di Chiaki / chiaki-ng. Gli stessi valori compaiono in
 * pyremoteplay (oauth.py, GPL-3.0) e VitaRPS5 (AGPL-3.0); il segreto del client era già
 * in scripts/psn-account-id.ps1. Trascritti dalle note di ricerca
 * research_notes/Gioco fuori casa/accesso_account.md (paragrafi 1.1-1.8).
 * Questo file contiene SOLO dati costanti; nessun codice di chiaki-ng.
 *
 * Client id e segreto identificano l'APP, non l'utente, e non danno accesso a nessun
 * account. Sony può cambiarli in qualsiasi momento: in quel caso basta aggiornare
 * questo file.
 */
#include "psn_oauth.h"

const char dw_psn_auth_host[] = "auth.api.sonyentertainmentnetwork.com";
const char dw_psn_authorize_path[] = "/2.0/oauth/authorize";
const char dw_psn_token_path[] = "/2.0/oauth/token";

const char dw_psn_client_id[] = "ba495a24-818c-472b-b12d-ff231c1b5745";
const char dw_psn_client_secret[] = "mvaiZkRsAsI1IBkY";
const char dw_psn_redirect_uri[] = "https://remoteplay.dl.playstation.net/remoteplay/redirect";

const char dw_psn_scopes[] = "psn:clientapp"
                             " referenceDataService:countryConfig.read"
                             " pushNotification:webSocket.desktop.connect"
                             " sessionManager:remotePlaySession.system.update";

const dw_psn_param dw_psn_authorize_params[] = {
	{"service_entity", "urn:service-entity:psn"},
	{"response_type", "code"},
	{"request_locale", "en_US"},
	{"ui", "pr"},
	{"service_logo", "ps"},
	{"layout_type", "popup"},
	{"smcid", "remoteplay"},
	{"prompt", "always"},
	{"PlatformPrivacyWs1", "minimal"},
};
const int dw_psn_authorize_params_count =
	(int)(sizeof(dw_psn_authorize_params) / sizeof(dw_psn_authorize_params[0]));

const char dw_psn_duid_prefix[] = "0000000700410080";

/* Server dei passi successivi (elenco console, sessione, avvisi push). */
const char dw_psn_web_host[] = "web.np.playstation.com";
const char dw_psn_push_host[] = "mobile-pushcl.np.communication.playstation.net";

/* ---------------------------------------------------------------------------------
 * Passi 1-3 (elenco console, canale push, sessione e avvio).
 * PROVENIENZA: valori pubblici del protocollo PSN dell'app Remote Play, letti come dati
 * da chiaki-ng, file lib/src/remote/holepunch.c, commit 43728af (3 novembre 2026),
 * AGPL-3.0, copyright degli autori di Chiaki / chiaki-ng; riportati con le righe di
 * origine in research_notes/Gioco fuori casa/segnalazione_psn.md (paragrafi 2-4).
 * Gli header "finti" (User-Agent, X-PSN-*, clientType) imitano l'app ufficiale per
 * Windows, come chiaki-ng: Sony potrebbe cambiarli o controllarli.
 */

const char dw_psn_clients_path[] = "/api/cloudAssistedNavigation/v2/users/me/clients";
const char dw_psn_clients_query_platform[] = "?platform=";
const char dw_psn_clients_query_rest[] = "&includeFields=device&limit=10&offset=0";
const char dw_psn_clients_language[] = "jp";
const char dw_psn_feature_remote_play[] = "remotePlay";

const char dw_psn_serveraddr_path[] =
	"/np/serveraddr?version=2.1&fields=keepAliveStatus&keepAliveStatusType=3";
const char dw_psn_push_domain[] = ".np.communication.playstation.net";
const char dw_psn_push_ws_path[] = "/np/pushNotification";
const char dw_psn_push_protocol[] = "np-pushpacket";
const char *const dw_psn_push_headers[] = {
	"User-Agent: WebSocket++/0.8.2",
	"X-PSN-APP-TYPE: REMOTE_PLAY",
	"X-PSN-APP-VER: RemotePlay/1.0",
	"X-PSN-KEEP-ALIVE-STATUS-TYPE: 3",
	"X-PSN-OS-VER: Windows/10.0",
	"X-PSN-PROTOCOL-VERSION: 2.1",
	"X-PSN-RECONNECTION: false",
};
const int dw_psn_push_headers_count =
	(int)(sizeof(dw_psn_push_headers) / sizeof(dw_psn_push_headers[0]));
/* dalla documentazione di VitaRPS5 (docs/design/psn.md, AGPL-3.0), stesso progetto di
 * riferimento delle note */
const char dw_psn_retry_min_header[] = "X-PSN-RETRY-INTERVAL-MIN";
const char dw_psn_retry_max_header[] = "X-PSN-RETRY-INTERVAL-MAX";

const char dw_psn_sessions_path[] = "/api/sessionManager/v1/remotePlaySessions";
const char dw_psn_commands_path[] = "/api/cloudAssistedNavigation/v2/users/me/commands";
const char dw_psn_command_user_agent[] = "RpNetHttpUtilImpl";
const char dw_psn_command_type[] = "remotePlay";
const char dw_psn_command_destination[] = "SQS";
const char dw_psn_command_platform[] = "PS5";
const char dw_psn_client_type[] = "Windows";

/* Passi 4-5 (holepunch): stessa provenienza (holepunch.c, commit 43728af), note
 * segnalazione_psn.md par. 5. */
const char dw_psn_session_message_suffix[] = "/sessionMessage";
const char dw_psn_msg_channel[] = "remote_play:1";
const char dw_psn_msg_payload_prefix[] = "ver=1.0, type=text, body=";
const char dw_psn_msg_body_marker[] = "body=";
const char dw_psn_msg_peer_platform[] = "REMOTE_PLAY";

const char dw_psn_push_session_created[] = "psn:sessionManager:sys:remotePlaySession:created";
const char dw_psn_push_member_created[] = "psn:sessionManager:sys:rps:members:created";
const char dw_psn_push_custom_data1[] = "psn:sessionManager:sys:rps:customData1:updated";
const char dw_psn_push_session_message[] = "psn:sessionManager:sys:rps:sessionMessage:created";
const char dw_psn_push_member_deleted[] = "psn:sessionManager:sys:rps:members:deleted";
const char dw_psn_push_session_deleted[] = "psn:sessionManager:sys:remotePlaySession:deleted";
