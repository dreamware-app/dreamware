/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdbool.h>
#include <string.h>

#include "dwtest.h"

int dwtest_failures = 0;
int dwtest_checks = 0;

TEST(test_hex);
TEST(test_strlcpy);
TEST(test_log_riservato);
TEST(test_log_riservato_righe);
TEST(test_target_mapping);
TEST(test_build_search);
TEST(test_build_wakeup);
TEST(test_parse_ps5_ready);
TEST(test_parse_ps4_standby_crlf);
TEST(test_parse_echo_and_garbage);
TEST(test_regist_key_credential);
TEST(test_parse_utf8_truncation);
TEST(test_base64);
TEST(test_hmac_sha256);
TEST(test_aes_cfb);
TEST(test_random);
TEST(test_rpcrypt_session_ps5);
TEST(test_rpcrypt_regist_iv);
TEST(test_rpcrypt_regist_bright);
TEST(test_rpcrypt_roundtrip);
TEST(test_account_and_pin);
TEST(test_regist_payload_layout);
TEST(test_regist_header);
TEST(test_regist_response);
TEST(test_http_parse);
TEST(test_stats);
TEST(test_ping);
TEST(test_session_init);
TEST(test_session_ctrl_request);
TEST(test_session_ctrl_response);
TEST(test_ctrl_frames);
TEST(test_session_id);
TEST(test_session_edge_cases);
TEST(test_session_pump_loopback);
TEST(test_session_mic_ctrl);
TEST(test_mic_packet);
TEST(test_mic_queue);
TEST(test_mic_ctrl_payloads);
TEST(test_stream_mic_loopback);
TEST(test_stream_console_muta);
TEST(test_rudp_invio_fallito);
TEST(test_https_finto);
TEST(test_voice_gate);
TEST(test_voice_filter_limiter);
TEST(test_voice_up3);
TEST(test_voice_threshold_map);
TEST(test_voice_threshold_live);
TEST(test_voice_restart_silence);
TEST(test_voice_silence_then_noise);
TEST(test_voice_second_line);
TEST(test_voice_meter);
TEST(test_gkcrypt_vectors);
TEST(test_gkcrypt_session);
TEST(test_takion_formats);
TEST(test_takion_congestion);
TEST(test_takion_examples);
TEST(test_proto);
TEST(test_stream_big);
TEST(test_stream_mtu);
TEST(test_fec_gf);
TEST(test_fec_real_cases);
TEST(test_fec_roundtrip);
TEST(test_video_frames);
TEST(test_audio_frames);
TEST(test_audio_streams_stats);
TEST(test_audio_packet_stats);
TEST(test_aplay_step);
TEST(test_aplay_age_pct);
TEST(test_aplay_fades);
TEST(test_aplay_xfade);
TEST(test_aplay_restart_trim);
TEST(test_aplay_not_later);
TEST(test_aplay_drift_negative);
TEST(test_aplay_delay_step);
TEST(test_aplay_shadow_align);
TEST(test_aplay_mode_switch);
TEST(test_hostile_input);
TEST(test_video_stats);
TEST(test_video_unneeded);
TEST(test_video_oltre_256);
TEST(test_input_state);
TEST(test_input_history);
TEST(test_input_history_packet);
TEST(test_input_codes);
TEST(test_input_sanitize);
TEST(test_input_touch);
TEST(test_stream_input_loopback);
TEST(test_h264_sps);
TEST(test_h264_rewrite);
TEST(test_json_strings);
TEST(test_json_numbers);
TEST(test_json_malformed);
TEST(test_json_list_keys);
TEST(test_psn_duid);
TEST(test_psn_url_encode);
TEST(test_psn_authorize_url);
TEST(test_psn_extract_code);
TEST(test_psn_bodies);
TEST(test_psn_token_response);
TEST(test_psn_account_id);
TEST(test_psn_token_file);
TEST(test_http_dechunk);
TEST(test_stun_build);
TEST(test_stun_parse_rfc5769);
TEST(test_stun_parse_variants);
TEST(test_ip_class);
TEST(test_nat_classify);
TEST(test_json_nested);
TEST(test_ws_accept);
TEST(test_ws_frames_rfc);
TEST(test_ws_frames_long);
TEST(test_ws_rx);
TEST(test_ws_handshake);
TEST(test_psn_consoles);
TEST(test_psn_push_server);
TEST(test_psn_session);
TEST(test_psn_start_body);
TEST(test_psn_push);
TEST(test_rudp_formats);
TEST(test_rudp_ctrl_classify);
TEST(test_rudp_loopback);
TEST(test_psn_msg_build_parse);
TEST(test_psn_custom_data1_forms);
TEST(test_psn_punch_packets);
TEST(test_psn_punch_loopback);
TEST(test_psn_punch_inondata);
TEST(test_regist_psn_crypto);
TEST(test_session_rudp_loopback);
TEST(test_rudp_switch_frame);
TEST(test_stun_query_idle);
TEST(test_stream_external_socket);
TEST(test_stream_mtu_on_wire);
TEST(test_build_date);
TEST(test_format_utc);
TEST(test_clock_plausible);
TEST(test_tls_flags_dates);
TEST(test_err_clock_str);
TEST(test_psn_out_lines);
TEST(test_psnc_status_names);
TEST(test_psnc_wake_plan);
TEST(test_thread_flags);
TEST(test_cancel_rudp_stun_tcp);
TEST(test_psnc_stops_before_network);
TEST(test_qr_tables);
TEST(test_qr_format_version);
TEST(test_qr_reed_solomon);
TEST(test_qr_structure);
TEST(test_qr_roundtrip);
TEST(test_psn_auth_pure);
TEST(test_psn_select_by_name);
TEST(test_psnc_tokens_not_cancelled);
TEST(test_atlas_place);
TEST(test_atlas_fill);
TEST(test_toast_hold);
TEST(test_toast_anim);
TEST(test_logring);
TEST(test_logring_game_plan);
TEST(test_conn_quality);
TEST(test_bed_memo);
TEST(test_video_loss_causes);
TEST(test_text_printable);
TEST(test_text_fit);
TEST(test_settings_uri);
TEST(test_otaprova_flag);
TEST(test_otaprova_guardia);
TEST(test_otaprova_seconda_guardia);
TEST(test_dwboot_segno);
TEST(test_dwboot_attesa);
TEST(test_dwboot_app_stato);
TEST(test_dwboot_crash);
TEST(test_dwboot_vivo_fermo);
TEST(test_dwboot_regola_b);
TEST(test_dwboot_riprova);
TEST(test_dwboot_dopo_ok);
TEST(test_dwboot_ripristina_fresca);
TEST(test_dwboot_riga_misura);
TEST(test_otaprova_testo_utf8);
TEST(test_agmenu_voci);
TEST(test_agmenu_zone);
TEST(test_agmenu_tocco);
TEST(test_agmenu_batteria);
TEST(test_agmenu_lingua_versione);
TEST(test_agmenu_testi);
TEST(test_ota_sha256);
TEST(test_ota_ecdsa);
TEST(test_ota_vettori);
TEST(test_ota_analisi);
TEST(test_ota_nomi);
TEST(test_ota_verifica);
TEST(test_ota_stato);
TEST(test_ota_scrivi);
TEST(test_ota_versione);
TEST(test_ota_chiavi_compilate);
TEST(test_ota_pem);
TEST(test_scarico_url);
TEST(test_scarico_rimando);
TEST(test_scarico_intestazione);
TEST(test_scarico_range);
TEST(test_scarico_dimensione);
TEST(test_scarico_finto_rimandi);
TEST(test_scarico_finto_rifiuti);
TEST(test_scarico_finto_dimensioni);
TEST(test_scarico_finto_ripresa);
TEST(test_scarico_finto_annulla_memoria);
TEST(test_scarico_radici);
TEST(test_scarico_radici_annulla);
TEST(test_scarico_finto_revisione);
TEST(test_scarico_tls_gocce);
TEST(test_ota_piano_indirizzi);
TEST(test_ota_piano_scontro);
TEST(test_ota_piano_condizioni);
TEST(test_ota_piano_pronto);
TEST(test_ota_vista_tutte);
TEST(test_ota_vista_schermate);
TEST(test_ota_vista_pacchetto);
TEST(test_ota_vista_ricorda);
TEST(test_ota_vista_trovata);
TEST(test_ota_vista_barra);
TEST(test_ota_vista_tempo);
TEST(test_ota_vista_24_ore);
TEST(test_ota_vista_auto);
TEST(test_ota_vista_avvisi);
TEST(test_ota_testi);
TEST(test_testi);
TEST(test_misure);
TEST(test_lista_posto);
TEST(test_lista_tasti);
TEST(test_lista_dito);
TEST(test_lista_tocco);
TEST(test_lista_voci);
TEST(test_ota_rete_main);
TEST(test_otaprova_guardia_scarico);
/* diario di rete (solo sviluppo): test_diario.c */
TEST(test_diario_file);
TEST(test_diario_resto);
TEST(test_diario_righe);
TEST(test_diario_indirizzi);
TEST(test_diario_tempi);
TEST(test_select_a_vuoto);
/* tappa 4 degli aggiornamenti OTA: test_ota_installa.c, test_ota_percorsi.c, test_otaprova_tappa4.c e
 * test_agmenu_tappa4.c */
