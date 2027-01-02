// SPDX-License-Identifier: GPL-2.0-or-later
// Copia de la configuracion: descargarla a un fichero y volver a cargarla. Lleva todo lo guardado en NVS (con las claves de
// la WiFi y de las redes tal cual) menos la clave de la web, para que un fichero ajeno o viejo no te deje fuera, y los
// mensajes del busca, que no son ajustes: al cargar se quedan los que tenga la placa.
#include "net.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "nvs.h"
#include <cstring>
#include <string>
#include <vector>

static const size_t MAXFILE = 48 * 1024, MAXVAL = 4000;
static bool own(const char* k) { return !strcmp(k, "appw") || !strcmp(k, "own"); }      // son de cada placa
static bool msgs(const char* k) { return !strcmp(k, "buscamsg"); }      // mensajes privados, no ajustes

static esp_err_t get(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK;
	nvs_handle_t h; if (nvs_open(netNs(), NVS_READONLY, &h) != ESP_OK) return httpd_resp_send_500(r);
	cJSON* j = cJSON_CreateObject(); cJSON_AddNumberToObject(j, "mmdvm-config", 1); cJSON* a = cJSON_AddArrayToObject(j, "ajustes");
	std::vector<uint8_t> v(MAXVAL), t(MAXVAL * 4 / 3 + 8); nvs_iterator_t it = nullptr; bool ok = true;
	for (esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, netNs(), NVS_TYPE_ANY, &it); e == ESP_OK; e = nvs_entry_next(&it)) {
		nvs_entry_info_t i; nvs_entry_info(it, &i); if (own(i.key) || msgs(i.key)) continue;
		cJSON* o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "k", i.key); size_t l = MAXVAL; uint8_t b = 0; uint16_t w = 0; int32_t s = 0; uint32_t u = 0; const char* ty = nullptr;
		if (i.type == NVS_TYPE_U8 && nvs_get_u8(h, i.key, &b) == ESP_OK) { ty = "u8"; cJSON_AddNumberToObject(o, "v", b); }
		else if (i.type == NVS_TYPE_U16 && nvs_get_u16(h, i.key, &w) == ESP_OK) { ty = "u16"; cJSON_AddNumberToObject(o, "v", w); }
		else if (i.type == NVS_TYPE_I32 && nvs_get_i32(h, i.key, &s) == ESP_OK) { ty = "i32"; cJSON_AddNumberToObject(o, "v", s); }
		else if (i.type == NVS_TYPE_U32 && nvs_get_u32(h, i.key, &u) == ESP_OK) { ty = "u32"; cJSON_AddNumberToObject(o, "v", u); }
		else if (i.type == NVS_TYPE_STR && nvs_get_str(h, i.key, (char*)v.data(), &l) == ESP_OK) { ty = "str"; cJSON_AddStringToObject(o, "v", (char*)v.data()); }
		else if (i.type == NVS_TYPE_BLOB && nvs_get_blob(h, i.key, v.data(), &l) == ESP_OK) { size_t n = 0; if (!mbedtls_base64_encode(t.data(), t.size(), &n, v.data(), l)) { t[n] = 0; ty = "blob"; cJSON_AddStringToObject(o, "v", (char*)t.data()); } }
		if (!ty) { cJSON_Delete(o); ok = false; break; }      // una copia incompleta no se da por buena
		cJSON_AddStringToObject(o, "t", ty); cJSON_AddItemToArray(a, o);
	}
	nvs_release_iterator(it); nvs_close(h);
	char* s = ok ? cJSON_PrintUnformatted(j) : nullptr; cJSON_Delete(j); if (!s) return httpd_resp_send_500(r);
	httpd_resp_set_type(r, "application/json"); httpd_resp_set_hdr(r, "Cache-Control", "no-store"); httpd_resp_set_hdr(r, "Content-Disposition", "attachment; filename=\"mmdvm-config.json\"");
	esp_err_t e = httpd_resp_sendstr(r, s); cJSON_free(s); return e;
}

