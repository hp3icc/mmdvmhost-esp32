// "Pantalla" de MMDVMHost que guarda la actividad para el panel web.
#include "sdkconfig.h"
#include "NullDisplay.h"
#include "Conf.h"
#include "port.h"
#include "esp_timer.h"
#include <cstring>
#include <atomic>
#include <mutex>
// Anillo de actividad: buffer circular de tamaño FIJO. Con mucho trafico no crece:
// al llenarse sobrescribe la entrada mas vieja (s_n % N). No puede desbordar la RAM.
#if CONFIG_MMDVM_LITE
static const int N = 40;      // ESP32 clasico: ~5.8 KB fijos (40 x ~144 B); sobra para un hotspot
#else
static const int N = 60;
#endif
static Activity s_a[N]; static unsigned s_n; static std::mutex s_m;
static Station s_st; static std::atomic<unsigned> s_ver{1};
static unsigned nowS() { return unsigned(esp_timer_get_time() / 1000000); }
static void cp(char* d, size_t n, const char* s) { ::strlcpy(d, s ? s : "", n); }
// Caché acotada ID -> nombre (del Talker Alias). El nombre queda registrado para ese
// ID y persiste entre transmisiones aunque una no traiga TA. Tamaño FIJO -> no desborda.
#if CONFIG_MMDVM_LITE
static const int NM = 24;     // ~1.2 KB fijos (24 x ~52 B)
#else
static const int NM = 64;
#endif
struct NameE { char id[16]; char nm[40]; };
static NameE s_nm[NM]; static unsigned s_nn;
// Guarda/actualiza el nombre de un ID. Llamar SIEMPRE con s_m tomado.
static void nameRemember(const char* id, const char* nm) {
	if (!id || !*id || !nm || !*nm) return;
	unsigned lim = s_nn < (unsigned)NM ? s_nn : (unsigned)NM;
	for (unsigned i = 0; i < lim; i++) if (!::strcmp(s_nm[i].id, id)) { cp(s_nm[i].nm, sizeof s_nm[i].nm, nm); return; }
	NameE& e = s_nm[s_nn++ % NM]; cp(e.id, sizeof e.id, id); cp(e.nm, sizeof e.nm, nm);
}
// Devuelve el nombre recordado de un ID, o nullptr. Llamar SIEMPRE con s_m tomado
// (se invoca solo dentro de activitySnapshot, que ya tiene el candado).
const char* nameLookup(const char* id) {
	if (!id || !*id) return nullptr;
	unsigned lim = s_nn < (unsigned)NM ? s_nn : (unsigned)NM;
	for (unsigned i = 0; i < lim; i++) if (!::strcmp(s_nm[i].id, id)) return s_nm[i].nm;
	return nullptr;
}
class CWebDisplay : public CNullDisplay {
	Activity* cur(const char* m, unsigned slot) { for (unsigned i = s_n; i > 0 && i + N > s_n; i--) { Activity& a = s_a[(i - 1) % N]; if (a.active && a.slot == slot && !::strcmp(a.mode, m)) return &a; } return nullptr; }
	void start(const char* m, unsigned slot, const char* src, const char* dst, const char* o) {
		std::lock_guard<std::mutex> l(s_m); end_(m, slot);
		Activity& a = s_a[s_n++ % N]; a = Activity(); cp(a.mode, sizeof a.mode, m); cp(a.src, sizeof a.src, src); cp(a.dst, sizeof a.dst, dst); cp(a.origin, sizeof a.origin, o); a.slot = slot; a.active = true; a.startS = nowS(); s_ver++; }
	void end_(const char* m, unsigned slot) { if (Activity* a = cur(m, slot)) { a->active = false; a->durS = nowS() - a->startS; s_ver++; } }
	void end(const char* m, unsigned slot = 0) { std::lock_guard<std::mutex> l(s_m); end_(m, slot); }
	void ber(const char* m, float b, unsigned slot = 0) { std::lock_guard<std::mutex> l(s_m); if (Activity* a = cur(m, slot)) a->ber = b; }
	void rssi(const char* m, unsigned char r, unsigned slot = 0) { std::lock_guard<std::mutex> l(s_m); if (Activity* a = cur(m, slot)) a->rssi = -int(r); }
	static std::string ten(const char* p) { std::string s(p, ::strnlen(p, 10)); while (!s.empty() && s.back() == ' ') s.pop_back(); return s; }
	static std::string tg(bool g, unsigned d) { return (g ? "TG " : "") + std::to_string(d); }
protected:
	void writeDStarInt(const char* a, const char* b, const char* y, const char* t, const char*) override { start("D-Star", 0, (std::string(a, 8) + "/" + std::string(b, 4)).c_str(), std::string(y, 8).c_str(), t); }
	void clearDStarInt() override { end("D-Star"); }  void writeDStarBERInt(float b) override { ber("D-Star", b); }  void writeDStarRSSIInt(unsigned char r) override { rssi("D-Star", r); }
	void writeDMRInt(unsigned s, const std::string& a, bool g, const std::string& d, const char* t) override { start("DMR", s, a.c_str(), ((g ? "TG " : "") + d).c_str(), t); }
	void writeDMRTAInt(unsigned s, const unsigned char* ta, const char*) override { std::lock_guard<std::mutex> l(s_m); if (ta) if (Activity* a = cur("DMR", s)) { cp(a->ta, sizeof a->ta, (const char*)ta); nameRemember(a->src, (const char*)ta); s_ver++; } }
	void clearDMRInt(unsigned s) override { end("DMR", s); }  void writeDMRBERInt(unsigned s, float b) override { ber("DMR", b, s); }  void writeDMRRSSIInt(unsigned s, unsigned char r) override { rssi("DMR", r, s); }
#if CONFIG_MMDVM_LITE
	void writeDMRLossInt(unsigned s, float l) override { std::lock_guard<std::mutex> lk(s_m); if (Activity* a = cur("DMR", s)) { a->loss = l; s_ver++; } }
#endif
	void writeFusionInt(const char* a, const char* d, unsigned char, const char* t, const char*) override { start("YSF", 0, ten(a).c_str(), ten(d).c_str(), t); }      // 10 letras, sin cero al final
	void clearFusionInt() override { end("YSF"); }  void writeFusionBERInt(float b) override { ber("YSF", b); }  void writeFusionRSSIInt(unsigned char r) override { rssi("YSF", r); }
	void writeP25Int(const char* a, bool g, unsigned d, const char* t) override { start("P25", 0, a, tg(g, d).c_str(), t); }
	void clearP25Int() override { end("P25"); }  void writeP25BERInt(float b) override { ber("P25", b); }  void writeP25RSSIInt(unsigned char r) override { rssi("P25", r); }
	void writeNXDNInt(const char* a, bool g, unsigned d, const char* t) override { start("NXDN", 0, a, tg(g, d).c_str(), t); }
	void clearNXDNInt() override { end("NXDN"); }  void writeNXDNBERInt(float b) override { ber("NXDN", b); }  void writeNXDNRSSIInt(unsigned char r) override { rssi("NXDN", r); }
	void writeM17Int(const char* a, const char* d, const char* t) override { start("M17", 0, a, d, t); }
	void clearM17Int() override { end("M17"); }  void writeM17BERInt(float b) override { ber("M17", b); }  void writeM17RSSIInt(unsigned char r) override { rssi("M17", r); }
	void writePOCSAGInt(uint32_t ric, const std::string& m) override { start("POCSAG", 0, std::to_string(ric).c_str(), m.c_str(), "N"); }
	void clearPOCSAGInt() override { end("POCSAG"); }
};
CDisplay* CDisplay::createDisplay(const CConf& c, CModem*) {
	{ std::lock_guard<std::mutex> l(s_m); cp(s_st.call, sizeof s_st.call, c.getCallsign().c_str()); s_st.id = c.getDMRId(); s_st.rx = c.getRXFrequency(); s_st.tx = c.getTXFrequency(); s_st.duplex = c.getDuplex(); s_st.sfr = c.getDMRSFR();
	  s_st.dstar = c.getDStarEnabled(); s_st.dmr = c.getDMREnabled(); s_st.ysf = c.getFusionEnabled(); s_st.p25 = c.getP25Enabled(); s_st.nxdn = c.getNXDNEnabled(); s_st.m17 = c.getM17Enabled(); s_ver++; }
	CDisplay* d = new CWebDisplay; d->open(); return d; }
