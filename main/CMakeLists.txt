# Assets web embebidos. En lite se añaden tres HTML propios (panel abierto, asistente
# de 3 pasos y ajustes reducidos); el build full no los incluye y queda byte-idéntico.
set(EMBEDS "index.html.gz" "../data/MMDVM.ini" "config.html.gz" "escuchar.html.gz" "asistente.html.gz" "voz.js.gz" "i18n.js.gz" "voz.wasm.gz" "listas.gz")
if(CONFIG_MMDVM_LITE)
  list(APPEND EMBEDS "panel-lite.html.gz" "asistente-lite.html.gz" "ajustes-lite.html.gz")
endif()
idf_component_register(SRCS "main.cpp" "web.cpp" "net.cpp" "listen.cpp" "tls.cpp" "modem.cpp" "names.cpp" "wiresx.cpp" "dapnet.cpp" "busca.cpp" "backup.cpp" "M17.cpp" "oled.cpp" INCLUDE_DIRS "."
  EMBED_FILES ${EMBEDS}
  REQUIRES mmdvmhost nvs_flash esp_wifi esp_netif esp_http_client esp_http_server esp_https_server app_update mbedtls esp_timer json esp_driver_tsens esp_driver_gpio esp_driver_uart esp_driver_i2c)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
# De-PSRAM: en lite (ESP32 sin PSRAM) las reservas caen a RAM interna.
# En full (S3) resuelve a MALLOC_CAP_SPIRAM, comportamiento identico.
if(CONFIG_MMDVM_LITE)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MMDVM_CAP=MALLOC_CAP_8BIT)
else()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE MMDVM_CAP=MALLOC_CAP_SPIRAM)
endif()
