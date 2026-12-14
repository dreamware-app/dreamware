# SPDX-License-Identifier: AGPL-3.0-or-later
# App per PS Vita: moduli comuni (dwvita), app di prova (probe), client e Dreamware Aggiornamento.
if(DEFINED VITASDK)
  set(DW_VITASDK "${VITASDK}")
else()
  set(DW_VITASDK "$ENV{VITASDK}")
endif()
include("${DW_VITASDK}/share/vita.cmake" REQUIRED)
# Le macro di vita.cmake mettono nella cache il valore che queste opzioni hanno alla loro prima chiamata, e da lì in poi
# unset() torna a quel valore. Vuote da subito: se no in una cartella di build nuova il primo programma compilato (nella
# build pubblica un plugin, con i suoi export) lascerebbe le sue opzioni a tutti gli altri.
foreach(DW_F VITA_ELF_CREATE_FLAGS VITA_MAKE_FSELF_FLAGS VITA_MKSFOEX_FLAGS VITA_PACK_VPK_FLAGS)
  set(${DW_F} "" CACHE INTERNAL "opzioni di vita.cmake: le decide vita/CMakeLists.txt, programma per programma")
endforeach()

# --- versione (i tre set() del CMakeLists.txt principale): header, APP_VER e versione.txt ---
if(NOT DW_VERSIONE MATCHES "^([0-9]|[1-9][0-9])\\.([0-9]|[1-9][0-9])$")
  message(FATAL_ERROR "DW_VERSIONE \"${DW_VERSIONE}\": serve \"maggiore.minore\", ognuno da 0 a 99")
endif()
set(DW_VER_MAGGIORE "${CMAKE_MATCH_1}")
set(DW_VER_MINORE "${CMAKE_MATCH_2}")
if(NOT DW_SERIE MATCHES "^[1-9][0-9]*$" OR NOT DW_FORMATO_DATI MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "DW_SERIE (${DW_SERIE}) e DW_FORMATO_DATI (${DW_FORMATO_DATI}): interi da 1 in su")
endif()
# APP_VER del param.sfo: maggiore.minore con due cifre ciascuno ("0.2" -> "00.02")
string(LENGTH "${DW_VER_MAGGIORE}" DW_LEN)
if(DW_LEN EQUAL 1)
  set(DW_VER_MAGGIORE "0${DW_VER_MAGGIORE}")
endif()
string(LENGTH "${DW_VER_MINORE}" DW_LEN)
if(DW_LEN EQUAL 1)
  set(DW_VER_MINORE "0${DW_VER_MINORE}")
endif()
set(DW_APP_VER "${DW_VER_MAGGIORE}.${DW_VER_MINORE}")
# build di sviluppo o pubblica (opzione DW_SVILUPPO): DW_BUILD_SVILUPPO in dw_versione.h, build= in versione.txt
if(DW_SVILUPPO)
  set(DW_BUILD_SVILUPPO 1)
  set(DW_BUILD "sviluppo")
else()
  set(DW_BUILD_SVILUPPO 0)
  set(DW_BUILD "pubblica")