Station stationGet() { std::lock_guard<std::mutex> l(s_m); return s_st; }
void stationFirmware(const char* f) { std::lock_guard<std::mutex> l(s_m); cp(s_st.fw, sizeof s_st.fw, f); s_ver++; }
void netActivity(const char* m, unsigned slot, const char* src, const char* dst, const char* ta, bool on) {
	std::lock_guard<std::mutex> l(s_m); Activity* c = nullptr; for (unsigned i = s_n; i > 0 && i + N > s_n; i--) { Activity& a = s_a[(i - 1) % N]; if (a.active && a.slot == slot && !::strcmp(a.mode, m)) { c = &a; break; } }
	if (ta) { if (c) { cp(c->ta, sizeof c->ta, ta); nameRemember(c->src, ta); } s_ver++; return; }
	if (c) { c->active = false; c->durS = nowS() - c->startS; }
	if (on) { Activity& a = s_a[s_n++ % N]; a = Activity(); cp(a.mode, sizeof a.mode, m); cp(a.src, sizeof a.src, src); cp(a.dst, sizeof a.dst, dst); cp(a.origin, sizeof a.origin, "N"); a.slot = slot; a.active = true; a.startS = nowS(); }
	s_ver++;
}
unsigned activityVersion() { return s_ver; }
void activitySnapshot(std::function<void(const Activity&)> cb) { std::lock_guard<std::mutex> l(s_m); for (unsigned i = s_n; i > 0 && i + N > s_n; i--) cb(s_a[(i - 1) % N]); }
