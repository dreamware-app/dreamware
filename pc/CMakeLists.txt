# SPDX-License-Identifier: AGPL-3.0-or-later
add_executable(dwcli main.c ogg_opus.c live_win.c psn_cli.c psn_rp_cli.c nat_cli.c stream_sink.c mic_cli.c ota_cli.c
  ota_scarica_cli.c)
target_link_libraries(dwcli PRIVATE dwcore)
# costanti PSN (server) e file PEM predefinito con le CA dei server Sony; radici degli
# aggiornamenti OTA (ota-scarica)
target_include_directories(dwcli PRIVATE ${PROJECT_SOURCE_DIR}/third_party/psn_oauth)
target_compile_definitions(dwcli PRIVATE
  "DW_CA_DEFAULT=\"${PROJECT_SOURCE_DIR}/third_party/ca-certs/psn-ca.pem\""
  "DW_OTA_CA_DEFAULT=\"${PROJECT_SOURCE_DIR}/third_party/ca-certs/ota-ca.pem\"")
if(WIN32)
  # shell32: CommandLineToArgvW (note dei manifesti OTA in UTF-8, ota_cli.c)
  target_link_libraries(dwcli PRIVATE winmm xinput9_1_0 shell32)
endif()

# test del contenitore Ogg Opus (solo PC)
add_executable(test_ogg test_ogg.c ogg_opus.c)
add_test(NAME ogg COMMAND test_ogg)
