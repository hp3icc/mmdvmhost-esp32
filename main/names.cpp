// SPDX-License-Identifier: GPL-2.0-or-later
#include "names.h"
#include "net.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
struct Rec { uint32_t key; char call[12]; char name[24]; };        // key: ID, con el bit 31 si es de NXDN; call vacio = no existe
#if CONFIG_MMDVM_LITE
static const unsigned MAX = 128, WAIT = 16;      // ESP32 sin PSRAM: cache de nombres mas pequena
#else
static const unsigned MAX = 1024, WAIT = 16;
#endif
static const uint32_t NX = 0x80000000u; static const char* FILE_ = "/data/nombres.bin";
static Rec* s_r; static unsigned s_n, s_new; static uint32_t s_q[WAIT]; static unsigned s_qn; static bool s_run; static std::mutex s_m;
static std::atomic<bool> s_on{true}; static std::atomic<unsigned> s_ver{0}; static int64_t s_saved, s_hold; static unsigned s_fails;
#if CONFIG_MMDVM_LITE
// Lite: los nombres los consulta el NAVEGADOR al mirror (API), no la placa. Aqui solo
// se guarda la config (direccion + on) que el panel lee por api/sys y edita en Ajustes.
static bool s_webOn = true; static char s_api[96] = "http://datafiles.2ham.link:8888/api";
const char* namesApi() { return s_api; }
bool namesWebOn() { return s_webOn; }
#endif
static int64_t secs() { return esp_timer_get_time() / 1000000; }
unsigned namesVersion() { return s_ver; }
// Sin comillas ni control, y sin partir una letra con acento por la mitad.
static void put(char* d, size_t n, const char* s) {
	size_t k = 0; while (*s == ' ') s++; for (; *s && k + 1 < n; s++) if ((unsigned char)*s >= 32 && *s != '"' && *s != '\\' && *s != 127) d[k++] = *s;
	if (*s) { while (k && ((unsigned char)d[k - 1] & 0xC0) == 0x80) k--; if (k && (unsigned char)d[k - 1] >= 0xC0) k--; } while (k && d[k - 1] == ' ') k--; d[k] = 0;
}
static Rec* find(uint32_t k) { for (unsigned i = 0, n = s_n < MAX ? s_n : MAX; i < n; i++) if (s_r[i].key == k) return &s_r[i]; return nullptr; }
static void save() {      // los no encontrados no se guardan: se vuelve a preguntar en el siguiente arranque
	Rec* t = (Rec*)heap_caps_malloc(MAX * sizeof(Rec), MMDVM_CAP); if (!t) return; unsigned k = 0;
	{ std::lock_guard<std::mutex> l(s_m); unsigned n = s_n < MAX ? s_n : MAX, a = s_n < MAX ? 0 : s_n % MAX; for (unsigned i = 0; i < n; i++) { const Rec& r = s_r[(a + i) % MAX]; if (r.call[0]) t[k++] = r; } s_new = 0; s_saved = secs(); }
	if (FILE* f = fopen("/data/nombres.tmp", "wb")) { bool ok = fwrite(t, sizeof(Rec), k, f) == k; if (fclose(f) == 0 && ok) rename("/data/nombres.tmp", FILE_); else remove("/data/nombres.tmp"); } free(t);
}
// 1 encontrado, 0 no existe, -1 no se pudo preguntar
static int ask(uint32_t key, Rec& r) {
	char u[80]; snprintf(u, sizeof u, "https://radioid.net/api/%s/user/?id=%u", key & NX ? "nxdn" : "dmr", unsigned(key & ~NX)); std::string ua = std::string("mmdvmhost-esp32/") + esp_app_get_description()->version;
	esp_http_client_config_t c = {}; c.url = u; c.user_agent = ua.c_str(); c.crt_bundle_attach = esp_crt_bundle_attach; c.timeout_ms = 8000; netDns();
	esp_http_client_handle_t h = esp_http_client_init(&c); if (!h) return -1; int res = -1; const int N = 4096; char* b = (char*)heap_caps_malloc(N, MMDVM_CAP);
	if (b && esp_http_client_open(h, 0) == ESP_OK && esp_http_client_fetch_headers(h) >= 0) {
		int st = esp_http_client_get_status_code(h), n = esp_http_client_read_response(h, b, N - 1);
		if (st == 404) res = 0;
		else if (st == 200 && n > 0) { b[n] = 0; if (cJSON* j = cJSON_Parse(b)) {
			const cJSON* a = cJSON_GetObjectItem(j, "results"); if (cJSON_IsArray(a)) { res = 0; const cJSON* e; cJSON_ArrayForEach(e, a) { const cJSON *i = cJSON_GetObjectItem(e, "id"), *k = cJSON_GetObjectItem(e, "callsign"), *f = cJSON_GetObjectItem(e, "fname");
				if (!cJSON_IsNumber(i) || uint32_t(i->valuedouble) != (key & ~NX) || !cJSON_IsString(k)) continue; put(r.call, sizeof r.call, k->valuestring); put(r.name, sizeof r.name, cJSON_IsString(f) ? f->valuestring : ""); res = r.call[0] ? 1 : 0; break; } } cJSON_Delete(j); } }
	}
	free(b); esp_http_client_cleanup(h); return res;
}
// Vive solo mientras hay algo que preguntar, y nunca mas de una consulta cada 2 segundos.
static void task(void*) {
	for (;;) {
		uint32_t k; { std::lock_guard<std::mutex> l(s_m); if (!s_qn || !s_on) { s_qn = 0; s_run = false; break; } k = s_q[0]; }
		Rec r = {}; r.key = k; int e = ask(k, r); bool sv = false;
		{ std::lock_guard<std::mutex> l(s_m); memmove(s_q, s_q + 1, --s_qn * sizeof s_q[0]);
			if (e < 0) { s_hold = secs() + (30 << (s_fails < 6 ? s_fails : 6)); s_fails++; s_qn = 0; }      // sin internet o caido: 30 s, 1 min... hasta 32
			else { s_fails = 0; s_r[s_n++ % MAX] = r; if (s_n >= 2 * MAX) s_n -= MAX; if (e) { s_ver++; s_new++; } sv = s_new >= 20 || (s_new && secs() - s_saved > 1800); } }
		if (sv) save(); vTaskDelay(pdMS_TO_TICKS(2000));
	}
	vTaskDelete(nullptr);
}
bool nameGet(const char* id, bool nxdn, std::string& call, std::string& name) {
	size_t l = strlen(id); if (!s_on || !s_r || !l || strspn(id, "0123456789") != l) return false; uint32_t v;
	if (nxdn) { v = strtoul(id, nullptr, 10); if (l > 5 || !v || v > 65519) return false; v |= NX; }
	else { if ((l != 7 && l != 9) || id[0] == '0' || id[0] == '9') return false; v = strtoul(id, nullptr, 10); if (l == 9) v /= 100; if (v == 1000001) return false; }      // 9 cifras: ID con sufijo; 1000001: avisos de sistema
	std::lock_guard<std::mutex> g(s_m); if (Rec* r = find(v)) { if (!r->call[0]) return false; call = r->call; name = r->name; return true; }
	if (!netUp() || secs() < s_hold || s_qn >= WAIT) return false; for (unsigned i = 0; i < s_qn; i++) if (s_q[i] == v) return false; s_q[s_qn++] = v;
	if (!s_run) { s_run = true; if (xTaskCreatePinnedToCore(task, "nombres", 8192, nullptr, 2, nullptr, 0) != pdPASS) { s_run = false; s_qn = 0; s_hold = secs() + 30; } } return false;
}
void namesInit() {
#if CONFIG_MMDVM_LITE
	// ESP32 clasico: sin traduccion de ID->indicativo por radioid.net en la placa. Ese lookup abre
	// TLS (pico de ~30-40 KB de RAM en el core 0) por cada ID y, con DMR activo, fragmenta el heap
	// hasta reiniciar. En su lugar, el NAVEGADOR consulta el mirror (API). Aqui solo cargamos la
	// config. s_r queda en null, asi nameGet() devuelve false (sin consultas desde la placa).
	{ nvs_handle_t h; if (nvs_open(netNs(), NVS_READONLY, &h) == ESP_OK) { uint8_t v = 1; if (nvs_get_u8(h, "nameson", &v) == ESP_OK) s_webOn = v != 0; size_t l = sizeof s_api; nvs_get_str(h, "namesapi", s_api, &l); nvs_close(h); } }
	s_on = false; return;
#endif
	s_r = (Rec*)heap_caps_calloc(MAX, sizeof(Rec), MMDVM_CAP); if (!s_r) return; nvs_handle_t h; uint8_t v = 1; if (nvs_open(netNs(), NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "names", &v); nvs_close(h); } s_on = v != 0;
	if (FILE* f = fopen(FILE_, "rb")) { s_n = fread(s_r, sizeof(Rec), MAX, f); fclose(f); for (unsigned i = 0; i < s_n; i++) s_r[i].call[11] = s_r[i].name[23] = 0; }
}
#if CONFIG_MMDVM_LITE
static esp_err_t get(httpd_req_t* r) { if (!netAuth(r)) return ESP_OK; char b[160]; snprintf(b, sizeof b, "{\"on\":%s,\"api\":\"%s\"}", s_webOn ? "true" : "false", s_api); httpd_resp_set_type(r, "application/json"); return httpd_resp_sendstr(r, b); }
static esp_err_t set(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; char buf[256]; if (r->content_len >= sizeof buf) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "largo"); int n = 0; while (n < (int)r->content_len) { int k = httpd_req_recv(r, buf + n, r->content_len - n); if (k <= 0) return ESP_FAIL; n += k; } buf[n] = 0;
	cJSON* j = cJSON_Parse(buf); if (!j) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "json");
	const cJSON* on = cJSON_GetObjectItem(j, "on"); const char* api = cJSON_GetStringValue(cJSON_GetObjectItem(j, "api"));
	bool newOn = cJSON_IsBool(on) ? cJSON_IsTrue(on) : s_webOn; char newApi[96]; put(newApi, sizeof newApi, api ? api : s_api);
	if (api && strncmp(newApi, "http://", 7) && strncmp(newApi, "https://", 8)) { cJSON_Delete(j); return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "La direccion debe empezar por http:// o https://"); }
	nvs_handle_t h; esp_err_t e = nvs_open(netNs(), NVS_READWRITE, &h); if (e == ESP_OK) { e = nvs_set_u8(h, "nameson", newOn); if (e == ESP_OK) e = nvs_set_str(h, "namesapi", newApi); if (e == ESP_OK) e = nvs_commit(h); nvs_close(h); }
	cJSON_Delete(j); if (e != ESP_OK) return httpd_resp_send_500(r); s_webOn = newOn; strlcpy(s_api, newApi, sizeof s_api); return httpd_resp_sendstr(r, "ok");
}
#else
static esp_err_t get(httpd_req_t* r) { if (!netAuth(r)) return ESP_OK; unsigned n = 0; if (s_r) { std::lock_guard<std::mutex> l(s_m); for (unsigned i = 0; i < s_n && i < MAX; i++) n += s_r[i].call[0] != 0; } char b[48]; snprintf(b, sizeof b, "{\"on\":%s,\"n\":%u}", s_on ? "true" : "false", n); httpd_resp_set_type(r, "application/json"); return httpd_resp_sendstr(r, b); }
static esp_err_t set(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; char c; if (r->content_len != 1 || httpd_req_recv(r, &c, 1) != 1 || (c != '0' && c != '1')) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Datos no validos");
	nvs_handle_t h; esp_err_t e = nvs_open(netNs(), NVS_READWRITE, &h); if (e == ESP_OK) { e = nvs_set_u8(h, "names", c == '1'); if (e == ESP_OK) e = nvs_commit(h); nvs_close(h); } if (e != ESP_OK) return httpd_resp_send_500(r); s_on = c == '1'; s_ver++; return httpd_resp_sendstr(r, "ok");
}
#endif
void namesRegister(httpd_handle_t h) { const httpd_uri_t u[] = {{"/api/names", HTTP_GET, get, nullptr}, {"/api/names", HTTP_POST, set, nullptr}}; for (auto& x : u) httpd_register_uri_handler(h, &x); }
