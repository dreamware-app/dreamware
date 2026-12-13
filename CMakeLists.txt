# Dreamware — client Remote Play per PS Vita
# SPDX-License-Identifier: AGPL-3.0-or-later
cmake_minimum_required(VERSION 3.16)
project(dreamware C)

# Versione di Dreamware: si cambia solo qui (research_notes/Aggiornamenti OTA/proposta.md, 4.6).
# Da questi tre valori vita/CMakeLists.txt genera dw_versione.h (solo il client: dwboot e Dreamware
# Aggiornamento li tengono fuori dai loro byte), APP_VER del param.sfo dei due VPK ("01.00") e
# versione.txt nella radice dei due VPK (Dreamware Aggiornamento ci legge la sua versione).
# Restano a parte i numeri d'interfaccia dei plugin (DWPS_VERSION in plugins/dwps/dwps.h,
# DW_DWBOOT_NUMERO in plugins/dwboot/dwboot_ota.h): il client li confronta con quelli installati. Crescono
# a ogni cambio dei byte (plugins/impronte.txt, scripts/controlla-plugin.ps1).
# - versione per l'utente, "maggiore.minore" (ognuno da 0 a 99): Crediti, registro, versione.txt
set(DW_VERSIONE "1.1")
# - serie: un intero che cresce di 1 a ogni versione pubblicata (gli aggiornamenti confrontano
#   questo, non il testo della versione). La 1.0 è la serie 10: le prove prima della 1.0 sono arrivate alla 6, e una
#   PSVITA che ha visto una serie rifiuta quelle più basse. Poi 1.1 = 11, 1.2 = 12 e così via (docs/FIRMA.md, 6.1)
set(DW_SERIE 11)
# - formato più alto dei dati in ux0:data/dreamware che questa versione sa leggere, oltre a tutti quelli di prima:
#   cresce solo quando cambia il formato e non scende mai (docs/FIRMA.md, 6.1). Gli aggiornamenti via rete rifiutano solo
#   un formato più basso di quello installato (dw_ota_formato_ok); il ritorno alla versione di prima è sempre permesso
set(DW_FORMATO_DATI 1)

# Build di sviluppo o pubblica (specifica OTA, tappa 2). Spenta di serie: chi si dimentica ottiene la
# build sicura. Accesa: strumenti di sviluppo e chiave OTA di prova nei binari per la PSVITA (canale
# prova); scripts/build-vita.ps1 la accende di serie e la spegne con -Pubblica. Finisce in versione.txt
# (build=sviluppo|pubblica) e in dw_versione.h (DW_BUILD_SVILUPPO). Sul PC (core, dwcli, test) non
# cambia le chiavi: lì ci sono sempre tutte e si sceglie a runtime (dwcli --pubblica).
option(DW_SVILUPPO "Build di sviluppo (strumenti di sviluppo, chiave OTA di prova); spenta = pubblica" OFF)

# Build di prova degli aggiornamenti OTA (tappa 4): lo stesso codice con una serie più alta, da installare
# sopra la build normale (scripts/build-vita.ps1 -ProvaSerie N, poi scripts/prova-locale.ps1). Solo con
# DW_SVILUPPO=ON; i tre set() qui sopra non si toccano. Vuota = build normale.
set(DW_PROVA_SERIE "" CACHE STRING "Solo sviluppo: serie N (versione 0.N) della build di prova degli aggiornamenti")
# cambia anche l'eboot.bin di Dreamware Aggiornamento (riga "build di prova serie N"): senza, di DRMW00002
# cambia solo versione.txt
option(DW_PROVA_AGGIORNA "Solo con DW_PROVA_SERIE: anche l'eboot.bin di Dreamware Aggiornamento diverso" OFF)
if(NOT DW_PROVA_SERIE STREQUAL "")
  if(NOT DW_SVILUPPO)
    message(FATAL_ERROR "DW_PROVA_SERIE=${DW_PROVA_SERIE}: solo nelle build di sviluppo (DW_SVILUPPO=ON)")
  endif()
  if(NOT DW_PROVA_SERIE MATCHES "^[1-9][0-9]?$" OR NOT DW_PROVA_SERIE GREATER DW_SERIE)
    message(FATAL_ERROR "DW_PROVA_SERIE=${DW_PROVA_SERIE}: serve un numero oltre DW_SERIE (${DW_SERIE}), al massimo 99")
  endif()
  set(DW_SERIE ${DW_PROVA_SERIE})
  set(DW_VERSIONE "0.${DW_PROVA_SERIE}")
elseif(DW_PROVA_AGGIORNA)
  message(FATAL_ERROR "DW_PROVA_AGGIORNA: serve anche DW_PROVA_SERIE")
