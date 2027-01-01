// OLED I2C opcional para la variante lite: muestra la actividad del hotspot.
// Autodetecta un SSD1306 en 0x3C (o 0x3D); si no hay pantalla, sigue sin fallo.
// Lee la actividad del anillo en RAM (activitySnapshot) -> no añade plumbing ni red.
#include "sdkconfig.h"
#if CONFIG_MMDVM_LITE
#include "port.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>
#include <cstdio>
#include "oled_font.h"

#define OLED_SDA 21
#define OLED_SCL 22

static i2c_master_dev_handle_t s_dev;
static uint8_t s_fb[1024];               // framebuffer 128x64 (1 KB)
static bool s_on = false;

static void cmd(uint8_t c) { uint8_t b[2] = {0x00, c}; i2c_master_transmit(s_dev, b, 2, 50); }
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

static const uint8_t INIT[] = {
	0xAE, 0x20, 0x02, 0xB0, 0xC8, 0x00, 0x10, 0x40, 0x81, 0x7F, 0xA1, 0xA6,
	0xA8, 0x3F, 0xD3, 0x00, 0xD5, 0x80, 0xD9, 0xF1, 0xDA, 0x12, 0xDB, 0x40, 0x8D, 0x14, 0xAF };

static void draw() {
	clr();
	Station st = stationGet();
	text(0, 0, st.call[0] ? st.call : "MMDVM");
	char l[64];      // la pantalla recorta al pintar; holgado para que no avise de truncado
	// Actividad mas reciente (anillo en RAM); el nombre del TA se resuelve bajo el candado.
	Activity cur{}; bool has = false; char nm[40] = "";
	activitySnapshot([&](const Activity& a) { if (!has) { cur = a; has = true; const char* n = a.ta[0] ? a.ta : nameLookup(a.src); if (n) strlcpy(nm, n, sizeof nm); } });
	if (has && cur.active) {
		snprintf(l, sizeof l, "%s %s", cur.mode, cur.dst); text(0, 2, l);
		snprintf(l, sizeof l, "DE %s", cur.src); text(0, 4, l);
		if (nm[0]) text(0, 5, nm);
		snprintf(l, sizeof l, "%s%s RX", cur.origin[0] == 'R' ? "RF" : "RED", cur.slot ? (cur.slot == 1 ? " TS1" : " TS2") : ""); text(0, 7, l);
	} else if (has) {
		snprintf(l, sizeof l, "%s %s", cur.mode, cur.dst); text(0, 2, l);
		snprintf(l, sizeof l, "DE %s", cur.src); text(0, 4, l);
		if (nm[0]) text(0, 5, nm);
		snprintf(l, sizeof l, "BER %.1f%%%s", cur.ber, cur.slot ? (cur.slot == 1 ? " TS1" : " TS2") : ""); text(0, 7, l);
	} else {
		text(0, 3, "En espera");
	}
	flush();
}

static void oledTask(void*) {
	cmd(0xAF); for (uint8_t c : INIT) cmd(c); clr(); flush();
	for (;;) { draw(); vTaskDelay(pdMS_TO_TICKS(500)); }
}

void oledInit() {
	i2c_master_bus_config_t bc = {};
	bc.i2c_port = I2C_NUM_0; bc.sda_io_num = (gpio_num_t)OLED_SDA; bc.scl_io_num = (gpio_num_t)OLED_SCL;
	bc.clk_source = I2C_CLK_SRC_DEFAULT; bc.glitch_ignore_cnt = 7; bc.flags.enable_internal_pullup = true;
	i2c_master_bus_handle_t bus; if (i2c_new_master_bus(&bc, &bus) != ESP_OK) { printf("### OLED: no se pudo iniciar I2C\n"); return; }
	uint8_t addr = 0; if (i2c_master_probe(bus, 0x3C, 200) == ESP_OK) addr = 0x3C; else if (i2c_master_probe(bus, 0x3D, 200) == ESP_OK) addr = 0x3D;      // 200 ms: tolera pull-ups justos
	if (!addr) { i2c_del_master_bus(bus); printf("### OLED: sin pantalla (sigo normal)\n"); return; }      // autodetect: si no hay, continua
	i2c_device_config_t dc = {}; dc.dev_addr_length = I2C_ADDR_BIT_LEN_7; dc.device_address = addr; dc.scl_speed_hz = 400000;
	if (i2c_master_bus_add_device(bus, &dc, &s_dev) != ESP_OK) { i2c_del_master_bus(bus); return; }
	s_on = true; printf("### OLED SSD1306 en 0x%02X (SDA %d, SCL %d)\n", addr, OLED_SDA, OLED_SCL);
	xTaskCreatePinnedToCore(oledTask, "oled", 3072, nullptr, 2, nullptr, 0);
}
#else
void oledInit() {}
#endif
