# SPDX-License-Identifier: AGPL-3.0-or-later
add_executable(test_core test_main.c test_common.c test_discovery.c test_crypto.c test_regist.c test_stats.c test_session.c test_takion.c test_video.c test_audio.c test_aplay.c test_input.c test_h264.c test_json.c test_psn.c test_stun.c test_ws.c test_psn_rp.c test_psn_punch.c test_https.c test_psn_connect.c test_qr.c test_psn_auth.c test_atlas.c test_toast.c test_mic.c test_stream.c test_https_finto.c test_voice.c test_uitext.c test_sysuri.c test_otaprova.c test_agmenu.c test_ota.c test_scarico.c test_ota_piano.c test_ota_vista.c test_ota_testi.c test_ota_rete.c test_ota_installa.c test_ota_percorsi.c test_ag_percorsi.c test_agmenu_tappa4.c test_otaprova_tappa4.c test_diario.c test_avvio_riga.c test_avvio_auto.c test_sigillo.c test_pulizia.c test_segreti.c test_blocco.c test_installa_update.c test_testi.c test_risveglio.c test_portale.c test_lista.c test_misure.c)
target_link_libraries(test_core PRIVATE dwcore)
# vita/otaprova, plugins/dwps e plugins/dwboot: la guardia dei percorsi delle prove OTA
# (otaprova_guardia.h, solo sviluppo) e il segno aggiornamento.in_corso letto da dwboot
# (dwboot_ota.h), che non usano funzioni Sce e si provano anche qui; vita/aggiorna: la logica
# del menu di emergenza di Dreamware Aggiornamento (menu_logica.h, test_agmenu.c) e la guardia dei suoi
# percorsi (ag_percorsi.h, test_ag_percorsi.c); vita/common: nomi e
# guardia dei percorsi dell'installazione OTA (ota_percorsi.h, test_ota_percorsi.c)
target_include_directories(test_core PRIVATE ${PROJECT_SOURCE_DIR}/third_party/psn_oauth
  ${PROJECT_SOURCE_DIR}/third_party/rp_keys ${PROJECT_SOURCE_DIR}/vita/otaprova ${PROJECT_SOURCE_DIR}/plugins/dwps
  ${PROJECT_SOURCE_DIR}/plugins/dwboot ${PROJECT_SOURCE_DIR}/vita/aggiorna ${PROJECT_SOURCE_DIR}/vita/common)
# finto_sceio.h per vita/client/avvio_auto.c, vita/common/segreti.c e, con finto_promoter.h, vita/client/installa_update.c: provati
# qui con i file finti (test_avvio_auto.c, test_segreti.c, test_installa_update.c)
target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# righe del registro di dwboot lette dal client (test_ota_percorsi.c controlla che ci siano ancora)
target_compile_definitions(test_core PRIVATE
  "DW_TEST_DWBOOT_C=\"${PROJECT_SOURCE_DIR}/plugins/dwboot/main.c\"")
# sorgente del client: test_ota_rete.c controlla da dove parte la rete degli aggiornamenti
target_compile_definitions(test_core PRIVATE
  "DW_TEST_MAIN_C=\"${PROJECT_SOURCE_DIR}/vita/client/main.c\"")
# sorgenti delle due app: test_testi.c cerca le frasi scritte fuori dalle tabelle
target_compile_definitions(test_core PRIVATE "DW_TEST_VITA_DIR=\"${PROJECT_SOURCE_DIR}/vita\"")
# file delle CA vero per le prove della sequenza PSN (nessuna connessione: solo la configurazione TLS)
target_compile_definitions(test_core PRIVATE
  "DW_TEST_CA_PEM=\"${PROJECT_SOURCE_DIR}/third_party/ca-certs/psn-ca.pem\"")
# chiavi pubbliche OTA (test_ota.c: la chiave di prova compilata è quella di chiavi/ota-prova.pub.pem)
target_compile_definitions(test_core PRIVATE "DW_TEST_CHIAVI_DIR=\"${PROJECT_SOURCE_DIR}/chiavi\"")
# repository delle prove compilato nel core, "" se locale.txt non lo dice (test_ota_piano.c)
target_compile_definitions(test_core PRIVATE "DW_TEST_REPO_PROVA=\"${DW_REPO_PROVA_USATO}\"")
# radici TLS degli aggiornamenti OTA (test_scarico.c: il file e le radici di riserva compilate)
target_compile_definitions(test_core PRIVATE
  "DW_TEST_OTA_CA_PEM=\"${PROJECT_SOURCE_DIR}/third_party/ca-certs/ota-ca.pem\"")
add_test(NAME core COMMAND test_core)