TEST(test_oi_giornale);
TEST(test_oi_richiesta);
TEST(test_oi_classifica);
TEST(test_oi_decidi_avvio);
TEST(test_oi_decidi_aggiorna);
TEST(test_oi_piano);
TEST(test_oi_flusso);
TEST(test_oi_passi);
TEST(test_oi_menu);
TEST(test_oi_app_viva);
TEST(test_oi_tentativi_agg);
TEST(test_oi_gia_installato);
TEST(test_oi_fermo_prima_del_primo_file);
TEST(test_oi_file_estranei);
TEST(test_oi_non_parte);
TEST(test_oi_prova_avvii);
TEST(test_oi_riprese_contate);
TEST(test_oi_copia_rovinata);
TEST(test_oi_giornale_illeggibile);
TEST(test_oi_scarto);
TEST(test_oi_scheda_piena);
TEST(test_oi_aggiornamento_muore);
TEST(test_oi_dwboot_modello);
TEST(test_oi_sempre_interrotto);
TEST(test_oi_interruzioni_2);
TEST(test_oi_interruzioni_5);
TEST(test_oi_interruzioni_10);
TEST(test_oi_interruzioni_ritorno);
TEST(test_oi_guardia);
TEST(test_oi_guardia_cartelle);
TEST(test_oi_percorsi_lunghi);
TEST(test_oi_dwboot_log);
TEST(test_oi_dwboot_righe);
TEST(test_oi_dwboot_valuta);
TEST(test_avvio_riga);
TEST(test_avvio_riga_lunghezze);
TEST(test_avvio_auto);
TEST(test_installa_update);
TEST(test_hkdf_sha256);
TEST(test_aes256_gcm);
TEST(test_sigillo_congelati);
TEST(test_sigillo_copia);
TEST(test_sigillo_giro);
TEST(test_sigillo_ogni_bit);
TEST(test_sigillo_perche);
TEST(test_sigillo_nomi);
TEST(test_segreti);
TEST(test_pulizia_pila);
TEST(test_pulizia_strutture);
TEST(test_blocco);
TEST(test_risveglio_partita);
TEST(test_risveglio_socket);
TEST(test_risveglio_sblocca);
TEST(test_risveglio_wifi);
TEST(test_portale);
TEST(test_oi_guardia_sviluppo);
TEST(test_ot4_opzioni);
TEST(test_ot4_guasti);
TEST(test_agmenu_tappa4);
/* guardia dei percorsi di Dreamware Aggiornamento: test_ag_percorsi.c */
TEST(test_ag_percorsi_elenco);
TEST(test_ag_percorsi_vietati);
TEST(test_ag_percorsi_prove);
TEST(test_ag_percorsi_righe);

