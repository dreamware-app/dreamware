# SPDX-License-Identifier: AGPL-3.0-or-later
# Radici TLS di riserva degli aggiornamenti OTA (research_notes/Aggiornamenti OTA/proposta.md, 4.7;
# specifica della tappa 3, punto 2): i certificati di third_party/ca-certs/ota-ca.pem, al momento
# della build, in un header C con il testo PEM (core/src/scarico.c lo include). Il file vero viaggia
# nel VPK (certs/ota-ca.pem) e si aggiorna anche via OTA; queste radici compilate restano quelle
# della build, così un ota-ca.pem sbagliato arrivato via OTA non chiude il canale.
# Nell'header vanno solo i blocchi "-----BEGIN CERTIFICATE-----" ... "-----END CERTIFICATE-----",
# senza i commenti; un blocco di un altro tipo, o con caratteri non base64, ferma la configurazione.

function(dw_ota_genera_radici in_pem out_header)
  if(NOT EXISTS "${in_pem}")
    message(FATAL_ERROR "${in_pem}: manca il file delle radici TLS degli aggiornamenti OTA")
  endif()
  # CONFIGURE_DEPENDS a mano: il file cambia -> si riconfigura e l'header si rifà
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${in_pem}")
  file(READ "${in_pem}" testo)
  string(FIND "${testo}" "PRIVATE" p)
  if(NOT p EQUAL -1)
    message(FATAL_ERROR "${in_pem}: contiene \"PRIVATE\": nel file delle radici vanno solo certificati pubblici.")
  endif()
  string(REPLACE "\r" "" testo "${testo}")
  # ogni BEGIN deve essere un certificato, e i blocchi trovati devono essere tutti quelli che ci sono
  string(REGEX MATCHALL "-----BEGIN [A-Z0-9 ]+-----" inizi "${testo}")
  string(REGEX MATCHALL "-----END [A-Z0-9 ]+-----" fini "${testo}")
  string(REGEX MATCHALL "-----BEGIN CERTIFICATE-----\n[A-Za-z0-9+/=\n]+-----END CERTIFICATE-----" blocchi "${testo}")
  list(LENGTH inizi ni)
  list(LENGTH fini nf)
  list(LENGTH blocchi nb)
  if(nb EQUAL 0 OR NOT ni EQUAL nb OR NOT nf EQUAL nb)
    message(FATAL_ERROR "${in_pem}: servono solo blocchi \"-----BEGIN CERTIFICATE-----\" ... \"-----END CERTIFICATE-----\" con base64 dentro (trovati ${nb} certificati validi su ${ni} blocchi)")
  endif()
  if(nb GREATER 16)
    message(FATAL_ERROR "${in_pem}: ${nb} certificati, troppi per le radici di riserva (al massimo 16)")
  endif()

  set(h "/* Generato da cmake/ota_radici.cmake da third_party/ca-certs/ota-ca.pem: non modificare.\n")
  string(APPEND h " * Radici TLS di riserva degli aggiornamenti OTA (testo PEM, terminato da NUL). */\n")
  string(APPEND h "#ifndef DW_OTA_RADICI_H\n#define DW_OTA_RADICI_H\n\n")
  string(APPEND h "#define DW_OTA_RADICI_N ${nb}\n\n")
  string(APPEND h "static const char dw_ota_radici_pem[] =\n")
  foreach(b IN LISTS blocchi)
    string(REGEX REPLACE "\n+$" "" b "${b}")
    string(REPLACE "\n" ";" righe "${b}")
    foreach(r IN LISTS righe)
      if(NOT r STREQUAL "")
        string(APPEND h "\t\"${r}\\n\"\n")
      endif()
    endforeach()
  endforeach()
  string(APPEND h "\t;\n\n#endif\n")

  # si riscrive solo se cambia (niente ricompilazioni inutili)
  file(WRITE "${out_header}.tmp" "${h}")
  configure_file("${out_header}.tmp" "${out_header}" COPYONLY)
  file(REMOVE "${out_header}.tmp")
  message(STATUS "Radici TLS OTA di riserva compilate: ${nb} certificati")
endfunction()