endif()
# dw_versione.h nella cartella di build (solo #define, solo per il client);
# versione.txt nella radice dei due VPK (lo aggiunge scripts/build-vita.ps1), sempre con a capo LF
set(DW_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generato")
configure_file(dw_versione.h.in "${DW_GEN_DIR}/dw_versione.h" @ONLY NEWLINE_STYLE LF)
configure_file(versione.txt.in "${CMAKE_CURRENT_BINARY_DIR}/versione.txt" @ONLY NEWLINE_STYLE LF)
message(STATUS "Dreamware ${DW_VERSIONE} (serie ${DW_SERIE}, formato dei dati ${DW_FORMATO_DATI}, APP_VER ${DW_APP_VER}, build ${DW_BUILD})")
if(DW_PROVA_FORMATO)
  message(STATUS "PROVA: formato dei dati ${DW_FORMATO_DICHIARATO} dichiarato in versione.txt (nei programmi ${DW_FORMATO_DATI})")
endif()
# varianti di prova dei plugin: per tutti i programmi, perché il client deve avere compilati i numeri dei suoi
# plugin (dwps.h, dwboot_ota.h)
foreach(DW_P DWPS DWBOOT)
  if(DW_PROVA_${DW_P})
    string(TOUPPER "${DW_PROVA_${DW_P}}" DW_QUALE)
    add_compile_definitions(DW_PROVA_${DW_P}=1 DW_PROVA_${DW_P}_${DW_QUALE}=1)
    message(STATUS "PROVA: ${DW_P} ${DW_PROVA_${DW_P}}")
  endif()
endforeach()

# Stub della modalità low-delay del decoder (vita/stubs/SceVideodecLowDelay.yml):
# generato con vita-libs-gen alla configurazione e compilato qui.
set(DW_STUB_DIR "${CMAKE_CURRENT_BINARY_DIR}/stubs")
execute_process(
  COMMAND "${DW_VITASDK}/bin/vita-libs-gen" -c "${CMAKE_CURRENT_SOURCE_DIR}/stubs/SceVideodecLowDelay.yml" "${DW_STUB_DIR}"
  RESULT_VARIABLE DW_STUB_RESULT)
if(NOT DW_STUB_RESULT EQUAL 0)
  message(FATAL_ERROR "vita-libs-gen fallito (${DW_STUB_RESULT})")
endif()
file(GLOB DW_LOWDELAY_ASM "${DW_STUB_DIR}/*.S")
enable_language(ASM)
add_library(dw_lowdelay_stub STATIC ${DW_LOWDELAY_ASM})
target_compile_definitions(dw_lowdelay_stub PRIVATE GEN_WEAK_EXPORTS=0)

# --- moduli comuni: sessione di gioco (stream, decoder, audio, input), grafica, font, TLS ---
add_library(dwvita STATIC
  common/stream_run.c
  common/registro.c
  common/video_vita.c
  common/videodec_async.c
  common/wifi_vita.c
  common/audio_vita.c
  common/mic_vita.c
  common/uisound.c
  common/input_vita.c
  common/gfx.c
  common/font_vita.c
  common/ui_gpu.c
  common/tls_vita.c
  common/psn_vita.c
  common/file_sicuro.c
  common/segreti.c
  common/ota_stato_vita.c
  common/ota_condizioni.c
  common/lingua_vita.c
  common/ota_installa_vita.c)
target_include_directories(dwvita PUBLIC common ../plugins/dwps)
# Strumenti di sviluppo di Dreamware (registro e comandi dal PC, prove, misure, cose finte, catture): 1 nella build di
# sviluppo, 0 nella pubblica, per dwvita e per tutti i programmi che la usano. Nella pubblica i sorgenti che sono solo
# strumenti non si compilano (devlink.c qui, asynctest.c, otaprova.c e diario_rete.c nel client) e il resto è dentro
# "#if DW_STRUMENTI": niente è affidato all'ottimizzatore, e scripts/build-vita.ps1 controlla le parole nei programmi.
# Non sta in dw_versione.h perché dwvita e Dreamware Aggiornamento non lo includono.
if(DW_SVILUPPO)
  target_sources(dwvita PRIVATE common/devlink.c)
  target_compile_definitions(dwvita PUBLIC DW_STRUMENTI=1)
else()
  target_compile_definitions(dwvita PUBLIC DW_STRUMENTI=0)
endif()
# percorsi dello stato OTA in ux0:data/dreamware-ota (dwboot_ota.h, ota_stato_vita.c, ota_percorsi.h)
target_include_directories(dwvita PRIVATE ../plugins/dwboot)
# nomi dei server PSN per la prova TLS (tls_vita.c)
target_include_directories(dwvita PRIVATE ${PROJECT_SOURCE_DIR}/third_party/psn_oauth)
# FreeType (font TTF dei titoli, font_vita.c): le intestazioni stanno in include/freetype2
target_include_directories(dwvita PRIVATE "${DW_VITASDK}/arm-vita-eabi/include/freetype2")
# il motore 2D è nel ciclo più caldo dell'interfaccia del processore: -O3 per vettorizzare (NEON)
set_source_files_properties(common/gfx.c PROPERTIES COMPILE_OPTIONS "-O3")
target_link_libraries(dwvita PUBLIC
  dwcore
  dw_lowdelay_stub
  vita2d
  freetype
  png16
  jpeg
  z
  bz2
  SceGxm_stub
  SceCommonDialog_stub
  ScePgf_stub
  SceAppUtil_stub
  SceAppMgr_stub
  SceDisplay_stub
  SceCtrl_stub
  ScePower_stub
  SceSysmem_stub
  SceKernelThreadMgr_stub
  SceLibKernel_stub
  SceIofilemgr_stub
  SceProcessmgr_stub
  SceVideodec_stub
  SceTouch_stub
  SceSysmodule_stub
  SceAudio_stub
  SceAudioIn_stub
  SceShellSvc_stub
  ScePvf_stub
  SceRtc_stub
  SceAVConfig_stub
  SceRegistryMgr_stub
  taihen_stub
  SceWlanBt_stub_weak
  opus
  m)

# --gc-sections toglie il codice inutilizzato (vedi CMakeLists.txt principale);
# --strip-debug: le informazioni di debug non servono sulla console;
# __sce_headroom: spazio garantito fra la fine del codice e il segmento dati per
# i dati SCE che vita-elf-create aggiunge in coda al codice (~3,5 KB oggi). Senza,
# quando la fine del codice cadeva a meno di ~3,5 KB dal confine di 64 KiB del
# segmento dati, vita-elf-create falliva e (per un suo bug) andava in crash con
# 0xC0000374 nascondendo il messaggio. 16 KiB: ~2000 funzioni importate, costo zero.
function(dw_vita_link_options target)
  target_link_options(${target} PRIVATE "-Wl,--gc-sections" "-Wl,--strip-debug"
    "-Wl,--defsym,__sce_headroom=0x4000" "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/${target}.map")
endfunction()

# --- app di prova: rete, discovery, stream, misure (solo sviluppo: la build pubblica non la compila) ---
if(DW_SVILUPPO)
  set(PROBE_TITLEID "DRMWPROBE")
  set(PROBE_VERSION "00.02")

  add_executable(dwprobe probe/main.c probe/stream_test.c probe/xmb_demo.c)
  target_link_libraries(dwprobe PRIVATE dwvita)
  dw_vita_link_options(dwprobe)

  # UNSAFE dal 2026-12-10: la prova OTA 2c legge e scrive in ux0:data e in ux0:app/DRMW00001,
  # come farà l'app d'aggiornamento (un'app "sicura" non vede ux0:data)
  vita_create_self(dwprobe.self dwprobe UNSAFE)
  vita_create_vpk(dwprobe.vpk ${PROBE_TITLEID} dwprobe.self
    VERSION ${PROBE_VERSION}
    NAME "Dreamware Probe")
endif()

# --- il client: Dreamware ---
set(CLIENT_TITLEID "DRMW00001")

# --- plugin kernel dwps: il tasto PS della Vita per Dreamware (plugins/dwps) ---
add_executable(dwps ../plugins/dwps/main.c)
target_link_libraries(dwps
  taihenForKernel_stub
  SceCtrlForDriver_stub
  SceSysmemForDriver_stub
  SceSysrootForKernel_stub
  SceThreadmgrForDriver_stub
  SceSysclibForDriver_stub)
# modulo kernel: niente libc né file di avvio dell'utente
target_compile_options(dwps PRIVATE -fno-builtin -fno-tree-loop-distribute-patterns)
set_target_properties(dwps PROPERTIES LINK_FLAGS "-nostdlib")
# --strip-debug: le sezioni .debug_* contengono i percorsi dei sorgenti e della cartella di build e
# vita-make-fself mette nella SELF un'impronta di tutto l'ELF: senza, lo stesso codice compilato in
# un'altra cartella darebbe un plugin diverso (build riproducibili, specifica OTA tappa 2, 7b)
target_link_options(dwps PRIVATE "-Wl,--strip-debug")
unset(VITA_MAKE_FSELF_FLAGS)
unset(VITA_ELF_CREATE_FLAGS)
# Il .yml si copia nella cartella di build e si passa con un percorso relativo (il
# comando gira lì): vita-elf-create spezza agli spazi il percorso assoluto che
# CONFIG costruirebbe ("Progetti Claude"), e l'opzione MODULE_ENTRY (-m) legge male i nomi.
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../plugins/dwps/exports.yml ${CMAKE_CURRENT_BINARY_DIR}/dwps_exports.yml COPYONLY)
set(VITA_ELF_CREATE_FLAGS "-e dwps_exports.yml")
vita_create_self(dwps.skprx dwps UNSAFE)

