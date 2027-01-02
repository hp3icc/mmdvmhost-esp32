// OLED I2C opcional para la variante lite: muestra la actividad y el estado del hotspot.
// Autodetecta un SSD1306 en 0x3C (o 0x3D); si no hay pantalla, sigue sin fallo.
// Estilo Zum-AMBE: se atenua en espera, brillo y giro ajustables, y muestra el estado
// desde el arranque (modo AP, conectando, IP, actividad). Todo sobre el framebuffer ya
// reservado -> no sube la RAM; atenuar/girar son comandos del propio SSD1306.
#include "sdkconfig.h"
#if CONFIG_MMDVM_LITE
#include "port.h"
#include "net.h"
#include "modem.h"
#include "listen.h"
#include "driver/i2c_master.h"
#include "esp_http_server.h"
#include "esp_netif.h"      // IPSTR / IP2STR
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "cJSON.h"
#include <cstring>
#include <cstdio>
#include <atomic>
#include "oled_font.h"

#define OLED_SDA 21
#define OLED_SCL 22

static i2c_master_dev_handle_t s_dev;
static uint8_t s_fb[1024];               // framebuffer 128x64 (1 KB)
static bool s_on = false;
static std::atomic<uint8_t> s_bri{255}, s_flip{0};      // brillo activo y giro 180
static std::atomic<int> s_curBri{-1};                   // ultimo contraste enviado (para no repetir)
static char s_msg[22]; static std::atomic<int64_t> s_msgUntil{0};      // mensaje puntual (reinicio, etc.)

static void cmd(uint8_t c) { uint8_t b[2] = {0x00, c}; i2c_master_transmit(s_dev, b, 2, 50); }
static void contrast(uint8_t v) { cmd(0x81); cmd(v); }
static void flush() {
	for (int p = 0; p < 8; p++) {        // modo pagina: sin buffer grande extra
		cmd(0xB0 + p); cmd(0x00); cmd(0x10);
		uint8_t buf[129]; buf[0] = 0x40; memcpy(buf + 1, &s_fb[p * 128], 128); i2c_master_transmit(s_dev, buf, 129, 80);
	}
}
static void clr() { memset(s_fb, 0, sizeof s_fb); }
static void putc6(int x, int page, char c) {
	if (c < 32 || c > 126) c = '?'; if (page < 0 || page > 7) return; const uint8_t* g = FONT6x8[c - 32];
	for (int i = 0; i < 6; i++) { int xx = x + i; if (xx >= 0 && xx < 128) s_fb[page * 128 + xx] = g[i]; }
}
static void text(int x, int page, const char* s) { for (; *s; s++) { putc6(x, page, *s); x += 6; if (x > 122) break; } }

// Init SSD1306 128x64. El giro (180) cambia segment remap (0xA0/0xA1) y COM scan (0xC0/0xC8).
static void initSeq() {
	const uint8_t f = s_flip;
	const uint8_t I[] = { 0xAE, 0x20, 0x02, 0xB0, uint8_t(f ? 0xC0 : 0xC8), 0x00, 0x10, 0x40, 0x81, 0x7F,
		uint8_t(f ? 0xA0 : 0xA1), 0xA6, 0xA8, 0x3F, 0xD3, 0x00, 0xD5, 0x80, 0xD9, 0xF1, 0xDA, 0x12, 0xDB, 0x40, 0x8D, 0x14, 0xAF };
	for (uint8_t c : I) cmd(c);
}
static void applyFlip() { cmd(s_flip ? 0xA0 : 0xA1); cmd(s_flip ? 0xC0 : 0xC8); }

static int64_t s_lastAct = 0;      // ultima vez que hubo actividad (para atenuar)
static bool s_off = false;          // pantalla apagada por inactividad

