// SPDX-License-Identifier: GPL-2.0-or-later
#include "modem.h"
#include "sdkconfig.h"
#include "net.h"
#include "listen.h"
#include "port.h"
#include "cJSON.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
extern const char ini_a[] asm("_binary_MMDVM_ini_start"), ini_b[] asm("_binary_MMDVM_ini_end");
static const char* RADIO = "/data/radio.ini";
struct Modem { uint8_t ver, on, cc, open, level, tp, rp, mode, sfr; uint32_t rx, tx; int32_t orx, otx; char udp[32]; };      // mode: 0=DMR 1=YSF 2=P25 3=NXDN 4=D-Star 5=M17; sfr: repetidor de una sola frecuencia (solo DMR simplex)
#if CONFIG_MMDVM_LITE
static const Modem DEF = {3, 0, 1, 0, 50, 17, 16, 0, 0, 433000000, 433000000, 0, 0, ""};      // UART1 a GPIO17(TX)/16(RX): libres en ESP32 clasico
#else
static const Modem DEF = {3, 0, 1, 0, 50, 1, 2, 0, 0, 433000000, 433000000, 0, 0, ""};
#endif
static Modem s_c = DEF; static uint8_t s_usb; static bool s_run;      // s_run: como arranco, hasta el proximo reinicio
static uint8_t s_ran = 1;      // RAN de NXDN (clave NVS aparte: no toca el struct ni su version)
static uint16_t s_nac = 0x293; // NAC de P25 (hex), clave NVS aparte
uint8_t modemRan() { return s_ran; }
#if CONFIG_MMDVM_USB_MODEM
static const bool USB = true;
#else
static const bool USB = false;      // sin USB en el firmware, el modem va siempre por los pines
#endif
bool modemOn() { return s_run; }
uint8_t modemMode() { return s_run ? s_c.mode : 0xff; }
bool modemDuplex() { return s_run && s_c.rx != s_c.tx; }
ModemRf modemRf() { return { uint32_t(s_c.rx), uint32_t(s_c.tx), unsigned(s_c.cc) }; }
void modemInit() { nvs_handle_t h; size_t l = sizeof s_c; if (nvs_open(netNs(), NVS_READONLY, &h) == ESP_OK) { if (nvs_get_blob(h, "modem", &s_c, &l) != ESP_OK || l != sizeof s_c || s_c.ver != 3) s_c = DEF; if (USB && nvs_get_u8(h, "modemusb", &s_usb) != ESP_OK) s_usb = 0; if (nvs_get_u8(h, "nxran", &s_ran) != ESP_OK || s_ran > 63) s_ran = 1; { uint16_t v; if (nvs_get_u16(h, "p25nac", &v) == ESP_OK && v <= 0xFFF) s_nac = v; } nvs_close(h); } s_run = s_c.on; }
// El .ini de fabrica con lo que cambia: seccion, clave y valor.
const char* modemIni() {
	if (!s_run) return "/data/MMDVM.ini";
	std::string call; uint32_t id; listenOwner(call, id); const Modem c = s_c; char pin[24], ip[32] = "", port[8] = ""; if (s_usb) strcpy(pin, "usb"); else snprintf(pin, sizeof pin, "uart1:%u,%u", c.tp, c.rp);
	if (const char* p = strchr(c.udp, ':')) { snprintf(ip, sizeof ip, "%.*s", int(p - c.udp), c.udp); snprintf(port, sizeof port, "%d", atoi(p + 1)); }
	const uint32_t nx = listenNxdn(); auto n = [](long v) { return std::to_string(v); }; std::string self = c.open ? "0" : "1"; char nacx[8]; snprintf(nacx, sizeof nacx, "%X", s_nac);
	const struct { const char* s; const char* k; std::string v; } R[] = {
		{"General", "Callsign", call.empty() ? "N0CALL" : call}, {"General", "Id", n(id ? id : 1)}, {"General", "Duplex", c.rx != c.tx ? "1" : "0"},
		{"Info", "RXFrequency", n(c.rx)}, {"Info", "TXFrequency", n(c.tx)},
		{"Modem", "Protocol", ip[0] ? "udp" : "uart"}, {"Modem", "UARTPort", pin}, {"Modem", "ModemAddress", ip}, {"Modem", "ModemPort", port}, {"Modem", "LocalAddress", "0.0.0.0"}, {"Modem", "LocalPort", "3335"},
		{"Modem", "RXOffset", n(c.orx)}, {"Modem", "TXOffset", n(c.otx)}, {"Modem", "RFLevel", n(c.level)},
		// Un solo modo activo a la vez: habilita solo el elegido (RF y red), el resto en 0.
		{"DMR", "Enable", c.mode == 0 ? "1" : "0"}, {"DMR Network", "Enable", c.mode == 0 ? "1" : "0"}, {"DMR", "ColorCode", n(c.cc)}, {"DMR", "SelfOnly", self}, {"DMR", "SFR", c.sfr && c.rx == c.tx ? "1" : "0"},
		{"System Fusion", "Enable", c.mode == 1 ? "1" : "0"}, {"System Fusion Network", "Enable", c.mode == 1 ? "1" : "0"}, {"System Fusion", "SelfOnly", self},
		{"P25", "Enable", c.mode == 2 ? "1" : "0"}, {"P25 Network", "Enable", c.mode == 2 ? "1" : "0"}, {"P25", "NAC", nacx}, {"P25", "SelfOnly", self}, {"P25", "OverrideUIDCheck", "1"},
		{"NXDN", "Enable", c.mode == 3 ? "1" : "0"}, {"NXDN Network", "Enable", c.mode == 3 ? "1" : "0"}, {"NXDN", "Id", n(nx ? nx : 1)}, {"NXDN", "RAN", n(s_ran)}, {"NXDN", "SelfOnly", self},
		{"D-Star", "Enable", c.mode == 4 ? "1" : "0"}, {"D-Star Network", "Enable", c.mode == 4 ? "1" : "0"}, {"D-Star", "SelfOnly", self},
		{"M17", "Enable", c.mode == 5 ? "1" : "0"}, {"M17 Network", "Enable", c.mode == 5 ? "1" : "0"}, {"M17", "SelfOnly", self},
		{"POCSAG", "Enable", "0"} };      // sin red con la que unirlos
	FILE* f = fopen(RADIO, "w"); if (!f) return "/data/MMDVM.ini"; std::string sec;
	for (const char* p = ini_a; p < ini_b;) { const char* e = (const char*)memchr(p, '\n', ini_b - p); if (!e) e = ini_b; std::string l(p, e - p); p = e + 1; while (!l.empty() && (l.back() == '\r' || !l.back())) l.pop_back(); if (l.empty()) continue;
		if (l[0] == '[') { sec = l.substr(1, l.find(']') - 1); fprintf(f, "%s\n", l.c_str()); for (auto& r : R) if (sec == r.s && !r.v.empty()) fprintf(f, "%s=%s\n", r.k, r.v.c_str()); continue; }
		std::string k = l.substr(0, l.find('=')); bool mine = false; for (auto& r : R) mine |= sec == r.s && k == r.k; if (!mine) fprintf(f, "%s\n", l.c_str()); }
	fclose(f); return RADIO;
}
static esp_err_t get(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; cJSON* j = cJSON_CreateObject(); cJSON_AddBoolToObject(j, "on", s_c.on); cJSON_AddBoolToObject(j, "open", s_c.open); cJSON_AddBoolToObject(j, "sfr", s_c.sfr); cJSON_AddBoolToObject(j, "usb", s_usb); cJSON_AddBoolToObject(j, "usbok", USB); cJSON_AddStringToObject(j, "udp", s_c.udp); std::string call; uint32_t id; listenOwner(call, id); cJSON_AddNumberToObject(j, "id", id); cJSON_AddNumberToObject(j, "dmrid", netDmrId()); cJSON_AddStringToObject(j, "call", call.c_str()); cJSON_AddNumberToObject(j, "mode", s_c.mode); cJSON_AddNumberToObject(j, "ran", s_ran); { char nacx[8]; snprintf(nacx, sizeof nacx, "%X", s_nac); cJSON_AddStringToObject(j, "nac", nacx); } if (s_run) { Station s = stationGet(); cJSON_AddStringToObject(j, "fw", s.fw); }
	const struct { const char* k; double v; } N[] = {{"rx", double(s_c.rx)}, {"tx", double(s_c.tx)}, {"orx", double(s_c.orx)}, {"otx", double(s_c.otx)}, {"cc", double(s_c.cc)}, {"level", double(s_c.level)}, {"tp", double(s_c.tp)}, {"rp", double(s_c.rp)}}; for (auto& x : N) cJSON_AddNumberToObject(j, x.k, x.v);
	char* s = cJSON_PrintUnformatted(j); cJSON_Delete(j); httpd_resp_set_type(r, "application/json"); httpd_resp_set_hdr(r, "Cache-Control", "no-store"); esp_err_t e = httpd_resp_sendstr(r, s ? s : "{}"); cJSON_free(s); return e;
}
// Solo 144-148 y 430-440 MHz: lo comun a los hotspots y a las bandas de aficionado.
static bool band(double f) { return (f >= 144e6 && f <= 148e6) || (f >= 430e6 && f <= 440e6); }
#if CONFIG_MMDVM_LITE
// ESP32 clasico: fuera el flash (6-11), la consola UART0 (1,3), los de solo entrada (34-39) y los que no existen.
static bool pinOk(double p) { int g = (int)p; static const int ok[] = {4, 5, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33}; for (int x : ok) if (g == x) return true; return false; }
#else
static bool pinOk(double p) { return (p >= 1 && p <= 18) || p == 21; }      // libres en cualquier ESP32-S3: ni memoria, ni USB, ni arranque
#endif
static esp_err_t set(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; char b[384]; int n = 0; if (r->content_len >= sizeof b) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Demasiado largo");
	while (n < (int)r->content_len) { int k = httpd_req_recv(r, b + n, r->content_len - n); if (k <= 0) return ESP_FAIL; n += k; } b[n] = 0;
	cJSON* j = cJSON_Parse(b); Modem c = s_c; auto num = [&](const char* k, double d) { const cJSON* v = cJSON_GetObjectItem(j, k); return cJSON_IsNumber(v) && std::isfinite(v->valuedouble) ? v->valuedouble : d; };
	double rx = num("rx", c.rx), tx = num("tx", c.tx), orx = num("orx", c.orx), otx = num("otx", c.otx), cc = num("cc", c.cc), lv = num("level", c.level), tp = num("tp", c.tp), rp = num("rp", c.rp), md = num("mode", c.mode), ran = num("ran", s_ran); unsigned long nac = s_nac; const char* nacs = cJSON_GetStringValue(cJSON_GetObjectItem(j, "nac")); const cJSON *on = cJSON_GetObjectItem(j, "on"), *op = cJSON_GetObjectItem(j, "open"), *sf = cJSON_GetObjectItem(j, "sfr"), *us = cJSON_GetObjectItem(j, "usb"); const uint8_t usb = USB && cJSON_IsBool(us) ? cJSON_IsTrue(us) : s_usb; const char* u = cJSON_GetStringValue(cJSON_GetObjectItem(j, "udp")); std::string call; uint32_t id; listenOwner(call, id);
	const char* no = !j ? "Datos no validos" : !band(rx) || !band(tx) ? "La frecuencia debe estar entre 144 y 148 o entre 430 y 440 MHz" : cc < 0 || cc > 15 ? "El código de color va de 0 a 15" : ran < 0 || ran > 63 ? "El RAN de NXDN va de 0 a 63" : fabs(orx) > 5000 || fabs(otx) > 5000 ? "La corrección no puede pasar de 5000 Hz" : lv < 1 || lv > 100 ? "La potencia va de 1 a 100" : !pinOk(tp) || !pinOk(rp) || tp == rp ?
#if CONFIG_MMDVM_LITE
		"Pines no válidos. En ESP32 usa 4,5,13,14,16,17,18,19,21,22,23,25,26,27,32,33 (TX y RX distintos)" :
#else
		"Pines no válidos: del 1 al 18 o el 21, y distintos" :
#endif
		md < 0 || md > 5 ? "Modo no valido" : cJSON_IsTrue(on) && call.empty() ? "Falta tu indicativo" : nullptr;
	if (!no && nacs && *nacs) { char* end; unsigned long v = strtoul(nacs, &end, 16); if (*end || v > 0xFFF) no = "El NAC de P25 es hex de 000 a FFF"; else nac = v; }
	if (!no && u && *u) { unsigned a[5]; char x; if (strlen(u) >= sizeof c.udp || sscanf(u, "%u.%u.%u.%u:%u%c", a, a + 1, a + 2, a + 3, a + 4, &x) != 5 || a[0] > 255 || a[1] > 255 || a[2] > 255 || a[3] > 255 || !a[4] || a[4] > 65535) no = "Datos no validos"; }
	if (!no) { if (cJSON_IsBool(on)) c.on = cJSON_IsTrue(on); if (cJSON_IsBool(op)) c.open = cJSON_IsTrue(op); if (cJSON_IsBool(sf)) c.sfr = cJSON_IsTrue(sf); if (u) { memset(c.udp, 0, sizeof c.udp); strlcpy(c.udp, u, sizeof c.udp); } c.rx = rx; c.tx = tx; c.orx = orx; c.otx = otx; c.cc = cc; c.level = lv; c.tp = tp; c.rp = rp; c.mode = (uint8_t)md; }
	cJSON_Delete(j); if (no) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, no);
	nvs_handle_t h; esp_err_t e = nvs_open(netNs(), NVS_READWRITE, &h); if (e == ESP_OK) { e = nvs_set_blob(h, "modem", &c, sizeof c); if (e == ESP_OK) e = nvs_set_u8(h, "modemusb", usb); if (e == ESP_OK) e = nvs_set_u8(h, "nxran", (uint8_t)ran); if (e == ESP_OK) e = nvs_set_u16(h, "p25nac", (uint16_t)nac); if (e == ESP_OK) e = nvs_commit(h); nvs_close(h); }
	if (e != ESP_OK) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "No se pudo guardar; prueba otra vez"); if (c.on) listenPrefixes(); httpd_resp_sendstr(r, "ok"); vTaskDelay(pdMS_TO_TICKS(500)); esp_restart(); return ESP_OK;
}
void modemRegister(httpd_handle_t h) { const httpd_uri_t u[] = {{"/api/modem", HTTP_GET, get, nullptr}, {"/api/modem", HTTP_POST, set, nullptr}}; for (auto& x : u) httpd_register_uri_handler(h, &x); }