endif()
# Varianti di prova dei plugin (tappa 5, scripts/build-vita.ps1 -ProvaDwps e -ProvaDwboot): numero vero + 100
# (dwps.h, dwboot_ota.h) e, oltre a "sano" che è il codice di sempre, un guasto all'avvio. Solo con
# DW_PROVA_SERIE. Vuote = i plugin veri.
set(DW_PROVA_DWPS "" CACHE STRING "Solo con DW_PROVA_SERIE: sano, inattivo (non parte) o fermo (il caricamento resta fermo)")
set(DW_PROVA_DWBOOT "" CACHE STRING "Solo con DW_PROVA_SERIE: sano o muto (niente thread, niente registro)")
if(NOT "${DW_PROVA_DWPS}${DW_PROVA_DWBOOT}" STREQUAL "" AND (NOT DW_SVILUPPO OR DW_PROVA_SERIE STREQUAL ""))
  message(FATAL_ERROR "DW_PROVA_DWPS e DW_PROVA_DWBOOT: solo con DW_SVILUPPO=ON e DW_PROVA_SERIE")
endif()
if(NOT DW_PROVA_DWPS MATCHES "^(sano|inattivo|fermo)?$")
  message(FATAL_ERROR "DW_PROVA_DWPS=${DW_PROVA_DWPS}: sano, inattivo o fermo")
endif()
if(NOT DW_PROVA_DWBOOT MATCHES "^(sano|muto)?$")
  message(FATAL_ERROR "DW_PROVA_DWBOOT=${DW_PROVA_DWBOOT}: sano o muto")
endif()
# Formato dei dati di prova (scripts/build-vita.ps1 -ProvaFormato N): cambia solo il numero dichiarato, cioè
# formato_dati= di versione.txt, che dwcli riporta nel manifesto. I programmi tengono DW_FORMATO_DATI: stessi byte, stessi
# dati. Serve a provare sulla PSVITA un aggiornamento verso un formato più alto, e il ritorno. Solo con DW_PROVA_SERIE.
set(DW_PROVA_FORMATO "" CACHE STRING "Solo con DW_PROVA_SERIE: formato dei dati scritto in versione.txt, da 1 a 9999")
set(DW_FORMATO_DICHIARATO ${DW_FORMATO_DATI})
if(NOT DW_PROVA_FORMATO STREQUAL "")
  if(NOT DW_SVILUPPO OR DW_PROVA_SERIE STREQUAL "")
    message(FATAL_ERROR "DW_PROVA_FORMATO: solo con DW_SVILUPPO=ON e DW_PROVA_SERIE")
  endif()
  if(NOT DW_PROVA_FORMATO MATCHES "^[1-9][0-9]?[0-9]?[0-9]?$")
    message(FATAL_ERROR "DW_PROVA_FORMATO=${DW_PROVA_FORMATO}: un numero da 1 a 9999")
  endif()
  set(DW_FORMATO_DICHIARATO ${DW_PROVA_FORMATO})
endif()

# Repository delle prove degli aggiornamenti su GitHub, "proprietario/repository" (canale prova, core/src/ota_piano.c). È di
# chi sviluppa, quindi non sta nei sorgenti: si scrive in locale.txt (repo_prova=..., locale.esempio.txt) oppure qui con -D.
# Vuoto = il canale prova non ha un indirizzo. Nella build pubblica per la PSVITA non entra mai (core/CMakeLists.txt).
set(DW_REPO_PROVA "" CACHE STRING "Repository delle prove degli aggiornamenti, proprietario/repository; vuoto = repo_prova di locale.txt")
set(DW_REPO_PROVA_USATO "${DW_REPO_PROVA}")
if(DW_REPO_PROVA_USATO STREQUAL "" AND EXISTS "${PROJECT_SOURCE_DIR}/locale.txt")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/locale.txt")
  file(READ "${PROJECT_SOURCE_DIR}/locale.txt" DW_LOCALE)
  if("\n${DW_LOCALE}" MATCHES "\n[ \t]*repo_prova[ \t]*=[ \t]*([^ \t\r\n]*)")
    set(DW_REPO_PROVA_USATO "${CMAKE_MATCH_1}")
  endif()
endif()
if(NOT DW_REPO_PROVA_USATO MATCHES "^([A-Za-z0-9._-]+/[A-Za-z0-9._-]+)?$")
  message(FATAL_ERROR "Repository delle prove (repo_prova in locale.txt, o -DDW_REPO_PROVA): serve proprietario/repository")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# gnu11: con -std=c11 stretto glibc e newlib (Vita) nascondono clock_gettime,
# nanosleep e le estensioni POSIX/BSD dei socket.
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wshadow -Wpointer-arith -Wstrict-prototypes
                      -Wno-unused-parameter)
endif()

if(VITA)
  # una sezione per funzione: il linker toglie il codice inutilizzato
  # (--gc-sections in vita/). Eseguibile più piccolo, e senza vita-elf-create
  # su Windows va in crash (0xC0000374) con certe dimensioni dell'eseguibile.
  add_compile_options(-ffunction-sections -fdata-sections)
  # Build riproducibili (specifica OTA tappa 2, 7b): nessun percorso assoluto dei sorgenti o della
  # cartella di build nei byte (__FILE__, informazioni di debug), così due build dello stesso codice in
  # cartelle diverse danno file identici. La cartella di build per ultima: dentro la radice del
  # progetto vince lei. La data (__DATE__) la fissa SOURCE_DATE_EPOCH in scripts/build-vita.ps1.
  add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}=." "-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
endif()

add_subdirectory(core)

if(VITA)
  add_subdirectory(vita)
else()
  enable_testing()
  add_subdirectory(pc)
  add_subdirectory(core/tests)
endif()