static void draw() {
	clr();
	// Mensaje puntual (reinicio/borrado): tiene prioridad unos segundos.
	if (esp_timer_get_time() < s_msgUntil) { if (s_off) { cmd(0xAF); s_off = false; } text(0, 3, s_msg); flush(); contrast(s_bri); s_curBri = s_bri; return; }

	static const char* MODES[] = { "DMR", "YSF", "P25", "NXDN", "DSTAR", "M17" };
	Station st = stationGet(); uint8_t md = modemMode();
	text(0, 0, st.call[0] ? st.call : "MMDVM");
	if (modemOn() && md < 6) { const char* mn = MODES[md]; text(128 - (int)strlen(mn) * 6, 0, mn); }      // modo a la derecha del indicativo
	char l[64]; bool act = false;

	if (!netConfigured()) {             // recien estrenada: modo AP, a configurar
		text(0, 2, "Modo AP - configurar");
		text(0, 4, "WiFi: MMDVM-988D");
		text(0, 6, "http://192.168.4.1");
	} else if (!netUp()) {
		text(0, 3, "Conectando WiFi...");
		if (netApOn()) text(0, 5, "AP: 192.168.4.1");
	} else {
		// Conectada: si DMR activo, los 9 digitos (DMR ID + ESSID); si no, la IP.
		uint32_t fid = listenDmrFull();
		if (modemOn() && md == 0 && fid) { snprintf(l, sizeof l, "ID %lu", (unsigned long)fid); text(0, 1, l); }
		else { esp_ip4_addr_t a = { netIp() }; snprintf(l, sizeof l, "IP " IPSTR, IP2STR(&a)); text(0, 1, l); }
		if (!modemOn()) { text(0, 3, "Solo panel"); text(0, 4, "(sin modem activo)"); }
		else {
			Activity cur{}; bool has = false; char nm[40] = "";
			activitySnapshot([&](const Activity& x) { if (!has) { cur = x; has = true; const char* n = x.ta[0] ? x.ta : nameLookup(x.src); if (n) strlcpy(nm, n, sizeof nm); } });
			if (has && cur.active) {
				act = true; snprintf(l, sizeof l, "%s %s", cur.mode, cur.dst); text(0, 3, l);
				snprintf(l, sizeof l, "DE %s", cur.src); text(0, 4, l);
				if (nm[0]) text(0, 5, nm);
				snprintf(l, sizeof l, "%s%s", cur.origin[0] == 'R' ? "RF" : "RED", cur.slot ? (cur.slot == 1 ? " TS1" : " TS2") : ""); text(0, 7, l);
			} else if (has) {
				snprintf(l, sizeof l, "%s %s", cur.mode, cur.dst); text(0, 3, l);
				snprintf(l, sizeof l, "DE %s  BER %.1f%%", cur.src, cur.ber); text(0, 5, l);
				text(0, 7, "En espera");
			} else { text(0, 3, "En espera"); }
		}
	}
	// Atenuado en espera (estilo Zum-AMBE): se detecta la actividad por el cambio de version
	// del registro (fiable aunque la TG tenga trafico); a los 30 s sin novedad apaga la pantalla
	// (minimo real, casi apagado) y la enciende al instante con cualquier actividad.
	static unsigned s_lastVer = 0;
	int64_t now = esp_timer_get_time();
	unsigned v = activityVersion(); if (act || v != s_lastVer) { s_lastVer = v; s_lastAct = now; }
	if (netApOn()) s_lastAct = now;      // en modo AP no se apaga: el principiante ve si ya conecto a la WiFi
	bool idle = now - s_lastAct > 30000000;
	if (idle) { if (!s_off) { cmd(0xAE); s_off = true; } return; }      // pantalla apagada: no hace falta redibujar
	if (s_off) { cmd(0xAF); s_off = false; s_curBri = -1; }             // despierta
	flush();
	if ((int)s_bri != s_curBri) { contrast(s_bri); s_curBri = s_bri; }
}

static void oledTask(void*) {
	initSeq(); clr(); flush(); s_lastAct = esp_timer_get_time();
	for (;;) { draw(); vTaskDelay(pdMS_TO_TICKS(500)); }
}

