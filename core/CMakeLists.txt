# SPDX-License-Identifier: AGPL-3.0-or-later
add_library(dwcore STATIC
  src/common.c
  src/log.c
  src/net.c
  src/http.c
  src/crypto.c
  src/rpcrypt.c
  src/stats.c
  src/ping.c
  src/discovery.c
  src/regist.c
  src/ctrl.c
  src/session.c
  src/connect.c
  src/proto.c
  src/gkcrypt.c
  src/takion.c
  src/stream.c
  src/mic.c
  src/voice.c
  src/fec.c
  src/video.c
  src/audio.c
  src/aplay.c
  src/h264.c
  src/input.c
  src/json.c
  src/psn.c
  src/psn_rp.c
  src/stun.c
  src/ws.c
  src/rudp.c
  src/psn_punch.c
  src/thread.c
  src/qr.c
  src/atlas.c
  src/toast.c
  # misure dell'interfaccia e movimento del menu principale (parte pura)
  src/misure.c
  src/lista.c
  src/uitext.c
  src/sysuri.c
  src/logring.c
  # client HTTPS (TLS + X.509) per il gioco fuori casa e ciò che lo usa (WebSocket,
  # chiamate PSN): PC e Vita (sulla Vita: sceNetResolver, CA in app0:certs/)
  src/https.c
  src/ws_conn.c
  src/psn_net.c
  src/psn_push.c
  src/psn_connect.c
  src/psn_auth.c
  # aggiornamenti OTA (tappa 2): manifesto firmato, verifica, stato salvato, chiavi compilate
  src/ota_manifesto.c
  src/ota_chiavi.c
  # aggiornamenti OTA (tappa 3): scaricamento HTTPS su file o in memoria, radici di riserva;
  # indirizzi dei canali, condizioni dello scaricamento, stato "pronto"
  src/scarico.c
  src/ota_piano.c
  # aggiornamenti OTA (tappa 4): giornale, installazione e ritorno indietro (PC e PSVITA)
  src/ota_installa.c
  # aggiornamenti OTA (tappa 6): le scelte della pagina Aggiornamenti, senza disegno né file
  src/ota_vista.c
  # la riga del plugin d'avvio nel config.txt di taiHEN (solo il testo)
  src/avvio_riga.c
  # dati salvati cifrati e legati alla PSVITA (formato dei dati 2): la busta e i nomi dei file, senza file
  src/sigillo.c
  # dopo uno standby: la partita c'è ancora? il Wi-Fi è tornato? (solo decisioni)
  src/risveglio.c
  # la rete Wi-Fi ha una pagina di accesso (hotel, bar)?
  src/portale.c
  ${PROJECT_SOURCE_DIR}/third_party/rp_keys/rp_keys.c
  ${PROJECT_SOURCE_DIR}/third_party/psn_oauth/psn_oauth.c
)

target_include_directories(dwcore
  PUBLIC include
  PRIVATE ${PROJECT_SOURCE_DIR}/third_party/rp_keys ${PROJECT_SOURCE_DIR}/third_party/psn_oauth)

# Chiavi pubbliche OTA da chiavi/*.pub.pem (cmake/ota_chiavi.cmake) in un header generato per
# src/ota_chiavi.c. La chiave di prova: sul PC sempre (dwcli e test scelgono a runtime), sulla PSVITA
# solo nelle build di sviluppo (DW_SVILUPPO): nelle build pubbliche non è nel binario.
include(${PROJECT_SOURCE_DIR}/cmake/ota_chiavi.cmake)
if(NOT VITA OR DW_SVILUPPO)
  set(DW_OTA_CON_PROVA ON)
else()
  set(DW_OTA_CON_PROVA OFF)
endif()
dw_ota_genera_chiavi("${CMAKE_CURRENT_BINARY_DIR}/generato/dw_ota_chiavi.h" ${DW_OTA_CON_PROVA})
# Indirizzo del canale prova (src/ota_piano.c): il repository di chi sviluppa, da locale.txt (CMakeLists.txt principale).
# Come la chiave di prova, nelle build pubbliche della PSVITA non è nel binario.
if(DW_OTA_CON_PROVA AND NOT DW_REPO_PROVA_USATO STREQUAL "")
  target_compile_definitions(dwcore PRIVATE "DW_REPO_PROVA=\"${DW_REPO_PROVA_USATO}\"")
