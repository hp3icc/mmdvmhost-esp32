#pragma once
#include <string>
#include "esp_http_server.h"
void netStart();
const char* netNs();                       // espacio de ajustes en NVS (otro en el modo de prueba)
bool netOwned();                           // false = recien estrenada: solo asistente
std::string netCall();
uint32_t netDmrId();                        // DMR ID del dueno (0 si no se puso)
const char* netAdminKey();                 // clave de la placa: WiFi propia y ajustes
bool netAuth(httpd_req_t* r);              // false = ya ha respondido 401/403
bool netUp(); bool netConfigured();
bool netApOn(); uint32_t netIp();           // para el OLED: AP encendido e IP obtenida
void netRegister(httpd_handle_t h);
void netDns();      // antes de resolver un nombre: DNS de reserva
void backupRegister(httpd_handle_t h);      // copia de la configuracion (backup.cpp)