# --- plugin d'avvio dwboot: apre Dreamware all'accensione (plugins/dwboot, *main di SceShell) ---
add_executable(dwboot ../plugins/dwboot/main.c)
target_link_libraries(dwboot
  taihen_stub
  SceAppMgr_stub
  ScePower_stub
  SceAVConfig_stub
  SceCtrl_stub
  SceIofilemgr_stub
  SceLibKernel_stub
  SceKernelModulemgr_stub
  SceRegistryMgr_stub
  SceKernelThreadMgr_stub
  gcc)
# plugin utente: niente libc né file di avvio dell'app (solo funzioni del sistema)
target_compile_options(dwboot PRIVATE -fno-builtin -fno-tree-loop-distribute-patterns)
set_target_properties(dwboot PROPERTIES LINK_FLAGS "-nostartfiles -nostdlib")
# come dwps: niente percorsi nei byte del plugin (build riproducibili)
target_link_options(dwboot PRIVATE "-Wl,--strip-debug")
# niente dw_versione.h: versione e serie di Dreamware restano fuori dai byte di dwboot.suprx, così
# un aggiornamento che non cambia dwboot non lo sostituisce (specifica OTA tappa 2, 7a)
unset(VITA_MAKE_FSELF_FLAGS)
unset(VITA_ELF_CREATE_FLAGS)
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/../plugins/dwboot/exports.yml ${CMAKE_CURRENT_BINARY_DIR}/dwboot_exports.yml COPYONLY)
set(VITA_ELF_CREATE_FLAGS "-e dwboot_exports.yml")
vita_create_self(dwboot.suprx dwboot UNSAFE)

