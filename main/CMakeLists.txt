idf_component_register(SRCS "main.cpp" "web.cpp" "net.cpp" "listen.cpp" "tls.cpp" "modem.cpp" "names.cpp" "wiresx.cpp" "dapnet.cpp" "busca.cpp" "backup.cpp" "M17.cpp" INCLUDE_DIRS "."
  EMBED_FILES "index.html.gz" "../data/MMDVM.ini" "config.html.gz" "escuchar.html.gz" "asistente.html.gz" "voz.js.gz" "i18n.js.gz" "voz.wasm.gz" "listas.gz"
  REQUIRES mmdvmhost nvs_flash esp_wifi esp_netif esp_http_client esp_http_server esp_https_server app_update mbedtls esp_timer json esp_driver_tsens esp_driver_gpio esp_driver_uart)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
# De-PSRAM: en lite (ESP32 sin PSRAM) las reservas caen a RAM interna.
# En full (S3) resuelve a MALLOC_CAP_SPIRAM, comportamiento identico.
if(CONFIG_MMDVM_LITE)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MMDVM_CAP=MALLOC_CAP_8BIT)
else()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MMDVM_CAP=MALLOC_CAP_SPIRAM)
endif()