// Una entrada del fichero. Con h a cero solo se comprueba.
static bool entry(const cJSON* o, nvs_handle_t h) {
	const char *k = cJSON_GetStringValue(cJSON_GetObjectItem(o, "k")), *t = cJSON_GetStringValue(cJSON_GetObjectItem(o, "t")); const cJSON* v = cJSON_GetObjectItem(o, "v");
	if (!k || !*k || strlen(k) > 15 || !t || !v || own(k)) return false;
	if (msgs(k)) return true;      // las copias anteriores los traian: se saltan
	const char* s = cJSON_GetStringValue(v); const double d = cJSON_IsNumber(v) ? v->valuedouble : 0;
	if (!strcmp(t, "u8")) return cJSON_IsNumber(v) && d >= 0 && d <= 255 && (!h || nvs_set_u8(h, k, uint8_t(d)) == ESP_OK);
	if (!strcmp(t, "u16")) return cJSON_IsNumber(v) && d >= 0 && d <= 65535 && (!h || nvs_set_u16(h, k, uint16_t(d)) == ESP_OK);
	if (!strcmp(t, "i32")) return cJSON_IsNumber(v) && d >= INT32_MIN && d <= INT32_MAX && (!h || nvs_set_i32(h, k, int32_t(d)) == ESP_OK);
	if (!strcmp(t, "u32")) return cJSON_IsNumber(v) && d >= 0 && d <= UINT32_MAX && (!h || nvs_set_u32(h, k, uint32_t(d)) == ESP_OK);
	if (!s || strlen(s) > MAXVAL * 4 / 3 + 4) return false;
	if (!strcmp(t, "str")) return strlen(s) < MAXVAL && (!h || nvs_set_str(h, k, s) == ESP_OK);
	if (strcmp(t, "blob")) return false;
	std::vector<uint8_t> b(MAXVAL); size_t n = 0; return !mbedtls_base64_decode(b.data(), b.size(), &n, (const unsigned char*)s, strlen(s)) && n && (!h || nvs_set_blob(h, k, b.data(), n) == ESP_OK);
}

static esp_err_t set(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK;
	// Sin clave propia, la WiFi del fichero daria la placa por configurada con una clave que nadie ha visto.
	if (!netOwned()) return httpd_resp_send_err(r, HTTPD_403_FORBIDDEN, "Pon antes la clave de la placa en el asistente");
	const size_t len = r->content_len; if (!len || len > MAXFILE) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Ese fichero no es una copia de la configuracion");
	char* b = (char*)heap_caps_malloc(len + 1, MMDVM_CAP); if (!b) return httpd_resp_send_500(r);
	for (size_t n = 0; n < len;) { int k = httpd_req_recv(r, b + n, len - n); if (k <= 0) { free(b); return ESP_FAIL; } n += k; }
	b[len] = 0; cJSON* j = cJSON_Parse(b); free(b);
	const cJSON *ver = cJSON_GetObjectItem(j, "mmdvm-config"), *a = cJSON_GetObjectItem(j, "ajustes"), *o;
	bool ok = cJSON_IsNumber(ver) && ver->valueint == 1 && cJSON_IsArray(a) && cJSON_GetArraySize(a) > 0 && cJSON_GetArraySize(a) <= 80;
	if (ok) cJSON_ArrayForEach(o, a) ok = ok && entry(o, 0);      // primero se comprueba entero: no se toca nada con un fichero malo
	if (!ok) { cJSON_Delete(j); return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Ese fichero no es una copia de la configuracion"); }
	nvs_handle_t h; ok = nvs_open(netNs(), NVS_READWRITE, &h) == ESP_OK;
	if (ok) {      // fuera lo que habia (menos lo propio de la placa) y dentro lo del fichero
		std::vector<std::string> old; nvs_iterator_t it = nullptr;
		for (esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, netNs(), NVS_TYPE_ANY, &it); e == ESP_OK; e = nvs_entry_next(&it)) { nvs_entry_info_t i; nvs_entry_info(it, &i); if (!own(i.key) && !msgs(i.key)) old.push_back(i.key); }
		nvs_release_iterator(it);
		for (auto& k : old) ok = nvs_erase_key(h, k.c_str()) == ESP_OK && ok;
		cJSON_ArrayForEach(o, a) ok = entry(o, h) && ok;
		ok = nvs_commit(h) == ESP_OK && ok; nvs_close(h);
	}
	cJSON_Delete(j); if (!ok) return httpd_resp_send_err(r, HTTPD_500_INTERNAL_SERVER_ERROR, "No se pudo guardar entera; vuelve a cargarla");
	httpd_resp_sendstr(r, "Configuracion cargada, reiniciando"); vTaskDelay(pdMS_TO_TICKS(800)); esp_restart(); return ESP_OK;
}

void backupRegister(httpd_handle_t h) { const httpd_uri_t u[] = { {"/api/backup", HTTP_GET, get, nullptr}, {"/api/backup", HTTP_POST, set, nullptr} }; for (auto& x : u) httpd_register_uri_handler(h, &x); }