# --- programma di prova delle prove OTA (solo sviluppo): app0:otaprova.self, lanciato da "otaprova lancia" ---
# Solo nella build di sviluppo: la build pubblica non lo compila e il suo VPK non lo contiene.
if(DW_SVILUPPO)
  add_executable(otaprova otaprova/main.c)
  target_link_libraries(otaprova PRIVATE dwvita)
  dw_vita_link_options(otaprova)
  unset(VITA_MAKE_FSELF_FLAGS)
  unset(VITA_ELF_CREATE_FLAGS)   # altrimenti erediterebbe gli export di dwboot
  vita_create_self(otaprova.self otaprova UNSAFE)   # stessi permessi del client (prova 5 realistica)
endif()

# client/ota_installa.c e client/ota_rete.c: aggiornamenti OTA veri (installazione, tappa 4; ricerca e scaricamento,
# tappa 6); client/avvio_auto.c: la riga del plugin d'avvio in config.txt; client/installa_update.c: Dreamware Update
# installata da Dreamware, se manca (ScePromoterUtil). Anche nella build pubblica; gli altri sorgenti (prove e strumenti) solo
# nella build di sviluppo, più sotto
add_executable(dwclient client/main.c client/ota_installa.c client/ota_rete.c client/avvio_auto.c client/installa_update.c)
target_link_libraries(dwclient PRIVATE dwvita taihen_stub ScePromoterUtil_stub)
target_include_directories(dwclient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../plugins/dwps)
# segni degli aggiornamenti OTA in comune con dwboot e con Dreamware Aggiornamento (dwboot_ota.h)
target_include_directories(dwclient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../plugins/dwboot)
# dw_versione.h (generato: la versione dei Crediti e del registro)
target_include_directories(dwclient PRIVATE ${DW_GEN_DIR})
# Prove e strumenti: la build pubblica non li compila e non vede neanche le loro cartelle.
if(DW_SVILUPPO)
  # prova da banco del decoder, prove OTA ("otaprova ..."), diario di rete su file ("otaprova diario")
  target_sources(dwclient PRIVATE client/asynctest.c client/otaprova.c client/diario_rete.c)
  # nomi in comune con il programma di prova (otaprova_comune.h): solo il client, non dwvita
  target_include_directories(dwclient PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/otaprova)
  # "otaprova vettori": gli stessi vettori dei test sul PC (core/tests/vectors_ota.h, ota_vettori_esegui.h)
  target_include_directories(dwclient PRIVATE ${PROJECT_SOURCE_DIR}/core/tests)
endif()
dw_vita_link_options(dwclient)

# UNSAFE: luminosità (SceAVConfig) e registro di sistema sono API riservate
# alle app con permessi estesi (con -s il registro risponde 0x80010058).
# vita_create_self è una macro e accumula i flag nelle variabili del chiamante:
# senza azzerarle il client erediterebbe il -s (app "sicura") di dwprobe.
unset(VITA_MAKE_FSELF_FLAGS)
unset(VITA_ELF_CREATE_FLAGS)
vita_create_self(dwclient.self dwclient UNSAFE)
# anche le opzioni del VPK si accumulano tra una chiamata e l'altra della macro
unset(VITA_MKSFOEX_FLAGS)
unset(VITA_PACK_VPK_FLAGS)
# APP_VER del param.sfo dalla versione unica (DW_APP_VER, "00.02"). Sulla console il param.sfo
# cambia solo con un'installazione del VPK: il deploy e gli aggiornamenti sostituiscono i file
# senza sce_sys, quindi la versione vera è versione.txt (proposta OTA, 4.2, "Limite")
vita_create_vpk(dwclient.vpk ${CLIENT_TITLEID} dwclient.self
  VERSION ${DW_APP_VER}
  NAME "Dreamware")