// ---- ajuste de brillo/giro desde el panel ----
static void oledLoad() {
	nvs_handle_t h; if (nvs_open(netNs(), NVS_READONLY, &h) != ESP_OK) return;
	uint8_t v; if (nvs_get_u8(h, "oledbri", &v) == ESP_OK) s_bri = v ? v : 1; if (nvs_get_u8(h, "oledflip", &v) == ESP_OK) s_flip = v ? 1 : 0; nvs_close(h);
}
static void oledSave() {
	nvs_handle_t h; if (nvs_open(netNs(), NVS_READWRITE, &h) != ESP_OK) return;
	nvs_set_u8(h, "oledbri", s_bri); nvs_set_u8(h, "oledflip", s_flip); nvs_commit(h); nvs_close(h);
}
static esp_err_t oledGet(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; char b[80]; int n = snprintf(b, sizeof b, "{\"present\":%s,\"bri\":%u,\"flip\":%u}", s_on ? "true" : "false", (unsigned)s_bri, (unsigned)s_flip);
	httpd_resp_set_type(r, "application/json"); return httpd_resp_send(r, b, n);
}
static esp_err_t oledSet(httpd_req_t* r) {
	if (!netAuth(r)) return ESP_OK; char b[80]; int n = 0; if (r->content_len >= sizeof b) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "largo");
	while (n < (int)r->content_len) { int k = httpd_req_recv(r, b + n, r->content_len - n); if (k <= 0) return ESP_FAIL; n += k; } b[n] = 0;
	cJSON* j = cJSON_Parse(b); if (!j) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "json");
	const cJSON* br = cJSON_GetObjectItem(j, "bri"); const cJSON* fl = cJSON_GetObjectItem(j, "flip");
	if (cJSON_IsNumber(br)) { int v = br->valueint; s_bri = (uint8_t)(v < 1 ? 1 : v > 255 ? 255 : v); }
	bool flipChanged = false; if (cJSON_IsBool(fl)) { uint8_t nf = cJSON_IsTrue(fl) ? 1 : 0; flipChanged = nf != s_flip; s_flip = nf; }
	cJSON_Delete(j);
	if (s_on) { if (flipChanged) applyFlip(); s_lastAct = esp_timer_get_time(); s_curBri = -1; }      // refresca brillo y giro al instante
	oledSave(); return httpd_resp_sendstr(r, "ok");
}
void oledRegister(void* httpd_handle) {
	// Registrar siempre: webStart() corre antes que oledInit(), asi que aqui s_on aun es false.
	// El GET informa present segun s_on (ya correcto cuando el navegador consulta).
	httpd_handle_t h = (httpd_handle_t)httpd_handle;
	const httpd_uri_t u[] = { {"/api/oled", HTTP_GET, oledGet, nullptr}, {"/api/oled", HTTP_POST, oledSet, nullptr} };
	for (auto& x : u) httpd_register_uri_handler(h, &x);
}
void oledMsg(const char* m) { if (!s_on) return; strlcpy(s_msg, m ? m : "", sizeof s_msg); s_msgUntil = esp_timer_get_time() + 4000000; }

void oledInit() {
	oledLoad();
	i2c_master_bus_config_t bc = {};
	bc.i2c_port = I2C_NUM_0; bc.sda_io_num = (gpio_num_t)OLED_SDA; bc.scl_io_num = (gpio_num_t)OLED_SCL;
	bc.clk_source = I2C_CLK_SRC_DEFAULT; bc.glitch_ignore_cnt = 7; bc.flags.enable_internal_pullup = true;
	i2c_master_bus_handle_t bus; if (i2c_new_master_bus(&bc, &bus) != ESP_OK) { printf("### OLED: no se pudo iniciar I2C\n"); return; }
	uint8_t addr = 0; if (i2c_master_probe(bus, 0x3C, 200) == ESP_OK) addr = 0x3C; else if (i2c_master_probe(bus, 0x3D, 200) == ESP_OK) addr = 0x3D;
	if (!addr) { i2c_del_master_bus(bus); printf("### OLED: sin pantalla (sigo normal)\n"); return; }
	i2c_device_config_t dc = {}; dc.dev_addr_length = I2C_ADDR_BIT_LEN_7; dc.device_address = addr; dc.scl_speed_hz = 400000;
	if (i2c_master_bus_add_device(bus, &dc, &s_dev) != ESP_OK) { i2c_del_master_bus(bus); return; }
	s_on = true; printf("### OLED SSD1306 en 0x%02X (SDA %d, SCL %d) brillo=%u giro=%u\n", addr, OLED_SDA, OLED_SCL, (unsigned)s_bri, (unsigned)s_flip);
	xTaskCreatePinnedToCore(oledTask, "oled", 3072, nullptr, 2, nullptr, 0);
}
#else
void oledInit() {}
void oledRegister(void*) {}
void oledMsg(const char*) {}
#endif
