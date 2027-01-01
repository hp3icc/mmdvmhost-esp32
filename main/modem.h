#pragma once
#include "esp_http_server.h"
#include <cstdint>
// Modem MMDVM de verdad: sus ajustes y el fichero con el que arranca MMDVMHost.
bool modemDuplex();                        // modem duplex: los dos slots de DMR a la vez
bool modemOn();                            // hay modem configurado: las redes se unen a la radio
uint8_t modemMode();                        // modo activo (0=DMR 1=YSF 2=P25 3=NXDN 4=D-Star 5=M17), 0xff si apagado
uint8_t modemRan();                         // RAN de NXDN (0-63) configurable por el usuario
struct ModemRf { uint32_t rx, tx; unsigned cc; };
ModemRf modemRf();                         // frecuencias y codigo de color, para darse de alta en las redes DMR
void modemInit();
const char* modemIni();                    // escribe el .ini si hace falta y dice cual usar
void modemRegister(httpd_handle_t h);