# dwps.skprx entra nel VPK con scripts/build-vita.ps1: l'opzione FILE della macro non
# mette le virgolette ai percorsi e vita-pack-vpk va in crash con "Progetti Claude"
# (anche otaprova.self, il programma di prova delle prove OTA, solo nella build di sviluppo, e
# versione.txt)
add_dependencies(dwclient.vpk-vpk dwps.skprx-self dwboot.suprx-self)
if(DW_SVILUPPO)
  add_dependencies(dwclient.vpk-vpk otaprova.self-self)
endif()

# --- Dreamware Aggiornamento (DRMW00002): la seconda app della strada B degli aggiornamenti OTA ---
# Per l'utente si chiama "Dreamware Update" in tutte le lingue: NAME qui sotto (la bolla) e AGM_NOME in
# aggiorna/menu_logica.h (lo schermo). Nel codice e nei registri resta il nome di prima.
# (vita/aggiorna: installazione e ritorno indietro veri, installa.c; menu di emergenza, aperta dalla bolla senza
# richieste: menu.c, logica in menu_logica.h provata anche sul PC). La prima installazione la fa Dreamware con la copia che ha
# nel suo VPK (client/installa_update.h), o si fa a mano con VitaShell; gli aggiornamenti con
# scripts/deploy-vita.ps1 -TitleId DRMW00002.
set(AGG_TITLEID "DRMW00002")

add_executable(dwaggiorna aggiorna/main.c aggiorna/schermo.c aggiorna/menu.c aggiorna/installa.c aggiorna/lingua.c
  aggiorna/sveglia.c)
target_link_libraries(dwaggiorna PRIVATE dwvita)
# Strumenti di sviluppo di DRMW00002: prove della strada B (prove.c), interruzioni, guasti e misure (otaprova_tappa4.h),
# rete e registro dal PC. La build pubblica non li compila e non vede neanche la cartella otaprova. Una definizione a
# parte e non dw_versione.h, che porterebbe la versione nei byte dell'eboot.bin.
if(DW_SVILUPPO)
  target_sources(dwaggiorna PRIVATE aggiorna/prove.c)
  target_include_directories(dwaggiorna PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/otaprova)
  target_compile_definitions(dwaggiorna PRIVATE DW_AGG_SVILUPPO=1)
  # build di prova con un eboot.bin diverso (-ProvaAggiorna): riga "build di prova serie N" in main.c
  if(DW_PROVA_AGGIORNA)
    target_compile_definitions(dwaggiorna PRIVATE DW_AGG_PROVA_SERIE=${DW_PROVA_SERIE})
  endif()
else()
  target_compile_definitions(dwaggiorna PRIVATE DW_AGG_SVILUPPO=0)
endif()
# dwboot_ota.h (i segni, per la guardia dei percorsi ag_percorsi.h). Niente dw_versione.h: la versione
# la legge a runtime dal proprio versione.txt, fuori dai byte (specifica OTA tappa 2, 7a)
target_include_directories(dwaggiorna PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../plugins/dwboot)
dw_vita_link_options(dwaggiorna)
unset(VITA_MAKE_FSELF_FLAGS)
unset(VITA_ELF_CREATE_FLAGS)   # altrimenti erediterebbe gli export di dwboot
# UNSAFE: un'app "sicura" non vede ux0:data e non scrive nella cartella di Dreamware (prova 2c)
vita_create_self(dwaggiorna.self dwaggiorna UNSAFE)
unset(VITA_MKSFOEX_FLAGS)
unset(VITA_PACK_VPK_FLAGS)
# icona e pagina della bolla (vita/sce_sys), licenze e versione.txt le aggiunge scripts/build-vita.ps1, come per il
# client. APP_VER come il client (la stessa versione unica)
vita_create_vpk(dwaggiorna.vpk ${AGG_TITLEID} dwaggiorna.self
  VERSION ${DW_APP_VER}
  NAME "Dreamware Update")