static const struct {
	const char *name;
	dwtest_fn fn;
} tests[] = {
	{"hex", test_hex},
	{"strlcpy", test_strlcpy},
	{"target_mapping", test_target_mapping},
	{"build_search", test_build_search},
	{"build_wakeup", test_build_wakeup},
	{"parse_ps5_ready", test_parse_ps5_ready},
	{"parse_ps4_standby_crlf", test_parse_ps4_standby_crlf},
	{"parse_echo_and_garbage", test_parse_echo_and_garbage},
	{"regist_key_credential", test_regist_key_credential},
	{"parse_utf8_truncation", test_parse_utf8_truncation},
	{"base64", test_base64},
	{"hmac_sha256", test_hmac_sha256},
	{"aes_cfb", test_aes_cfb},
	{"random", test_random},
	{"rpcrypt_session_ps5", test_rpcrypt_session_ps5},
	{"rpcrypt_regist_iv", test_rpcrypt_regist_iv},
	{"rpcrypt_regist_bright", test_rpcrypt_regist_bright},
	{"rpcrypt_roundtrip", test_rpcrypt_roundtrip},
	{"account_and_pin", test_account_and_pin},
	{"regist_payload_layout", test_regist_payload_layout},
	{"regist_header", test_regist_header},
	{"regist_response", test_regist_response},
	{"http_parse", test_http_parse},
	{"stats", test_stats},
	{"ping", test_ping},
	{"session_init", test_session_init},
	{"session_ctrl_request", test_session_ctrl_request},
	{"session_ctrl_response", test_session_ctrl_response},
	{"ctrl_frames", test_ctrl_frames},
	{"session_id", test_session_id},
	{"session_edge_cases", test_session_edge_cases},
	{"session_pump_loopback", test_session_pump_loopback},
	{"session_mic_ctrl", test_session_mic_ctrl},
	{"mic_packet", test_mic_packet},
	{"mic_queue", test_mic_queue},
	{"mic_ctrl_payloads", test_mic_ctrl_payloads},
	{"stream_mic_loopback", test_stream_mic_loopback},
	{"stream_console_muta", test_stream_console_muta},
	{"rudp_invio_fallito", test_rudp_invio_fallito},
	{"https_finto", test_https_finto},
	{"voice_gate", test_voice_gate},
	{"voice_filter_limiter", test_voice_filter_limiter},
	{"voice_up3", test_voice_up3},
	{"voice_threshold_map", test_voice_threshold_map},
	{"voice_threshold_live", test_voice_threshold_live},
	{"voice_restart_silence", test_voice_restart_silence},
	{"voice_silence_then_noise", test_voice_silence_then_noise},
	{"voice_second_line", test_voice_second_line},
	{"voice_meter", test_voice_meter},
	{"gkcrypt_vectors", test_gkcrypt_vectors},
	{"gkcrypt_session", test_gkcrypt_session},
	{"takion_formats", test_takion_formats},
	{"takion_congestion", test_takion_congestion},
	{"takion_examples", test_takion_examples},
	{"proto", test_proto},
	{"stream_big", test_stream_big},
	{"stream_mtu", test_stream_mtu},
	{"fec_gf", test_fec_gf},
	{"fec_real_cases", test_fec_real_cases},
	{"fec_roundtrip", test_fec_roundtrip},
	{"video_frames", test_video_frames},
	{"audio_frames", test_audio_frames},
	{"audio_streams_stats", test_audio_streams_stats},
	{"audio_packet_stats", test_audio_packet_stats},
	{"aplay_step", test_aplay_step},
	{"aplay_age_pct", test_aplay_age_pct},
	{"aplay_fades", test_aplay_fades},
	{"aplay_xfade", test_aplay_xfade},
	{"aplay_restart_trim", test_aplay_restart_trim},
	{"aplay_not_later", test_aplay_not_later},
	{"aplay_drift_negative", test_aplay_drift_negative},
	{"aplay_delay_step", test_aplay_delay_step},
	{"aplay_shadow_align", test_aplay_shadow_align},
	{"aplay_mode_switch", test_aplay_mode_switch},
	{"hostile_input", test_hostile_input},
	{"video_stats", test_video_stats},
	{"video_unneeded", test_video_unneeded},
	{"video_oltre_256", test_video_oltre_256},
	{"input_state", test_input_state},
	{"input_history", test_input_history},
	{"input_history_packet", test_input_history_packet},
	{"input_codes", test_input_codes},
	{"input_sanitize", test_input_sanitize},
	{"input_touch", test_input_touch},
	{"stream_input_loopback", test_stream_input_loopback},
	{"h264_sps", test_h264_sps},
	{"h264_rewrite", test_h264_rewrite},
	{"json_strings", test_json_strings},
	{"json_numbers", test_json_numbers},
	{"json_malformed", test_json_malformed},
	{"json_list_keys", test_json_list_keys},
	{"psn_duid", test_psn_duid},
	{"psn_url_encode", test_psn_url_encode},
	{"psn_authorize_url", test_psn_authorize_url},
	{"psn_extract_code", test_psn_extract_code},
	{"psn_bodies", test_psn_bodies},
	{"psn_token_response", test_psn_token_response},
	{"psn_account_id", test_psn_account_id},
	{"psn_token_file", test_psn_token_file},
	{"http_dechunk", test_http_dechunk},
	{"stun_build", test_stun_build},
	{"stun_parse_rfc5769", test_stun_parse_rfc5769},
	{"stun_parse_variants", test_stun_parse_variants},
	{"ip_class", test_ip_class},
	{"nat_classify", test_nat_classify},
	{"json_nested", test_json_nested},
	{"ws_accept", test_ws_accept},
	{"ws_frames_rfc", test_ws_frames_rfc},
	{"ws_frames_long", test_ws_frames_long},
	{"ws_rx", test_ws_rx},
	{"ws_handshake", test_ws_handshake},
	{"psn_consoles", test_psn_consoles},
	{"psn_push_server", test_psn_push_server},
	{"psn_session", test_psn_session},
	{"psn_start_body", test_psn_start_body},
	{"psn_push", test_psn_push},
	{"rudp_formats", test_rudp_formats},
	{"rudp_ctrl_classify", test_rudp_ctrl_classify},
	{"rudp_loopback", test_rudp_loopback},
	{"psn_msg_build_parse", test_psn_msg_build_parse},
	{"psn_custom_data1_forms", test_psn_custom_data1_forms},
	{"psn_punch_packets", test_psn_punch_packets},
	{"psn_punch_loopback", test_psn_punch_loopback},
	{"psn_punch_inondata", test_psn_punch_inondata},
	{"regist_psn_crypto", test_regist_psn_crypto},
	{"session_rudp_loopback", test_session_rudp_loopback},
	{"rudp_switch_frame", test_rudp_switch_frame},
	{"stun_query_idle", test_stun_query_idle},
	{"stream_external_socket", test_stream_external_socket},
	{"stream_mtu_on_wire", test_stream_mtu_on_wire},
	{"build_date", test_build_date},
	{"format_utc", test_format_utc},
	{"clock_plausible", test_clock_plausible},
	{"tls_flags_dates", test_tls_flags_dates},
	{"err_clock_str", test_err_clock_str},
	{"psn_out_lines", test_psn_out_lines},
	{"psnc_status_names", test_psnc_status_names},
	{"psnc_wake_plan", test_psnc_wake_plan},
	{"thread_flags", test_thread_flags},
	{"cancel_rudp_stun_tcp", test_cancel_rudp_stun_tcp},
	{"psnc_stops_before_network", test_psnc_stops_before_network},
	{"qr_tables", test_qr_tables},
	{"qr_format_version", test_qr_format_version},
	{"qr_reed_solomon", test_qr_reed_solomon},
	{"qr_structure", test_qr_structure},
	{"qr_roundtrip", test_qr_roundtrip},
	{"psn_auth_pure", test_psn_auth_pure},
	{"psn_select_by_name", test_psn_select_by_name},
	{"psnc_tokens_not_cancelled", test_psnc_tokens_not_cancelled},
	{"atlas_place", test_atlas_place},
	{"atlas_fill", test_atlas_fill},
	{"toast_hold", test_toast_hold},
	{"toast_anim", test_toast_anim},
	{"logring", test_logring},
	{"logring_game_plan", test_logring_game_plan},
	{"conn_quality", test_conn_quality},
	{"bed_memo", test_bed_memo},
	{"video_loss_causes", test_video_loss_causes},
	{"text_printable", test_text_printable},
	{"text_fit", test_text_fit},
	{"settings_uri", test_settings_uri},
	{"otaprova_flag", test_otaprova_flag},
	{"otaprova_guardia", test_otaprova_guardia},
	{"otaprova_seconda_guardia", test_otaprova_seconda_guardia},
	{"dwboot_segno", test_dwboot_segno},
	{"dwboot_attesa", test_dwboot_attesa},
	{"dwboot_app_stato", test_dwboot_app_stato},
	{"dwboot_crash", test_dwboot_crash},
	{"dwboot_vivo_fermo", test_dwboot_vivo_fermo},
	{"dwboot_regola_b", test_dwboot_regola_b},
	{"dwboot_riprova", test_dwboot_riprova},
	{"dwboot_dopo_ok", test_dwboot_dopo_ok},
	{"dwboot_ripristina_fresca", test_dwboot_ripristina_fresca},
	{"dwboot_riga_misura", test_dwboot_riga_misura},
	{"otaprova_testo_utf8", test_otaprova_testo_utf8},
	{"agmenu_voci", test_agmenu_voci},
	{"agmenu_zone", test_agmenu_zone},
	{"agmenu_tocco", test_agmenu_tocco},
	{"agmenu_batteria", test_agmenu_batteria},
	{"agmenu_lingua_versione", test_agmenu_lingua_versione},
	{"agmenu_testi", test_agmenu_testi},
	{"ota_sha256", test_ota_sha256},
	{"ota_ecdsa", test_ota_ecdsa},
	{"ota_vettori", test_ota_vettori},
	{"ota_analisi", test_ota_analisi},
	{"ota_nomi", test_ota_nomi},
	{"ota_verifica", test_ota_verifica},
	{"ota_stato", test_ota_stato},
	{"ota_scrivi", test_ota_scrivi},
	{"ota_versione", test_ota_versione},
	{"ota_chiavi_compilate", test_ota_chiavi_compilate},
	{"ota_pem", test_ota_pem},
	{"scarico_url", test_scarico_url},
	{"scarico_rimando", test_scarico_rimando},
	{"scarico_intestazione", test_scarico_intestazione},
	{"scarico_range", test_scarico_range},
	{"scarico_dimensione", test_scarico_dimensione},
	{"scarico_finto_rimandi", test_scarico_finto_rimandi},
	{"scarico_finto_rifiuti", test_scarico_finto_rifiuti},
	{"scarico_finto_dimensioni", test_scarico_finto_dimensioni},
	{"scarico_finto_ripresa", test_scarico_finto_ripresa},
	{"scarico_finto_annulla_mem", test_scarico_finto_annulla_memoria},
	{"scarico_radici", test_scarico_radici},
	{"scarico_radici_annulla", test_scarico_radici_annulla},
	{"scarico_finto_revisione", test_scarico_finto_revisione},
	{"scarico_tls_gocce", test_scarico_tls_gocce},
	{"ota_piano_indirizzi", test_ota_piano_indirizzi},
	{"ota_piano_scontro", test_ota_piano_scontro},
	{"ota_piano_condizioni", test_ota_piano_condizioni},
	{"ota_piano_pronto", test_ota_piano_pronto},
	{"ota_vista_tutte", test_ota_vista_tutte},
	{"ota_vista_schermate", test_ota_vista_schermate},
	{"ota_vista_pacchetto", test_ota_vista_pacchetto},
	{"ota_vista_ricorda", test_ota_vista_ricorda},
	{"ota_vista_trovata", test_ota_vista_trovata},
	{"ota_vista_barra", test_ota_vista_barra},
	{"ota_vista_tempo", test_ota_vista_tempo},
	{"ota_vista_24_ore", test_ota_vista_24_ore},
	{"ota_vista_auto", test_ota_vista_auto},
	{"ota_vista_avvisi", test_ota_vista_avvisi},
	{"ota_testi", test_ota_testi},
	{"testi", test_testi},
	{"misure", test_misure},
	{"lista_posto", test_lista_posto},
	{"lista_tasti", test_lista_tasti},
	{"lista_dito", test_lista_dito},
	{"lista_tocco", test_lista_tocco},
	{"lista_voci", test_lista_voci},
	{"ota_rete_main", test_ota_rete_main},
	{"otaprova_guardia_scarico", test_otaprova_guardia_scarico},
	{"diario_file", test_diario_file},
	{"diario_resto", test_diario_resto},
	{"diario_righe", test_diario_righe},
	{"diario_indirizzi", test_diario_indirizzi},
	{"diario_tempi", test_diario_tempi},
	{"select_a_vuoto", test_select_a_vuoto},
	{"oi_giornale", test_oi_giornale},
	{"oi_richiesta", test_oi_richiesta},
	{"oi_classifica", test_oi_classifica},
	{"oi_decidi_avvio", test_oi_decidi_avvio},
	{"oi_decidi_aggiorna", test_oi_decidi_aggiorna},
	{"oi_piano", test_oi_piano},
	{"oi_flusso", test_oi_flusso},
	{"oi_passi", test_oi_passi},
	{"oi_menu", test_oi_menu},
	{"oi_app_viva", test_oi_app_viva},
	{"oi_tentativi_agg", test_oi_tentativi_agg},
	{"oi_gia_installato", test_oi_gia_installato},
	{"oi_fermo_prima_del_primo_file", test_oi_fermo_prima_del_primo_file},
	{"oi_file_estranei", test_oi_file_estranei},
	{"oi_non_parte", test_oi_non_parte},
	{"oi_prova_avvii", test_oi_prova_avvii},
	{"oi_riprese_contate", test_oi_riprese_contate},
	{"oi_copia_rovinata", test_oi_copia_rovinata},
	{"oi_giornale_illeggibile", test_oi_giornale_illeggibile},
	{"oi_scarto", test_oi_scarto},
	{"oi_scheda_piena", test_oi_scheda_piena},
	{"oi_aggiornamento_muore", test_oi_aggiornamento_muore},
	{"oi_dwboot_modello", test_oi_dwboot_modello},
	{"oi_sempre_interrotto", test_oi_sempre_interrotto},
	{"oi_interruzioni_2", test_oi_interruzioni_2},
	{"oi_interruzioni_5", test_oi_interruzioni_5},
	{"oi_interruzioni_10", test_oi_interruzioni_10},
	{"oi_interruzioni_ritorno", test_oi_interruzioni_ritorno},
	{"oi_guardia", test_oi_guardia},
	{"oi_guardia_cartelle", test_oi_guardia_cartelle},
	{"oi_percorsi_lunghi", test_oi_percorsi_lunghi},
	{"oi_dwboot_log", test_oi_dwboot_log},
	{"oi_dwboot_righe", test_oi_dwboot_righe},
	{"oi_dwboot_valuta", test_oi_dwboot_valuta},
	{"avvio_riga", test_avvio_riga},
	{"avvio_riga_lunghezze", test_avvio_riga_lunghezze},
	{"avvio_auto", test_avvio_auto},
	{"installa_update", test_installa_update},
	{"hkdf_sha256", test_hkdf_sha256},
	{"aes256_gcm", test_aes256_gcm},
	{"sigillo_congelati", test_sigillo_congelati},
	{"sigillo_copia", test_sigillo_copia},
	{"sigillo_giro", test_sigillo_giro},
	{"sigillo_ogni_bit", test_sigillo_ogni_bit},
	{"sigillo_perche", test_sigillo_perche},
	{"sigillo_nomi", test_sigillo_nomi},
	{"segreti", test_segreti},
	{"pulizia_pila", test_pulizia_pila},
	{"pulizia_strutture", test_pulizia_strutture},
	{"blocco", test_blocco},
	{"risveglio_partita", test_risveglio_partita},
	{"risveglio_socket", test_risveglio_socket},
	{"risveglio_sblocca", test_risveglio_sblocca},
	{"risveglio_wifi", test_risveglio_wifi},
	{"portale", test_portale},
	{"oi_guardia_sviluppo", test_oi_guardia_sviluppo},
	{"ot4_opzioni", test_ot4_opzioni},
	{"ot4_guasti", test_ot4_guasti},
	{"agmenu_tappa4", test_agmenu_tappa4},
	{"ag_percorsi_elenco", test_ag_percorsi_elenco},
	{"ag_percorsi_vietati", test_ag_percorsi_vietati},
	{"ag_percorsi_prove", test_ag_percorsi_prove},
	{"ag_percorsi_righe", test_ag_percorsi_righe},
	{"log_riservato", test_log_riservato},
	{"log_riservato_righe", test_log_riservato_righe},
};

/* Senza argomenti tutti i test (ctest). Con argomenti solo quelli il cui nome ne contiene uno: test_core https stream */
int main(int argc, char **argv)
{
	for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		bool scelto = argc < 2;
		for (int a = 1; a < argc && !scelto; a++)
			scelto = strstr(tests[i].name, argv[a]) != NULL;
		if (!scelto)
			continue;
		int before = dwtest_failures;
		tests[i].fn();
		printf("%-28s %s\n", tests[i].name, dwtest_failures == before ? "ok" : "FALLITO");
	}
	printf("\n%d controlli, %d falliti\n", dwtest_checks, dwtest_failures);
	return dwtest_failures ? 1 : 0;
}
