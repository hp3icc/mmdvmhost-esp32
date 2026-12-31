file(GLOB HOST_SRCS "host/*.cpp")
# Pantallas, controladores y utilidades de Linux que aquí no hacen falta
list(FILTER HOST_SRCS EXCLUDE REGEX "/(RemoteCommand|Nextion|TFTSurenoo|LCDproc|HD44780|OLED|CASTInfo|NetworkInfo|I2CController|PseudoTTYController|UARTController|ModemSerialPort|Thread|Log)\\.cpp$")
file(GLOB PORT_SRCS "port/*.cpp")
# El componente 'usb' (USB-OTG host, para el modem por USB) solo existe en S2/S3.
# En el ESP32 clasico (variante lite) no se requiere.
set(MMDVM_REQS pthread lwip esp_driver_uart esp_timer)
if(IDF_TARGET STREQUAL "esp32s3" OR IDF_TARGET STREQUAL "esp32s2")
  list(APPEND MMDVM_REQS usb)
endif()
idf_component_register(SRCS ${HOST_SRCS} ${PORT_SRCS}
  INCLUDE_DIRS "port/include" "host"
  REQUIRES ${MMDVM_REQS})
target_compile_definitions(${COMPONENT_LIB} PRIVATE HAVE_LOG_H=1 main=mmdvmhost_main)
target_compile_options(${COMPONENT_LIB} PRIVATE -w -fpermissive)