endif()
# Radici TLS di riserva degli scaricamenti OTA (cmake/ota_radici.cmake): i certificati di
# third_party/ca-certs/ota-ca.pem compilati nel programma, per src/scarico.c
include(${PROJECT_SOURCE_DIR}/cmake/ota_radici.cmake)
dw_ota_genera_radici("${PROJECT_SOURCE_DIR}/third_party/ca-certs/ota-ca.pem"
  "${CMAKE_CURRENT_BINARY_DIR}/generato/dw_ota_radici.h")
target_include_directories(dwcore PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generato)

# Mbed TLS (Apache-2.0). Sulla PSVITA la 3.6.8 compilata da scripts/mbedtls.ps1 in build-mbedtls/vita (la chiama
# scripts/build-vita.ps1): quella di VitaSDK è la 3.6.5, con difetti corretti dopo. Sul PC quella di MSYS2 UCRT64 nei
# percorsi standard, oppure, con -DDW_MBEDTLS_DIR=<progetto>/build-mbedtls/pc (scripts/mbedtls.ps1 -Pc), la stessa
# della PSVITA. L'ordine conta per le librerie statiche: TLS usa X.509, X.509 usa crypto.
set(DW_MBEDTLS_VERSIONE 3.6.8)
if(VITA AND NOT DW_MBEDTLS_DIR)
  set(DW_MBEDTLS_DIR "${PROJECT_SOURCE_DIR}/build-mbedtls/vita")
endif()
if(DW_MBEDTLS_DIR)
  set(_info "${DW_MBEDTLS_DIR}/include/mbedtls/build_info.h")
  set(_v "")
  if(EXISTS "${_info}")
    file(STRINGS "${_info}" _v REGEX "#define MBEDTLS_VERSION_STRING ")
  endif()
  if(NOT _v MATCHES "\"${DW_MBEDTLS_VERSIONE}\"")
    message(FATAL_ERROR "Mbed TLS ${DW_MBEDTLS_VERSIONE} non trovata in ${DW_MBEDTLS_DIR}: prima scripts/mbedtls.ps1")
  endif()
  target_include_directories(dwcore BEFORE PUBLIC "${DW_MBEDTLS_DIR}/include")
  target_link_libraries(dwcore PUBLIC "${DW_MBEDTLS_DIR}/lib/libmbedtls.a" "${DW_MBEDTLS_DIR}/lib/libmbedx509.a"
    "${DW_MBEDTLS_DIR}/lib/libmbedcrypto.a")
  message(STATUS "Mbed TLS ${DW_MBEDTLS_VERSIONE} da ${DW_MBEDTLS_DIR}")
else()
  target_link_libraries(dwcore PUBLIC mbedtls mbedx509 mbedcrypto)
endif()

if(WIN32)
  target_link_libraries(dwcore PUBLIC ws2_32 iphlpapi bcrypt)
  target_compile_definitions(dwcore PUBLIC WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
elseif(VITA)
  # pthread: il Mbed TLS di VitaSDK è compilato con MBEDTLS_THREADING_PTHREAD
  target_link_libraries(dwcore PUBLIC SceNet_stub SceNetCtl_stub SceSysmodule_stub SceKernelThreadMgr_stub pthread)
  # GHASH NEON e AES in assembly di OpenSSL (Apache-2.0, third_party/openssl): solo
  # sulla Vita, per la crittografia dello stream; sul PC resta Mbed TLS
  enable_language(ASM)
  target_sources(dwcore PRIVATE
    ${PROJECT_SOURCE_DIR}/third_party/openssl/ghash-armv4.S
    ${PROJECT_SOURCE_DIR}/third_party/openssl/aes-armv4.S)
  target_include_directories(dwcore PRIVATE ${PROJECT_SOURCE_DIR}/third_party/openssl/include)
  target_compile_definitions(dwcore PUBLIC DW_OPENSSL_ARM)
endif()
