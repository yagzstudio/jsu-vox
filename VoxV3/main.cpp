#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "httplib.h"

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include <windows.h>
#include <objbase.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#endif

namespace fs = std::filesystem;

// --- AYARLAR ---
const std::string GIZLI_YOL = "/vox";
const int PORT = 5000;
const int KESIF_PORT = 5001;
const std::string SES_KLASORU = "sounds";

// MinGW/TDM-GCC uyumu için WASAPI GUID tanımları
static const GUID MY_CLSID_MMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};
static const GUID MY_IID_IMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}
};
static const GUID MY_IID_IAudioEndpointVolume = {
    0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}
};

// Aktif çalan ses nesnesi
struct AktifSes {
    ma_sound ses;
    bool fadeBitiyor = false;
    std::chrono::steady_clock::time_point bitisZamani;
};

// Ağdaki cihaz bilgisi
struct CihazBilgi {
    std::string ip;
    std::string ad;
    std::string grup;
    int port = PORT;
    bool anaMi = false;
    bool yerelMi = false;
    bool manuelMi = false;
    std::chrono::steady_clock::time_point sonGorulme;
};

// Global ses durumu
ma_engine sesMotoru;
std::mutex sesMutex;
std::vector<std::unique_ptr<AktifSes>> aktifSesler;

float soundboardSes = 1.0f;  // 0.0 - 1.0
float boostDb = 0.0f;        // 0.0 - 20.0 dB

// Ses kilidi (Anti-Kısma) durumu
std::atomic<bool> sesKilitli{false};
std::atomic<float> sesKilitSeviye{0.85f};
std::atomic<bool> sesKilitMute{false};

std::atomic<bool> calisiyor{true};
std::atomic<uint64_t> zamanlayiciIptal{0};
std::atomic<int> bekleyenZamanlayici{0};

// Global ağ & çoklu cihaz durumu
std::mutex cihazMutex;
std::map<std::string, CihazBilgi> cihazlar;
std::string yerelIp = "127.0.0.1";
std::string yerelPcAdi = "PC";
std::string yerelGrup = "";
std::atomic<bool> anaPcMi{false};

// ============================================================================
// YARDIMCI FONKSİYONLAR
// ============================================================================

int rastgeleInt(int minV, int maxV) {
    if (minV >= maxV) return minV;
    thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(minV, maxV);
    return dist(rng);
}

float rastgeleFloat(float minV, float maxV) {
    if (minV >= maxV) return minV;
    thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_real_distribution<float> dist(minV, maxV);
    return dist(rng);
}

bool desteklenenSesMi(const fs::path& p) {
    std::string ext = p.extension().u8string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".mp3" || ext == ".wav" || ext == ".flac";
}

std::string jsonKacis(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:   out += c;      break;
        }
    }
    return out;
}

std::string urlKodla(const std::string& s) {
    std::ostringstream oss;
    oss << std::hex << std::uppercase;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            oss << static_cast<char>(c);
        } else {
            oss << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
        }
    }
    return oss.str();
}

std::string urlCoz(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hexVal = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            int h1 = hexVal(s[i + 1]);
            int h2 = hexVal(s[i + 2]);
            if (h1 >= 0 && h2 >= 0) {
                out.push_back(static_cast<char>((h1 << 4) | h2));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string yolOlustur(const std::string& path,
                       const httplib::Params& mevcutParams,
                       const std::map<std::string, std::string>& ekParams = {}) {
    std::map<std::string, std::string> birlesik;
    for (const auto& kv : mevcutParams) {
        birlesik[kv.first] = kv.second;
    }
    for (const auto& kv : ekParams) {
        if (kv.second.empty()) birlesik.erase(kv.first);
        else birlesik[kv.first] = kv.second;
    }

    std::string yol = path;
    bool ilk = true;
    for (const auto& kv : birlesik) {
        yol += (ilk ? "?" : "&");
        ilk = false;
        yol += urlKodla(kv.first) + "=" + urlKodla(kv.second);
    }
    return yol;
}

std::string tamYolOlustur(const httplib::Request& req) {
    return yolOlustur(req.path, req.params);
}

std::string guvenliDosyaAdi(const std::string& hamAd) {
    std::string ad = fs::u8path(hamAd).filename().u8string();
    std::string temiz;
    for (char c : ad) {
        if (c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            continue;
        }
        temiz += c;
    }
    return temiz;
}

std::string base64Kodla(const std::string& girdi) {
    static const char* tablo = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string cikti;
    int val = 0, valb = -6;
    for (unsigned char c : girdi) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            cikti.push_back(tablo[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) cikti.push_back(tablo[((val << 8) >> (valb + 8)) & 0x3F]);
    while (cikti.size() % 4) cikti.push_back('=');
    return cikti;
}

std::wstring utf8ToWide(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), NULL, 0);
    if (len <= 0) return L"";
    std::wstring res(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), &res[0], len);
    return res;
}

std::string kirp(const std::string& s) {
    size_t bas = s.find_first_not_of(" \t\r\n");
    if (bas == std::string::npos) return "";
    size_t son = s.find_last_not_of(" \t\r\n");
    return s.substr(bas, son - bas + 1);
}

std::string grupTemizle(std::string g) {
    g = kirp(g);
    std::replace(g.begin(), g.end(), '|', '-');
    if (g.size() > 32) g = g.substr(0, 32);
    return g;
}

std::string pcAdiBul() {
    if (fs::exists("cihaz_adi.txt")) {
        std::ifstream f("cihaz_adi.txt");
        std::string satir;
        if (std::getline(f, satir)) {
            satir = kirp(satir);
            if (!satir.empty()) {
                std::replace(satir.begin(), satir.end(), '|', '-');
                return satir;
            }
        }
    }
    char buf[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD sz = sizeof(buf);
    if (GetComputerNameA(buf, &sz) && sz > 0) {
        std::string ad(buf, sz);
        std::replace(ad.begin(), ad.end(), '|', '-');
        return ad;
    }
    return "Windows-PC";
}

std::string pcGrupBul() {
    if (fs::exists("grup.txt")) {
        std::ifstream f("grup.txt");
        std::string satir;
        if (std::getline(f, satir)) {
            return grupTemizle(satir);
        }
    }
    return "";
}

std::string yerelIpBul() {
    std::string bulunanIp = "127.0.0.1";
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock != INVALID_SOCKET) {
        sockaddr_in hedef{};
        hedef.sin_family = AF_INET;
        hedef.sin_port = htons(53);
        inet_pton(AF_INET, "8.8.8.8", &hedef.sin_addr);

        if (connect(sock, reinterpret_cast<sockaddr*>(&hedef), sizeof(hedef)) == 0) {
            sockaddr_in yerel{};
            int len = sizeof(yerel);
            if (getsockname(sock, reinterpret_cast<sockaddr*>(&yerel), &len) == 0) {
                char ipStr[INET_ADDRSTRLEN] = "127.0.0.1";
                if (inet_ntop(AF_INET, &yerel.sin_addr, ipStr, sizeof(ipStr))) {
                    bulunanIp = ipStr;
                }
            }
        }
        closesocket(sock);
    }
    return bulunanIp;
}

std::string altAgBroadcastBul(const std::string& ip) {
    size_t sonNokta = ip.rfind('.');
    if (sonNokta == std::string::npos) return "255.255.255.255";
    return ip.substr(0, sonNokta + 1) + "255";
}

// İptal edilebilir milisaniye bekleyici (Pusu + Dalga + Koro ortak)
struct BekleyenKoruyucu {
    BekleyenKoruyucu() { bekleyenZamanlayici++; }
    ~BekleyenKoruyucu() { bekleyenZamanlayici--; }
};

bool bekleIptalEdilebilir(int toplamMs, uint64_t mevcutNesil) {
    if (toplamMs <= 0) return calisiyor && zamanlayiciIptal.load() == mevcutNesil;
    BekleyenKoruyucu koruyucu;
    int kalan = toplamMs;
    while (kalan > 0) {
        if (!calisiyor || zamanlayiciIptal.load() != mevcutNesil) return false;
        int adim = std::min(kalan, 50);
        std::this_thread::sleep_for(std::chrono::milliseconds(adim));
        kalan -= adim;
    }
    return calisiyor && zamanlayiciIptal.load() == mevcutNesil;
}

int istekToplamGecikmeMs(const httplib::Request& req) {
    int sn = 0;
    int ms = 0;
    try {
        if (req.has_param("gecikme")) sn = std::clamp(std::stoi(req.get_param_value("gecikme")), 0, 60);
        if (req.has_param("gecikmeMs")) ms = std::clamp(std::stoi(req.get_param_value("gecikmeMs")), 0, 30000);
    } catch (...) {}
    return sn * 1000 + ms;
}

// ============================================================================
// ÇOKLU CİHAZ KEŞFİ (UDP BROADCAST v2/v3) & HEDEF ÇÖZÜCÜ
// ============================================================================

void paketIsle(const std::string& veri, const std::string& kaynakIp) {
    if (kaynakIp.empty() || kaynakIp == yerelIp || kaynakIp == "127.0.0.1") return;
    bool v3 = (veri.rfind("JSUVOX3|", 0) == 0);
    bool v2 = (veri.rfind("JSUVOX2|", 0) == 0);
    if (!v3 && !v2) return;

    // v2: JSUVOX2|<anaMi>|<port>|<pcAdi>
    // v3: JSUVOX3|<anaMi>|<port>|<pcAdi>|<grup>
    size_t p1 = veri.find('|', 8);
    if (p1 == std::string::npos) return;
    size_t p2 = veri.find('|', p1 + 1);
    if (p2 == std::string::npos) return;

    bool peerAna = (veri.substr(8, p1 - 8) == "1");
    int peerPort = PORT;
    try { peerPort = std::stoi(veri.substr(p1 + 1, p2 - p1 - 1)); } catch (...) {}

    std::string peerAd;
    std::string peerGrup;
    if (v3) {
        size_t p3 = veri.find('|', p2 + 1);
        if (p3 == std::string::npos) {
            peerAd = kirp(veri.substr(p2 + 1));
        } else {
            peerAd = kirp(veri.substr(p2 + 1, p3 - p2 - 1));
            peerGrup = grupTemizle(veri.substr(p3 + 1));
        }
    } else {
        peerAd = kirp(veri.substr(p2 + 1));
    }
    if (peerAd.empty()) peerAd = kaynakIp;

    std::lock_guard<std::mutex> lock(cihazMutex);
    auto& c = cihazlar[kaynakIp];
    c.ip = kaynakIp;
    c.ad = peerAd;
    if (v3) c.grup = peerGrup;
    c.port = peerPort;
    c.anaMi = peerAna;
    c.yerelMi = false;
    c.sonGorulme = std::chrono::steady_clock::now();
}

void udpDuyuruGonder(SOCKET sock, const std::string& altAgIp) {
    std::string g;
    {
        std::lock_guard<std::mutex> lock(cihazMutex);
        g = yerelGrup;
    }
    std::string mesaj = "JSUVOX3|" + std::string(anaPcMi.load() ? "1" : "0") +
                        "|" + std::to_string(PORT) + "|" + yerelPcAdi + "|" + g;

    auto gonder = [&](const std::string& hedefIp) {
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = htons(KESIF_PORT);
        inet_pton(AF_INET, hedefIp.c_str(), &dst.sin_addr);
        sendto(sock, mesaj.c_str(), static_cast<int>(mesaj.size()), 0,
               reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
    };

    gonder("255.255.255.255");
    if (altAgIp != "255.255.255.255") gonder(altAgIp);
}

void eskiCihazlariTemizle() {
    auto simdi = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(cihazMutex);
    for (auto it = cihazlar.begin(); it != cihazlar.end();) {
        bool zamanAsimi = std::chrono::duration_cast<std::chrono::seconds>(
                              simdi - it->second.sonGorulme).count() > 8;
        if (!it->second.yerelMi && !it->second.manuelMi && zamanAsimi) {
            it = cihazlar.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<CihazBilgi> siraliTumCihazlar() {
    std::vector<CihazBilgi> liste;
    {
        std::lock_guard<std::mutex> lock(cihazMutex);
        for (const auto& kv : cihazlar) {
            liste.push_back(kv.second);
        }
    }
    std::sort(liste.begin(), liste.end(), [](const CihazBilgi& a, const CihazBilgi& b) {
        if (a.anaMi != b.anaMi) return a.anaMi > b.anaMi;
        if (a.yerelMi != b.yerelMi) return a.yerelMi > b.yerelMi;
        if (a.ad != b.ad) return a.ad < b.ad;
        return a.ip < b.ip;
    });
    return liste;
}

std::vector<CihazBilgi> uzakCihazlariGetir() {
    std::vector<CihazBilgi> liste;
    for (const auto& c : siraliTumCihazlar()) {
        if (!c.yerelMi) liste.push_back(c);
    }
    return liste;
}

int cihazPortuBul(const std::string& ip) {
    std::lock_guard<std::mutex> lock(cihazMutex);
    auto it = cihazlar.find(ip);
    if (it != cihazlar.end()) return it->second.port;
    return PORT;
}

std::string cihazlarJson() {
    auto liste = siraliTumCihazlar();
    std::string json = "[";
    for (size_t i = 0; i < liste.size(); ++i) {
        if (i > 0) json += ",";
        json += "{\"ip\":\"" + jsonKacis(liste[i].ip) +
                "\",\"ad\":\"" + jsonKacis(liste[i].ad) +
                "\",\"grup\":\"" + jsonKacis(liste[i].grup) +
                "\",\"port\":" + std::to_string(liste[i].port) +
                ",\"anaMi\":" + (liste[i].anaMi ? "true" : "false") +
                ",\"yerelMi\":" + (liste[i].yerelMi ? "true" : "false") +
                ",\"manuelMi\":" + (liste[i].manuelMi ? "true" : "false") + "}";
    }
    json += "]";
    return json;
}

std::string hedefAl(const httplib::Request& req) {
    if (!req.has_header("X-Target-Host")) return "LOCAL";
    std::string h = kirp(urlCoz(req.get_header_value("X-Target-Host")));
    if (h.empty() || h == "LOCAL" || h == yerelIp) return "LOCAL";
    return h;
}

// LOCAL, IP, ALL, GROUP:<ad> ve ROULETTE hedeflerini gerçek cihaz listesine çevirir
std::vector<CihazBilgi> hedefCihazlariCoz(const httplib::Request& req, std::string* kurbanAdiCikti = nullptr) {
    std::string hedef = hedefAl(req);
    auto hepsi = siraliTumCihazlar();
    std::vector<CihazBilgi> sonuc;

    if (hedef == "LOCAL") {
        for (const auto& c : hepsi) {
            if (c.yerelMi) { sonuc.push_back(c); break; }
        }
        return sonuc;
    }

    if (hedef == "ALL") {
        return hepsi;
    }

    if (hedef == "ROULETTE") {
        if (!hepsi.empty()) {
            const auto& kurban = hepsi[rastgeleInt(0, static_cast<int>(hepsi.size()) - 1)];
            sonuc.push_back(kurban);
            if (kurbanAdiCikti) *kurbanAdiCikti = kurban.ad;
        }
        return sonuc;
    }

    if (hedef.rfind("GROUP:", 0) == 0) {
        std::string arananGrup = grupTemizle(hedef.substr(6));
        for (const auto& c : hepsi) {
            if (!arananGrup.empty() && c.grup == arananGrup) {
                sonuc.push_back(c);
            }
        }
        return sonuc;
    }

    // Tekil uzak IP
    for (const auto& c : hepsi) {
        if (c.ip == hedef) {
            sonuc.push_back(c);
            return sonuc;
        }
    }
    CihazBilgi manuel;
    manuel.ip = hedef;
    manuel.ad = hedef;
    manuel.port = PORT;
    manuel.yerelMi = false;
    sonuc.push_back(manuel);
    return sonuc;
}

bool uzakGet(const std::string& ip, const std::string& yol, httplib::Response& res) {
    httplib::Client cli(ip, cihazPortuBul(ip));
    cli.set_connection_timeout(2, 0);
    cli.set_read_timeout(5, 0);
    if (auto r = cli.Get(yol)) {
        res.status = r->status;
        std::string ct = r->get_header_value("Content-Type");
        res.set_content(r->body, ct.empty() ? "text/plain; charset=utf-8" : ct);
        return true;
    }
    res.status = 502;
    res.set_content("Hedef PC ulasilamiyor: " + ip, "text/plain; charset=utf-8");
    return false;
}

bool uzakPost(const std::string& ip, const std::string& yol,
              const std::string& body, const std::string& contentType,
              httplib::Response& res) {
    httplib::Client cli(ip, cihazPortuBul(ip));
    cli.set_connection_timeout(2, 0);
    cli.set_read_timeout(10, 0);
    if (auto r = cli.Post(yol, body, contentType)) {
        res.status = r->status;
        std::string ct = r->get_header_value("Content-Type");
        res.set_content(r->body, ct.empty() ? "text/plain; charset=utf-8" : ct);
        return true;
    }
    res.status = 502;
    res.set_content("Hedef PC ulasilamiyor: " + ip, "text/plain; charset=utf-8");
    return false;
}

int listeyeParalelPost(const std::vector<CihazBilgi>& hedefler,
                       const std::string& yol,
                       const std::string& body,
                       const std::string& contentType) {
    std::vector<CihazBilgi> uzaklar;
    for (const auto& c : hedefler) {
        if (!c.yerelMi) uzaklar.push_back(c);
    }
    if (uzaklar.empty()) return 0;

    std::atomic<int> basarili{0};
    std::vector<std::thread> isciler;
    isciler.reserve(uzaklar.size());

    for (const auto& c : uzaklar) {
        isciler.emplace_back([c, yol, body, contentType, &basarili]() {
            httplib::Client cli(c.ip, c.port);
            cli.set_connection_timeout(2, 0);
            cli.set_read_timeout(10, 0);
            if (auto r = cli.Post(yol, body, contentType)) {
                if (r->status >= 200 && r->status < 300) basarili++;
            }
        });
    }
    for (auto& t : isciler) {
        if (t.joinable()) t.join();
    }
    return basarili.load();
}

void yerelGrupGuncelle(const std::string& yeniGrup) {
    std::string temiz = grupTemizle(yeniGrup);
    {
        std::lock_guard<std::mutex> lock(cihazMutex);
        yerelGrup = temiz;
        auto it = cihazlar.find(yerelIp);
        if (it != cihazlar.end()) it->second.grup = temiz;
    }
    // Yeniden başlatmalarda hatırlaması için sessizce grup.txt'ye yaz
    std::error_code ec;
    if (temiz.empty()) {
        fs::remove("grup.txt", ec);
    } else {
        std::ofstream f("grup.txt", std::ios::trunc);
        if (f) f << temiz;
    }
}

// ============================================================================
// WINDOWS PC ANA SES, MEDYA, TTS & POPUP (WASAPI + SendInput + MessageBoxW)
// ============================================================================

template <typename Fn>
bool pcSesIslem(Fn&& fn) {
    HRESULT hrInit = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool uninitGerekli = (hrInit == S_OK || hrInit == S_FALSE);
    if (FAILED(hrInit) && hrInit != RPC_E_CHANGED_MODE) return false;

    bool basarili = false;
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioEndpointVolume* endpointVol = nullptr;

    if (SUCCEEDED(CoCreateInstance(MY_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                   MY_IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator)))) {
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
            if (SUCCEEDED(device->Activate(MY_IID_IAudioEndpointVolume, CLSCTX_ALL,
                                           NULL, reinterpret_cast<void**>(&endpointVol)))) {
                fn(endpointVol);
                basarili = true;
                endpointVol->Release();
            }
            device->Release();
        }
        enumerator->Release();
    }

    if (uninitGerekli) CoUninitialize();
    return basarili;
}

float pcSesAl() {
    float seviye = 0.5f;
    pcSesIslem([&](IAudioEndpointVolume* vol) {
        vol->GetMasterVolumeLevelScalar(&seviye);
    });
    return seviye;
}

void pcSesAyarla(float seviye) {
    seviye = std::clamp(seviye, 0.0f, 1.0f);
    pcSesIslem([&](IAudioEndpointVolume* vol) {
        vol->SetMasterVolumeLevelScalar(seviye, NULL);
    });
}

bool pcMuteAl() {
    BOOL muted = FALSE;
    pcSesIslem([&](IAudioEndpointVolume* vol) {
        vol->GetMute(&muted);
    });
    return muted != FALSE;
}

void pcMuteAyarla(bool mute) {
    pcSesIslem([&](IAudioEndpointVolume* vol) {
        vol->SetMute(mute ? TRUE : FALSE, NULL);
    });
}

void medyaTusuGonder(WORD vk) {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

void pcKonustur(const std::string& metin, int hiz, int gecikmeMs = 0) {
    if (metin.empty()) return;
    hiz = std::clamp(hiz, -6, 6);
    uint64_t mevcutNesil = zamanlayiciIptal.load();

    std::thread([metin, hiz, gecikmeMs, mevcutNesil]() {
        if (!bekleIptalEdilebilir(gecikmeMs, mevcutNesil)) return;

        std::string b64 = base64Kodla(metin);
        std::string psKod =
            "Add-Type -AssemblyName System.Speech;"
            "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer;"
            "$s.Rate = " + std::to_string(hiz) + ";"
            "$t = [System.Text.Encoding]::UTF8.GetString([System.Convert]::FromBase64String('" + b64 + "'));"
            "$s.Speak($t);";

        std::wstring cmd = L"powershell.exe -NoProfile -WindowStyle Hidden -Command \"" + utf8ToWide(psKod) + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(NULL, &cmd[0], NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 30000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }).detach();
}

// ============================================================================
// SOUNDBOARD MOTORU
// ============================================================================

void soundboardKazancGuncelle() {
    float boostCarpan = std::pow(10.0f, boostDb / 20.0f);
    ma_engine_set_volume(&sesMotoru, soundboardSes * boostCarpan);
}

void bitenSesleriTemizleKilitli() {
    auto simdi = std::chrono::steady_clock::now();
    auto it = aktifSesler.begin();
    while (it != aktifSesler.end()) {
        bool fadeDoldu = (*it)->fadeBitiyor && simdi >= (*it)->bitisZamani;
        bool bitti = !ma_sound_is_playing(&(*it)->ses);
        if (fadeDoldu || bitti) {
            ma_sound_stop(&(*it)->ses);
            ma_sound_uninit(&(*it)->ses);
            it = aktifSesler.erase(it);
        } else {
            ++it;
        }
    }
}

void tumSesleriDurdurKilitli() {
    for (auto& s : aktifSesler) {
        ma_sound_stop(&s->ses);
        ma_sound_uninit(&s->ses);
    }
    aktifSesler.clear();
}

bool sesCal(const fs::path& tamYol, float pitch, bool loop, bool tekliMod) {
    if (!fs::exists(tamYol) || !desteklenenSesMi(tamYol)) return false;

    std::lock_guard<std::mutex> lock(sesMutex);
    if (tekliMod) {
        tumSesleriDurdurKilitli();
    } else {
        bitenSesleriTemizleKilitli();
    }

    auto yeni = std::make_unique<AktifSes>();
    if (ma_sound_init_from_file_w(&sesMotoru, tamYol.c_str(), 0, NULL, NULL, &yeni->ses) != MA_SUCCESS) {
        return false;
    }

    ma_sound_set_pitch(&yeni->ses, std::clamp(pitch, 0.5f, 2.0f));
    ma_sound_set_looping(&yeni->ses, loop ? MA_TRUE : MA_FALSE);
    ma_sound_start(&yeni->ses);
    aktifSesler.push_back(std::move(yeni));
    return true;
}

bool yerelOynatmaPlanla(const fs::path& tamYol, float pitch, bool loop, bool tekli, int toplamMs) {
    if (!fs::exists(tamYol) || !desteklenenSesMi(tamYol)) return false;
    if (toplamMs <= 0) {
        return sesCal(tamYol, pitch, loop, tekli);
    }
    uint64_t mevcutNesil = zamanlayiciIptal.load();
    std::thread([tamYol, pitch, loop, tekli, toplamMs, mevcutNesil]() {
        if (bekleIptalEdilebilir(toplamMs, mevcutNesil)) {
            sesCal(tamYol, pitch, loop, tekli);
        }
    }).detach();
    return true;
}

void yerelPopupGoster(const std::string& baslik, const std::string& mesaj,
                      const std::string& tip, const std::string& sesDosya,
                      float pitch, int gecikmeMs) {
    uint64_t mevcutNesil = zamanlayiciIptal.load();
    std::thread([baslik, mesaj, tip, sesDosya, pitch, gecikmeMs, mevcutNesil]() {
        if (!bekleIptalEdilebilir(gecikmeMs, mevcutNesil)) return;

        if (!sesDosya.empty()) {
            std::string temizAd = guvenliDosyaAdi(sesDosya);
            fs::path tamYol = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);
            sesCal(tamYol, pitch, false, false);
        }

        UINT bayrak = MB_OK | MB_TOPMOST | MB_SETFOREGROUND | MB_SYSTEMMODAL;
        if (tip == "warn") bayrak |= MB_ICONWARNING;
        else if (tip == "info") bayrak |= MB_ICONINFORMATION;
        else if (tip == "question") bayrak = MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND | MB_SYSTEMMODAL;
        else bayrak |= MB_ICONERROR;

        std::wstring wBaslik = utf8ToWide(baslik.empty() ? "Windows" : baslik);
        std::wstring wMesaj = utf8ToWide(mesaj.empty() ? "Beklenmeyen bir sistem hatasi olustu." : mesaj);
        MessageBoxW(NULL, wMesaj.c_str(), wBaslik.c_str(), bayrak);
    }).detach();
}

std::vector<fs::path> sesDosyalariniGetir() {
    std::vector<fs::path> liste;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs::u8path(SES_KLASORU), ec)) {
        if (entry.is_regular_file(ec) && desteklenenSesMi(entry.path())) {
            liste.push_back(entry.path());
        }
    }
    std::sort(liste.begin(), liste.end(), [](const fs::path& a, const fs::path& b) {
        return a.stem().u8string() < b.stem().u8string();
    });
    return liste;
}

std::string sesListesiJson() {
    auto dosyalar = sesDosyalariniGetir();
    std::string json = "[";
    for (size_t i = 0; i < dosyalar.size(); ++i) {
        if (i > 0) json += ",";
        json += "{\"file\":\"" + jsonKacis(dosyalar[i].filename().u8string()) +
                "\",\"name\":\"" + jsonKacis(dosyalar[i].stem().u8string()) + "\"}";
    }
    json += "]";
    return json;
}

// ============================================================================
// WEB ARAYÜZÜ (JSU-VOX v3 PRO MULTI)
// ============================================================================

std::string htmlSayfasiUret() {
    return R"HTML(<!DOCTYPE html>
<html lang="tr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <title>JSU-Vox v3</title>
    <style>
        * { box-sizing: border-box; -webkit-tap-highlight-color: transparent; }
        body {
            background: #090909; color: #f5f5f5;
            font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace;
            margin: 0; padding: 14px; max-width: 560px; margin-inline: auto;
        }
        header {
            display: flex; justify-content: space-between; align-items: center;
            border-bottom: 1px solid #242424; padding-bottom: 10px; margin-bottom: 12px;
        }
        h1 { font-size: 18px; margin: 0; letter-spacing: 2px; }
        .ver { font-size: 11px; color: #f59e0b; letter-spacing: 1px; margin-left: 4px; }
        .badge {
            font-size: 11px; padding: 4px 8px; border-radius: 4px;
            background: #161616; border: 1px solid #2c2c2c; color: #a3a3a3;
            max-width: 60%; overflow: hidden; text-overflow: ellipsis; white-space: nowrap;
        }
        .badge.live { border-color: #22c55e; color: #4ade80; }
        .badge.warn { border-color: #f59e0b; color: #fbbf24; }
        .panel {
            background: #121212; border: 1px solid #242424; border-radius: 8px;
            padding: 12px; margin-bottom: 12px;
        }
        .panel-title {
            font-size: 11px; color: #737373; letter-spacing: 1px;
            margin-bottom: 10px; display: flex; justify-content: space-between; align-items: center;
        }
        .row { display: flex; gap: 8px; align-items: center; margin-bottom: 8px; }
        .row:last-child { margin-bottom: 0; }
        .lbl { font-size: 12px; min-width: 78px; color: #d4d4d4; }
        .val { font-size: 12px; min-width: 52px; text-align: right; color: #fff; font-weight: 700; }
        input[type="range"] { flex: 1; accent-color: #ffffff; cursor: pointer; }
        input[type="range"].boost { accent-color: #f59e0b; }
        input[type="text"], input[type="number"], select {
            width: 100%; background: #090909; color: #fff;
            border: 1px solid #2e2e2e; border-radius: 6px; padding: 9px 10px;
            font-family: inherit; font-size: 13px;
        }
        input[type="file"] { width: 100%; color: #a3a3a3; font-size: 12px; margin-bottom: 8px; }
        button {
            background: #1a1a1a; color: #fff; border: 1px solid #303030; border-radius: 6px;
            padding: 10px 8px; font-family: inherit; font-size: 12px; font-weight: 700;
            cursor: pointer; transition: transform 0.06s, background 0.1s;
        }
        button:active { transform: scale(0.96); background: #fff; color: #000; }
        .btn-white { background: #fff; color: #000; border-color: #fff; }
        .btn-active { background: #fff; color: #000; border-color: #fff; }
        .btn-boost-on { background: #f59e0b; color: #000; border-color: #f59e0b; }
        .btn-purple { background: #3b0764; border-color: #9333ea; color: #e9d5ff; }
        .btn-purple-on { background: #a855f7; color: #000; border-color: #a855f7; }
        .btn-cyan-on { background: #06b6d4; color: #000; border-color: #06b6d4; }
        .btn-danger { background: #260d0d; border-color: #7f1d1d; color: #fca5a5; }
        .btn-danger:active { background: #dc2626; color: #fff; }
        .btn-mini { padding: 5px 8px; font-size: 11px; }
        .grid-2 { display: grid; grid-template-columns: repeat(2, 1fr); gap: 8px; }
        .grid-3 { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; }
        .grid-4 { display: grid; grid-template-columns: repeat(4, 1fr); gap: 6px; }
        .sound-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
        .device-grid { display: flex; flex-wrap: wrap; gap: 6px; margin-bottom: 10px; }
        .dev-wrap { display: inline-flex; align-items: stretch; }
        .dev-btn {
            padding: 7px 9px; font-size: 11px; display: inline-flex;
            align-items: center; gap: 6px; border-radius: 6px;
        }
        .dev-wrap .dev-btn { border-top-right-radius: 0; border-bottom-right-radius: 0; }
        .dev-tag-btn {
            padding: 7px 6px; font-size: 10px; border-left: 0;
            border-top-left-radius: 0; border-bottom-left-radius: 0; color: #a3a3a3;
        }
        .dev-btn .dot {
            width: 7px; height: 7px; border-radius: 50%; background: #22c55e; display: inline-block;
        }
        .dev-btn.selected { background: #fff; color: #000; border-color: #fff; }
        .dev-btn.all-selected { background: #f59e0b; color: #000; border-color: #f59e0b; }
        .dev-btn.roulette-selected { background: #ef4444; color: #fff; border-color: #ef4444; }
        .dev-btn.group-selected { background: #06b6d4; color: #000; border-color: #06b6d4; }
        .dev-sub { font-size: 10px; opacity: 0.7; font-weight: 400; }
        .grp-pill {
            font-size: 9px; padding: 1px 4px; border-radius: 3px;
            background: #222; color: #67e8f9; border: 1px solid #155e75;
        }
        .selected .grp-pill { background: #000; color: #fff; border-color: #000; }
        .scene-grid { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; }
        .scene-card { position: relative; display: flex; }
        .scene-btn { width: 100%; padding: 12px 6px; font-size: 11px; line-height: 1.25; }
        .scene-del {
            position: absolute; top: 3px; right: 3px; width: 18px; height: 18px;
            padding: 0; font-size: 10px; border-radius: 3px; background: #181818; color: #888;
        }
        .drawer {
            margin-top: 10px; padding-top: 10px; border-top: 1px dashed #2a2a2a; display: none;
        }
        .drawer.open { display: block; }
        .hint { font-size: 11px; color: #737373; margin-top: 6px; }
        .card { position: relative; display: flex; }
        .play-btn {
            width: 100%; min-height: 68px; padding: 26px 8px 12px 8px;
            font-size: 13px; word-break: break-word; line-height: 1.25;
        }
        .card.fav .play-btn { border-color: #f59e0b; }
        .card-tools {
            position: absolute; top: 5px; right: 5px; left: 5px;
            display: flex; justify-content: space-between; pointer-events: none;
        }
        .icon-btn {
            pointer-events: auto; width: 22px; height: 22px; padding: 0;
            font-size: 11px; border-radius: 4px; background: #101010;
            color: #737373; border: 1px solid #262626;
        }
        .icon-btn.starred { color: #f59e0b; border-color: #78350f; }
        .empty { grid-column: span 2; text-align: center; color: #525252; padding: 24px 0; font-size: 13px; }
    </style>
</head>
<body>
    <header>
        <h1>JSU-VOX<span class="ver">v3</span></h1>
        <span class="badge" id="durumBadge">HAZIR</span>
    </header>

    <!-- 0. COKLU CIHAZ, GRUP & RUS RULETI -->
    <div class="panel">
        <div class="panel-title">
            <span>AGDAKI CIHAZLAR & GRUPLAR</span>
            <span id="hedefBilgi">HEDEF: BU PC</span>
        </div>
        <div class="device-grid" id="ozelHedefler"></div>
        <div class="device-grid" id="cihazListesi"></div>
        <div class="row">
            <button class="btn-mini" style="flex:1;" onclick="sesleriSenkronla()">↻ SESLERI KOPYALA</button>
            <button class="btn-mini" onclick="manuelIpEkle()">+ IP EKLE</button>
        </div>
    </div>

    <!-- 1. COKLU OYNATMA MODU: NORMAL / MEKSIKA DALGASI / KORO -->
    <div class="panel">
        <div class="panel-title">
            <span>COKLU OYNATMA MODU</span>
            <span id="cokluModBilgi">ES ZAMANLI</span>
        </div>
        <div class="grid-3">
            <button id="modNormalBtn" class="btn-active" onclick="cokluModSec('normal')">NORMAL</button>
            <button id="modDalgaBtn" onclick="cokluModSec('dalga')">🌊 DALGA</button>
            <button id="modKoroBtn" onclick="cokluModSec('koro')">🎭 KORO</button>
        </div>
        <div id="dalgaAyar" class="row" style="margin-top:10px; display:none;">
            <span class="lbl">DALGA ADIM</span>
            <input type="range" id="dalgaSlider" min="100" max="1500" step="50" value="300"
                   oninput="document.getElementById('dalgaVal').textContent=this.value+' ms'">
            <span class="val" id="dalgaVal">300 ms</span>
        </div>
        <div id="koroBilgi" class="hint" style="display:none;">
            Her PC rastgele ±12% pitch ve 0-220ms yanki gecikmesiyle calar.
        </div>
    </div>

    <!-- 2. TEK TUS KOMBO (SAHNELER) -->
    <div class="panel">
        <div class="panel-title">
            <span>TEK TUS KOMBO (SAHNELER)</span>
            <button class="btn-mini" onclick="sahneCekmeceToggle()">+ YENI</button>
        </div>
        <div class="scene-grid" id="sahneListesi"></div>

        <div class="drawer" id="sahneCekmece">
            <div class="row">
                <input type="text" id="yeniSahneAd" placeholder="Sahne adi (orn: TENEFFUS)">
            </div>
            <div class="grid-2" style="margin-bottom:8px;">
                <input type="number" id="yeniSahneSes" min="0" max="100" placeholder="PC Ses % (bos=dokunma)">
                <input type="number" id="yeniSahneBoost" min="0" max="20" placeholder="Boost dB (0-20)">
            </div>
            <div class="row">
                <select id="yeniSahneSesDosya">
                    <option value="">Ses yok</option>
                    <option value="__RANDOM__">🎲 Rastgele ses cal</option>
                </select>
                <select id="yeniSahneMod" style="max-width:130px;">
                    <option value="normal">Normal</option>
                    <option value="dalga">🌊 Dalga</option>
                    <option value="koro">🎭 Koro</option>
                </select>
            </div>
            <div class="row">
                <input type="text" id="yeniSahneTts" placeholder="TTS anonsu (opsiyonel)">
            </div>
            <div class="row">
                <input type="text" id="yeniSahnePopup" placeholder="Windows popup mesaji (opsiyonel)">
            </div>
            <div class="row">
                <button class="btn-white" style="flex:1;" onclick="yeniSahneKaydet()">SAHNEYI KAYDET</button>
                <button class="btn-mini" onclick="sahneleriSifirla()">SIFIRLA</button>
            </div>
        </div>
    </div>

    <!-- 3. AYRI SES MIKSERI, VOLUME BOOSTER & SES KILIDI -->
    <div class="panel">
        <div class="panel-title">
            <span>SES MIKSERI, BOOSTER & KILIT</span>
            <span id="aktifBilgi">0 caliyor</span>
        </div>

        <div class="row">
            <span class="lbl">PC ANA</span>
            <input type="range" id="pcSlider" min="0" max="100" value="50"
                   onpointerdown="surukleniyor=true" onpointerup="surukleniyor=false"
                   oninput="pcSesAyarla(this.value)">
            <span class="val" id="pcVal">50%</span>
            <button class="btn-mini" id="pcMuteBtn" onclick="pcMuteToggle()">MUTE</button>
            <button class="btn-mini" id="sesKilitBtn" onclick="sesKilidiToggle()">🔓</button>
        </div>

        <div class="row">
            <span class="lbl">SOUNDBOARD</span>
            <input type="range" id="sbSlider" min="0" max="100" value="100"
                   onpointerdown="surukleniyor=true" onpointerup="surukleniyor=false"
                   oninput="sbSesAyarla(this.value)">
            <span class="val" id="sbVal">100%</span>
        </div>

        <div class="row">
            <span class="lbl" style="color:#fbbf24;">BOOST (dB)</span>
            <input type="range" class="boost" id="boostSlider" min="0" max="20" step="1" value="0"
                   onpointerdown="surukleniyor=true" onpointerup="surukleniyor=false"
                   oninput="boostAyarla(this.value)">
            <span class="val" id="boostVal" style="color:#fbbf24;">+0 dB</span>
            <button class="btn-mini" id="overdriveBtn" onclick="overdriveToggle()">MAX</button>
        </div>
    </div>

    <!-- 4. PC MEDYA KUMANDASI & HIZLI DURDURMA -->
    <div class="panel">
        <div class="panel-title"><span>PC MEDYA & KONTROL</span></div>
        <div class="grid-3" style="margin-bottom:8px;">
            <button onclick="medya('prev')">⏮ ONCEKI</button>
            <button onclick="medya('playpause')">⏯ OYNAT</button>
            <button onclick="medya('next')">SONRAKI ⏭</button>
        </div>
        <div class="grid-3">
            <button onclick="fadeOut()">FADE OUT</button>
            <button class="btn-danger" onclick="hepsiniSustur()">SUSTUR</button>
            <button class="btn-danger" onclick="sunucuyuKapat()">KAPAT</button>
        </div>
    </div>

    <!-- 5. EFEKT, PITCH, LOOP, PUSU ZAMANLAYICI -->
    <div class="panel">
        <div class="panel-title"><span>EFEKTLER & MODLAR</span></div>

        <div class="row">
            <span class="lbl">PITCH/HIZ</span>
            <input type="range" id="pitchSlider" min="50" max="200" value="100" oninput="pitchGuncelle(this.value)">
            <span class="val" id="pitchVal">1.00x</span>
        </div>
        <div class="grid-4" style="margin-bottom:10px;">
            <button class="btn-mini" onclick="pitchSec(70)">0.7x</button>
            <button class="btn-mini" onclick="pitchSec(100)">1.0x</button>
            <button class="btn-mini" onclick="pitchSec(140)">1.4x</button>
            <button class="btn-mini" onclick="pitchSec(180)">1.8x</button>
        </div>

        <div class="grid-4" style="margin-bottom:10px;">
            <button id="tekliBtn" onclick="modToggle('tekli')">UST USTE</button>
            <button id="loopBtn" onclick="modToggle('loop')">LOOP: OFF</button>
            <button class="btn-white" onclick="rastgeleCal()">🎲 RASTGELE</button>
            <button onclick="zamanlayiciIptalEt()" id="iptalBtn">⏱ 0</button>
        </div>

        <div class="row">
            <span class="lbl">PUSU SURE</span>
            <select id="gecikmeSec">
                <option value="0">Aninda (0 sn)</option>
                <option value="3">3 saniye sonra</option>
                <option value="5">5 saniye sonra</option>
                <option value="10">10 saniye sonra</option>
                <option value="30">30 saniye sonra</option>
                <option value="60">60 saniye sonra</option>
            </select>
        </div>
    </div>

    <!-- 6. SES LISTESI -->
    <div class="panel">
        <div class="row" style="margin-bottom:10px;">
            <input type="text" id="arama" placeholder="Ses ara..." oninput="listeyiCiz()">
            <button id="favFiltreBtn" onclick="favFiltreToggle()" style="white-space:nowrap;">★ FAV</button>
        </div>
        <div class="sound-grid" id="liste"></div>
    </div>

    <!-- 7. CANLI YAZ-KONUSTUR (TTS) -->
    <div class="panel">
        <div class="panel-title"><span>PC KONUSTUR (TTS)</span><span id="ttsHizVal">Hiz: 0</span></div>
        <div class="row">
            <input type="text" id="ttsMetin" placeholder="Secili PC'lerin soyleyecegi metni yaz..."
                   onkeydown="if(event.key==='Enter') ttsGonder()">
            <button class="btn-white" onclick="ttsGonder()" style="white-space:nowrap;">OKU</button>
        </div>
        <div class="row">
            <span class="lbl">KONUSMA</span>
            <input type="range" id="ttsHiz" min="-6" max="6" value="0"
                   oninput="document.getElementById('ttsHizVal').textContent='Hiz: '+this.value">
        </div>
    </div>

    <!-- 8. SESLE SENKRON WINDOWS POPUP -->
    <div class="panel">
        <div class="panel-title"><span>WINDOWS HATA / UYARI PENCERESI</span></div>
        <div class="row">
            <input type="text" id="popupBaslik" value="Sistem Hatasi" placeholder="Pencere basligi">
            <select id="popupTip" style="max-width:130px;">
                <option value="error">❌ Hata</option>
                <option value="warn">⚠️ Uyari</option>
                <option value="info">ℹ️ Bilgi</option>
                <option value="question">❓ Soru</option>
            </select>
        </div>
        <div class="row">
            <input type="text" id="popupMesaj" placeholder="Ekranda patlayacak mesaj..."
                   onkeydown="if(event.key==='Enter') popupGonder()">
        </div>
        <div class="row">
            <select id="popupSesSec">
                <option value="">Varsayilan Windows Sesi</option>
            </select>
            <button class="btn-danger" onclick="popupGonder()" style="white-space:nowrap;">💥 PATLAT</button>
        </div>
    </div>

    <!-- 9. CUSTOM SES YUKLE -->
    <div class="panel">
        <div class="panel-title"><span>CUSTOM SES YUKLE (.mp3 / .wav / .flac)</span></div>
        <input type="file" id="sesDosyasi" accept=".mp3,.wav,.flac,audio/*">
        <button class="btn-white" style="width:100%;" onclick="customSesGonder()">YUKLE VE ANINDA CAL</button>
    </div>

    <script>
        const BASE = location.pathname.replace(/\/$/, '');
        let tumSesler = [];
        let tumCihazlar = [];
        let seciliHedef = 'LOCAL'; // 'LOCAL', 'ALL', 'ROULETTE', 'GROUP:...', veya IP
        let cokluMod = 'normal';   // 'normal', 'dalga', 'koro'
        let favoriler = new Set(JSON.parse(localStorage.getItem('jsuvox_favs') || '[]'));
        let sadeceFav = false;
        let tekliMod = false;
        let loopMod = false;
        let pcMuted = false;
        let sesKilitli = false;
        let surukleniyor = false;

        const VARSAYILAN_SAHNELER = [
            {
                id: 'kaos', ad: '🔥 KAOS', dahili: true,
                pcSes: 100, mute: false, boost: 18, ses: '__RANDOM__', mod: 'koro',
                tts: '', popup: ''
            },
            {
                id: 'sessiz', ad: '🤫 SESSIZLIK', dahili: true,
                sustur: true, mute: true, kilitAc: true, medyaDurdur: true, mod: 'normal'
            },
            {
                id: 'dersbitti', ad: '🔔 DERS BITTI', dahili: true,
                pcSes: 85, mute: false, boost: 6, ses: '', mod: 'dalga',
                tts: 'Ders bitmistir, iyi dinlenmeler.',
                popupBaslik: 'Zil Bildirimi', popupTip: 'info', popup: 'Ders bitti! Bilgisayari kapatabilirsiniz.'
            }
        ];

        function sahneleriYukle() {
            try {
                const kayitli = JSON.parse(localStorage.getItem('jsuvox_sahneler_v3') || 'null');
                if (Array.isArray(kayitli) && kayitli.length) return kayitli;
            } catch (_) {}
            return JSON.parse(JSON.stringify(VARSAYILAN_SAHNELER));
        }

        let sahneler = sahneleriYukle();
        function sahneleriKaydet() {
            localStorage.setItem('jsuvox_sahneler_v3', JSON.stringify(sahneler));
        }

        function apiFetch(yol, ops = {}) {
            const headers = Object.assign({}, ops.headers || {}, {
                'X-Target-Host': encodeURIComponent(seciliHedef)
            });
            return fetch(BASE + yol, Object.assign({}, ops, { headers }));
        }

        function kurbanKontrol(res, varsayilanMetin) {
            const kurban = res.headers.get('X-Kurban-Ad');
            if (kurban) {
                badgeYaz('🎯 KURBAN: ' + decodeURIComponent(kurban), 'warn');
            } else if (varsayilanMetin) {
                badgeYaz(varsayilanMetin, 'live');
            }
        }

        function badgeYaz(metin, tip = '') {
            const el = document.getElementById('durumBadge');
            el.textContent = metin;
            if (tip === true || tip === 'live') el.className = 'badge live';
            else if (tip === 'warn') el.className = 'badge warn';
            else el.className = 'badge';
        }

        function cokluModSec(mod) {
            cokluMod = mod;
            document.getElementById('modNormalBtn').className = mod === 'normal' ? 'btn-active' : '';
            document.getElementById('modDalgaBtn').className = mod === 'dalga' ? 'btn-cyan-on' : '';
            document.getElementById('modKoroBtn').className = mod === 'koro' ? 'btn-purple-on' : '';
            document.getElementById('dalgaAyar').style.display = mod === 'dalga' ? 'flex' : 'none';
            document.getElementById('koroBilgi').style.display = mod === 'koro' ? 'block' : 'none';
            const etiket = mod === 'dalga' ? 'MEKSIKA DALGASI' : (mod === 'koro' ? 'KORO & YANKI' : 'ES ZAMANLI');
            document.getElementById('cokluModBilgi').textContent = etiket;
        }

        function cokluParametreleri(ozelMod = null) {
            const m = ozelMod || cokluMod;
            const d = document.getElementById('dalgaSlider').value;
            return `&mod=${m}&dalgaMs=${d}`;
        }

        async function cihazlariYukle() {
            try {
                const res = await fetch(BASE + '/cihazlar');
                tumCihazlar = await res.json();

                if (seciliHedef !== 'LOCAL' && seciliHedef !== 'ALL' && seciliHedef !== 'ROULETTE') {
                    if (seciliHedef.startsWith('GROUP:')) {
                        const g = seciliHedef.slice(6);
                        const varMi = tumCihazlar.some(c => c.grup === g);
                        if (!varMi) seciliHedef = 'LOCAL';
                    } else {
                        const halaVar = tumCihazlar.some(c => !c.yerelMi && c.ip === seciliHedef);
                        if (!halaVar) seciliHedef = 'LOCAL';
                    }
                }
                cihazlariCiz();
            } catch (_) {}
        }

        function cihazlariCiz() {
            const ozelAlan = document.getElementById('ozelHedefler');
            const alan = document.getElementById('cihazListesi');
            ozelAlan.innerHTML = '';
            alan.innerHTML = '';

            // 1. HEPSI
            const allBtn = document.createElement('button');
            allBtn.className = 'dev-btn' + (seciliHedef === 'ALL' ? ' all-selected' : '');
            allBtn.textContent = `★ HEPSI (${tumCihazlar.length})`;
            allBtn.onclick = () => hedefSec('ALL', `TUM CIHAZLAR (${tumCihazlar.length})`);
            ozelAlan.appendChild(allBtn);

            // 2. RUS RULETI
            const rulBtn = document.createElement('button');
            rulBtn.className = 'dev-btn' + (seciliHedef === 'ROULETTE' ? ' roulette-selected' : '');
            rulBtn.textContent = '🎯 RUS RULETI';
            rulBtn.onclick = () => hedefSec('ROULETTE', 'RUS RULETI (1 KURBAN)');
            ozelAlan.appendChild(rulBtn);

            // 3. GRUPLAR
            const grupSayim = new Map();
            for (const c of tumCihazlar) {
                if (c.grup) grupSayim.set(c.grup, (grupSayim.get(c.grup) || 0) + 1);
            }
            for (const [g, sayi] of grupSayim.entries()) {
                const gId = 'GROUP:' + g;
                const gBtn = document.createElement('button');
                gBtn.className = 'dev-btn' + (seciliHedef === gId ? ' group-selected' : '');
                gBtn.textContent = `📁 ${g} (${sayi})`;
                gBtn.onclick = () => hedefSec(gId, `GRUP: ${g} (${sayi})`);
                ozelAlan.appendChild(gBtn);
            }

            // 4. TEKIL CIHAZLAR
            for (const c of tumCihazlar) {
                const id = c.yerelMi ? 'LOCAL' : c.ip;
                const wrap = document.createElement('div');
                wrap.className = 'dev-wrap';

                const btn = document.createElement('button');
                btn.className = 'dev-btn' + (seciliHedef === id ? ' selected' : '');
                const etiket = c.anaMi ? '[ANA] ' : '';
                const grpHtml = c.grup ? `<span class="grp-pill">${c.grup}</span>` : '';
                btn.innerHTML = `<span class="dot"></span><span>${etiket}${c.ad}</span>${grpHtml}<span class="dev-sub">${c.ip}</span>`;
                btn.onclick = () => hedefSec(id, `${etiket}${c.ad}`);

                const tagBtn = document.createElement('button');
                tagBtn.className = 'dev-tag-btn';
                tagBtn.title = 'Grup ata';
                tagBtn.textContent = '🏷';
                tagBtn.onclick = (e) => {
                    e.stopPropagation();
                    cihazGrupAta(c);
                };

                wrap.appendChild(btn);
                wrap.appendChild(tagBtn);
                alan.appendChild(wrap);

                if (seciliHedef === id) {
                    document.getElementById('hedefBilgi').textContent = `HEDEF: ${etiket}${c.ad}`;
                }
            }

            if (seciliHedef === 'ALL') {
                document.getElementById('hedefBilgi').textContent = `HEDEF: TUM CIHAZLAR (${tumCihazlar.length})`;
            } else if (seciliHedef === 'ROULETTE') {
                document.getElementById('hedefBilgi').textContent = 'HEDEF: 🎯 RUS RULETI';
            } else if (seciliHedef.startsWith('GROUP:')) {
                document.getElementById('hedefBilgi').textContent = 'HEDEF: 📁 ' + seciliHedef.slice(6);
            }
        }

        async function cihazGrupAta(c) {
            const yeni = prompt(`${c.ad} icin grup adi (kaldirmak icin bos birak):`, c.grup || '');
            if (yeni === null) return;
            const res = await fetch(
                BASE + '/cihaz-grup?ip=' + encodeURIComponent(c.ip) +
                '&grup=' + encodeURIComponent(yeni.trim()),
                { method: 'POST' }
            );
            if (res.ok) {
                badgeYaz(yeni.trim() ? `GRUP: ${yeni.trim()}` : 'GRUP KALDIRILDI', true);
                await cihazlariYukle();
            }
        }

        function hedefSec(yeniHedef, ad) {
            seciliHedef = yeniHedef;
            document.getElementById('hedefBilgi').textContent = 'HEDEF: ' + ad;
            cihazlariCiz();
            listeyiYukle();
            durumCek();
        }

        async function manuelIpEkle() {
            const ip = prompt('Eklenecek PC IP adresi (orn: 192.168.1.45):');
            if (!ip || !ip.trim()) return;
            const ad = prompt('Cihaz adi (bos birakabilirsin):', '') || '';
            const res = await fetch(
                BASE + '/cihaz-ekle?ip=' + encodeURIComponent(ip.trim()) +
                '&ad=' + encodeURIComponent(ad.trim()),
                { method: 'POST' }
            );
            if (res.ok) {
                badgeYaz('CIHAZ EKLENDI', true);
                await cihazlariYukle();
            } else {
                alert(await res.text());
            }
        }

        async function sesleriSenkronla() {
            if (!confirm('Ana PC sounds klasorundeki tum sesler agdaki diger PC\'lere kopyalansin mi?')) return;
            badgeYaz('SENKRONLANIYOR...', true);
            const res = await fetch(BASE + '/senkronla', { method: 'POST' });
            const msg = await res.text();
            badgeYaz(msg, res.ok);
        }

        // --- SAHNELER (TEK TUS KOMBO) ---
        function sahneleriCiz() {
            const alan = document.getElementById('sahneListesi');
            alan.innerHTML = '';
            for (const s of sahneler) {
                const kart = document.createElement('div');
                kart.className = 'scene-card';

                const btn = document.createElement('button');
                btn.className = 'scene-btn' + (s.id === 'kaos' ? ' btn-danger' : '');
                btn.textContent = s.ad;
                btn.onclick = () => sahneCalistir(s);
                kart.appendChild(btn);

                if (!s.dahili) {
                    const del = document.createElement('button');
                    del.className = 'scene-del';
                    del.textContent = '×';
                    del.onclick = (e) => {
                        e.stopPropagation();
                        if (!confirm(s.ad + ' sahnesi silinsin mi?')) return;
                        sahneler = sahneler.filter(x => x.id !== s.id);
                        sahneleriKaydet();
                        sahneleriCiz();
                    };
                    kart.appendChild(del);
                }
                alan.appendChild(kart);
            }
        }

        function sahneCekmeceToggle() {
            document.getElementById('sahneCekmece').classList.toggle('open');
        }

        function yeniSahneKaydet() {
            const ad = document.getElementById('yeniSahneAd').value.trim();
            if (!ad) return alert('Sahneye bir ad ver!');
            const sesVal = document.getElementById('yeniSahneSes').value;
            const boostVal = document.getElementById('yeniSahneBoost').value;
            const yeni = {
                id: 'custom_' + Date.now(),
                ad: '⚡ ' + ad,
                dahili: false,
                pcSes: sesVal !== '' ? Math.max(0, Math.min(100, parseInt(sesVal, 10))) : null,
                mute: false,
                boost: boostVal !== '' ? Math.max(0, Math.min(20, parseInt(boostVal, 10))) : null,
                ses: document.getElementById('yeniSahneSesDosya').value,
                mod: document.getElementById('yeniSahneMod').value,
                tts: document.getElementById('yeniSahneTts').value.trim(),
                popup: document.getElementById('yeniSahnePopup').value.trim(),
                popupBaslik: ad,
                popupTip: 'warn'
            };
            sahneler.push(yeni);
            sahneleriKaydet();
            sahneleriCiz();
            document.getElementById('yeniSahneAd').value = '';
            document.getElementById('yeniSahneTts').value = '';
            document.getElementById('yeniSahnePopup').value = '';
            document.getElementById('sahneCekmece').classList.remove('open');
            badgeYaz('SAHNE KAYDEDILDI', true);
        }

        function sahneleriSifirla() {
            if (!confirm('Varsayilan sahnelere donulsun mu?')) return;
            sahneler = JSON.parse(JSON.stringify(VARSAYILAN_SAHNELER));
            sahneleriKaydet();
            sahneleriCiz();
        }

        async function sahneCalistir(s) {
            badgeYaz('SAHNE: ' + s.ad, 'warn');
            const m = s.mod || cokluMod;

            if (s.sustur) await apiFetch('/sustur', { method: 'POST' });
            if (s.medyaDurdur) await apiFetch('/medya?komut=playpause', { method: 'POST' });
            if (s.mute === true) {
                await apiFetch('/pc-mute?durum=1', { method: 'POST' });
            } else if (s.mute === false) {
                await apiFetch('/pc-mute?durum=0', { method: 'POST' });
            }
            if (typeof s.pcSes === 'number') {
                await apiFetch('/pc-ses?seviye=' + (s.pcSes / 100), { method: 'POST' });
            }
            if (typeof s.boost === 'number') {
                await apiFetch('/boost?db=' + s.boost, { method: 'POST' });
            }
            if (s.kilitAc) {
                const seviye = (typeof s.pcSes === 'number' ? s.pcSes / 100 : (document.getElementById('pcSlider').value / 100));
                await apiFetch(`/ses-kilidi?aktif=1&seviye=${seviye}&mute=${s.mute ? 1 : 0}`, { method: 'POST' });
            }

            if (s.ses === '__RANDOM__') {
                const res = await apiFetch('/rastgele?pitch=1.00&loop=0&tekli=0&gecikme=0' + cokluParametreleri(m), { method: 'POST' });
                kurbanKontrol(res, 'SAHNE: ' + s.ad);
            } else if (s.ses) {
                const res = await apiFetch('/cal?dosya=' + encodeURIComponent(s.ses) + '&pitch=1.00&loop=0&tekli=0&gecikme=0' + cokluParametreleri(m), { method: 'POST' });
                kurbanKontrol(res, 'SAHNE: ' + s.ad);
            }

            if (s.tts) {
                await apiFetch('/tts?hiz=0&gecikme=0' + cokluParametreleri(m), { method: 'POST', body: s.tts });
            }
            if (s.popup) {
                const baslik = s.popupBaslik || 'Windows';
                const tip = s.popupTip || 'error';
                await apiFetch(
                    `/popup?baslik=${encodeURIComponent(baslik)}&tip=${encodeURIComponent(tip)}&gecikme=0` + cokluParametreleri(m),
                    { method: 'POST', body: s.popup }
                );
            }
            durumCek();
        }

        function favKaydet() {
            localStorage.setItem('jsuvox_favs', JSON.stringify([...favoriler]));
        }

        function pitchGuncelle(v) {
            document.getElementById('pitchVal').textContent = (v / 100).toFixed(2) + 'x';
        }
        function pitchSec(v) {
            document.getElementById('pitchSlider').value = v;
            pitchGuncelle(v);
        }

        function modToggle(tip) {
            if (tip === 'tekli') {
                tekliMod = !tekliMod;
                const b = document.getElementById('tekliBtn');
                b.textContent = tekliMod ? 'TEKLI MOD' : 'UST USTE';
                b.className = tekliMod ? 'btn-active' : '';
            } else if (tip === 'loop') {
                loopMod = !loopMod;
                const b = document.getElementById('loopBtn');
                b.textContent = loopMod ? 'LOOP: ON' : 'LOOP: OFF';
                b.className = loopMod ? 'btn-active' : '';
            }
        }

        function favFiltreToggle() {
            sadeceFav = !sadeceFav;
            document.getElementById('favFiltreBtn').className = sadeceFav ? 'btn-active' : '';
            listeyiCiz();
        }

        function sesSecicileriniGuncelle() {
            const pSel = document.getElementById('popupSesSec');
            const sSel = document.getElementById('yeniSahneSesDosya');
            const eskiP = pSel.value;
            const eskiS = sSel.value;

            pSel.innerHTML = '<option value="">Varsayilan Windows Sesi</option>';
            sSel.innerHTML = '<option value="">Ses yok</option><option value="__RANDOM__">🎲 Rastgele ses cal</option>';

            for (const s of tumSesler) {
                const o1 = document.createElement('option');
                o1.value = s.file;
                o1.textContent = '🔊 ' + s.name;
                pSel.appendChild(o1);

                const o2 = document.createElement('option');
                o2.value = s.file;
                o2.textContent = '🔊 ' + s.name;
                sSel.appendChild(o2);
            }
            pSel.value = eskiP;
            sSel.value = eskiS;
        }

        async function listeyiYukle() {
            try {
                const res = await apiFetch('/liste');
                if (!res.ok) return;
                tumSesler = await res.json();
                listeyiCiz();
                sesSecicileriniGuncelle();
            } catch (_) {}
        }

        function listeyiCiz() {
            const q = document.getElementById('arama').value.toLowerCase();
            const alan = document.getElementById('liste');
            alan.innerHTML = '';

            let suzulmus = tumSesler.filter(s => {
                if (sadeceFav && !favoriler.has(s.file)) return false;
                return s.name.toLowerCase().includes(q);
            });

            suzulmus.sort((a, b) => {
                const fa = favoriler.has(a.file) ? 0 : 1;
                const fb = favoriler.has(b.file) ? 0 : 1;
                if (fa !== fb) return fa - fb;
                return a.name.localeCompare(b.name, 'tr');
            });

            if (!suzulmus.length) {
                alan.innerHTML = '<div class="empty">Ses bulunamadi</div>';
                return;
            }

            for (const s of suzulmus) {
                const favMi = favoriler.has(s.file);
                const kart = document.createElement('div');
                kart.className = favMi ? 'card fav' : 'card';

                const btn = document.createElement('button');
                btn.className = 'play-btn';
                btn.textContent = s.name;
                btn.onclick = () => sesCal(s.file, s.name);

                const tools = document.createElement('div');
                tools.className = 'card-tools';

                const star = document.createElement('button');
                star.className = favMi ? 'icon-btn starred' : 'icon-btn';
                star.textContent = '★';
                star.onclick = (e) => {
                    e.stopPropagation();
                    if (favoriler.has(s.file)) favoriler.delete(s.file);
                    else favoriler.add(s.file);
                    favKaydet();
                    listeyiCiz();
                };

                const sag = document.createElement('div');
                sag.style.display = 'flex';
                sag.style.gap = '4px';

                const ren = document.createElement('button');
                ren.className = 'icon-btn';
                ren.textContent = '✎';
                ren.onclick = (e) => { e.stopPropagation(); sesYenidenAdlandir(s.file, s.name); };

                const sil = document.createElement('button');
                sil.className = 'icon-btn';
                sil.textContent = '×';
                sil.onclick = (e) => { e.stopPropagation(); sesSil(s.file, s.name); };

                sag.appendChild(ren);
                sag.appendChild(sil);
                tools.appendChild(star);
                tools.appendChild(sag);

                kart.appendChild(btn);
                kart.appendChild(tools);
                alan.appendChild(kart);
            }
        }

        function calParametreleri() {
            const pitch = (document.getElementById('pitchSlider').value / 100).toFixed(2);
            const gecikme = document.getElementById('gecikmeSec').value;
            return `&pitch=${pitch}&loop=${loopMod ? 1 : 0}&tekli=${tekliMod ? 1 : 0}&gecikme=${gecikme}` + cokluParametreleri();
        }

        async function sesCal(dosya, ad) {
            const gecikme = parseInt(document.getElementById('gecikmeSec').value, 10);
            const res = await apiFetch('/cal?dosya=' + encodeURIComponent(dosya) + calParametreleri(), { method: 'POST' });
            const etiket = gecikme > 0 ? `PUSU ${gecikme}s: ${ad}` : `CALIYOR: ${ad}`;
            kurbanKontrol(res, etiket);
            durumCek();
        }

        async function rastgeleCal() {
            const res = await apiFetch('/rastgele?x=1' + calParametreleri(), { method: 'POST' });
            const ad = await res.text();
            kurbanKontrol(res, 'RASTGELE: ' + ad);
            durumCek();
        }

        let pcTimer = null;
        function pcSesAyarla(v) {
            document.getElementById('pcVal').textContent = v + '%';
            clearTimeout(pcTimer);
            pcTimer = setTimeout(() => {
                apiFetch('/pc-ses?seviye=' + (v / 100), { method: 'POST' });
            }, 50);
        }

        async function pcMuteToggle() {
            pcMuted = !pcMuted;
            await apiFetch('/pc-mute?durum=' + (pcMuted ? 1 : 0), { method: 'POST' });
            pcMuteButonGuncelle();
        }

        function pcMuteButonGuncelle() {
            const b = document.getElementById('pcMuteBtn');
            b.textContent = pcMuted ? 'MUTED' : 'MUTE';
            b.className = pcMuted ? 'btn-mini btn-danger' : 'btn-mini';
        }

        async function sesKilidiToggle() {
            sesKilitli = !sesKilitli;
            const seviye = document.getElementById('pcSlider').value / 100;
            const res = await apiFetch(
                `/ses-kilidi?aktif=${sesKilitli ? 1 : 0}&seviye=${seviye}&mute=${pcMuted ? 1 : 0}`,
                { method: 'POST' }
            );
            sesKilitButonGuncelle();
            kurbanKontrol(res, sesKilitli ? `SES KILITLENDI (${Math.round(seviye * 100)}%)` : 'SES KILIDI ACIK');
        }

        function sesKilitButonGuncelle() {
            const b = document.getElementById('sesKilitBtn');
            b.textContent = sesKilitli ? '🔒' : '🔓';
            b.className = sesKilitli ? 'btn-mini btn-boost-on' : 'btn-mini';
            b.title = sesKilitli ? 'Ses kilidi aktif (kismaya karsi korumali)' : 'Sesi kilitle';
        }

        let sbTimer = null;
        function sbSesAyarla(v) {
            document.getElementById('sbVal').textContent = v + '%';
            clearTimeout(sbTimer);
            sbTimer = setTimeout(() => {
                apiFetch('/sb-ses?seviye=' + (v / 100), { method: 'POST' });
            }, 50);
        }

        let boostTimer = null;
        function boostAyarla(db) {
            document.getElementById('boostVal').textContent = '+' + db + ' dB';
            document.getElementById('overdriveBtn').className =
                parseInt(db, 10) >= 18 ? 'btn-mini btn-boost-on' : 'btn-mini';
            clearTimeout(boostTimer);
            boostTimer = setTimeout(() => {
                apiFetch('/boost?db=' + db, { method: 'POST' });
            }, 50);
        }

        function overdriveToggle() {
            const sl = document.getElementById('boostSlider');
            const yeni = parseInt(sl.value, 10) >= 18 ? 0 : 20;
            sl.value = yeni;
            boostAyarla(yeni);
        }

        async function medya(komut) {
            const res = await apiFetch('/medya?komut=' + komut, { method: 'POST' });
            kurbanKontrol(res, 'MEDYA: ' + komut.toUpperCase());
        }

        async function fadeOut() {
            await apiFetch('/fadeout', { method: 'POST' });
            badgeYaz('FADE OUT...');
        }

        async function hepsiniSustur() {
            await apiFetch('/sustur', { method: 'POST' });
            badgeYaz('SUSTURULDU');
            durumCek();
        }

        async function zamanlayiciIptalEt() {
            await apiFetch('/zamanlayici-iptal', { method: 'POST' });
            badgeYaz('PUSULAR IPTAL');
            durumCek();
        }

        async function ttsGonder() {
            const inp = document.getElementById('ttsMetin');
            const metin = inp.value.trim();
            if (!metin) return;
            const hiz = document.getElementById('ttsHiz').value;
            const gecikme = document.getElementById('gecikmeSec').value;
            const res = await apiFetch(
                `/tts?hiz=${hiz}&gecikme=${gecikme}` + cokluParametreleri(),
                { method: 'POST', body: metin }
            );
            kurbanKontrol(res, 'TTS OKUYOR...');
            inp.value = '';
        }

        async function popupGonder() {
            const baslik = document.getElementById('popupBaslik').value.trim() || 'Windows';
            const mesaj = document.getElementById('popupMesaj').value.trim();
            if (!mesaj) return alert('Once bir popup mesaji yaz!');
            const tip = document.getElementById('popupTip').value;
            const ses = document.getElementById('popupSesSec').value;
            const gecikme = document.getElementById('gecikmeSec').value;
            const pitch = (document.getElementById('pitchSlider').value / 100).toFixed(2);

            const res = await apiFetch(
                `/popup?baslik=${encodeURIComponent(baslik)}&tip=${encodeURIComponent(tip)}` +
                `&ses=${encodeURIComponent(ses)}&pitch=${pitch}&gecikme=${gecikme}` + cokluParametreleri(),
                { method: 'POST', body: mesaj }
            );
            kurbanKontrol(res, '💥 POPUP GONDERILDI');
            durumCek();
        }

        async function customSesGonder() {
            const input = document.getElementById('sesDosyasi');
            if (!input.files.length) return alert('Once bir ses dosyasi sec!');
            badgeYaz('YUKLENIYOR...');
            const formData = new FormData();
            formData.append('ses', input.files[0]);
            const res = await apiFetch('/yukle', { method: 'POST', body: formData });
            if (res.ok) {
                input.value = '';
                kurbanKontrol(res, 'YUKLENDI');
                await listeyiYukle();
            } else {
                badgeYaz('HATA');
                alert(await res.text());
            }
        }

        async function sesYenidenAdlandir(dosya, eskiAd) {
            const yeniAd = prompt('Yeni isim:', eskiAd);
            if (!yeniAd || yeniAd.trim() === eskiAd) return;
            const res = await apiFetch(
                '/yeniden-adlandir?eski=' + encodeURIComponent(dosya) +
                '&yeni=' + encodeURIComponent(yeniAd.trim()),
                { method: 'POST' }
            );
            if (res.ok) {
                const yeniDosya = await res.text();
                if (favoriler.has(dosya)) {
                    favoriler.delete(dosya);
                    favoriler.add(yeniDosya);
                    favKaydet();
                }
                await listeyiYukle();
            } else {
                alert(await res.text());
            }
        }

        async function sesSil(dosya, ad) {
            if (!confirm(ad + ' silinsin mi?')) return;
            await apiFetch('/sil?dosya=' + encodeURIComponent(dosya), { method: 'POST' });
            favoriler.delete(dosya);
            favKaydet();
            badgeYaz('SILINDI');
            await listeyiYukle();
        }

        async function sunucuyuKapat() {
            const soru = (seciliHedef === 'ALL' || seciliHedef.startsWith('GROUP:'))
                ? 'DIKKAT: Secili TUM bilgisayarlarda JSU-Vox kapatilsin mi?'
                : 'Secili bilgisayardaki JSU-Vox tamamen kapatilsin mi?';
            if (!confirm(soru)) return;
            await apiFetch('/kapat', { method: 'POST' });
            badgeYaz('KAPANDI');
            setTimeout(cihazlariYukle, 1000);
        }

        async function durumCek() {
            try {
                const res = await apiFetch('/durum');
                if (!res.ok) return;
                const d = await res.json();
                document.getElementById('aktifBilgi').textContent = d.aktif + ' caliyor';
                document.getElementById('iptalBtn').textContent = '⏱ ' + d.bekleyen;
                document.getElementById('iptalBtn').className = d.bekleyen > 0 ? 'btn-boost-on' : '';

                pcMuted = d.pcMute;
                pcMuteButonGuncelle();

                sesKilitli = !!d.sesKilitli;
                sesKilitButonGuncelle();

                if (!surukleniyor) {
                    const pcYuzde = Math.round(d.pcSes * 100);
                    document.getElementById('pcSlider').value = pcYuzde;
                    document.getElementById('pcVal').textContent = pcYuzde + '%';

                    const sbYuzde = Math.round(d.sbSes * 100);
                    document.getElementById('sbSlider').value = sbYuzde;
                    document.getElementById('sbVal').textContent = sbYuzde + '%';

                    const db = Math.round(d.boostDb);
                    document.getElementById('boostSlider').value = db;
                    document.getElementById('boostVal').textContent = '+' + db + ' dB';
                    document.getElementById('overdriveBtn').className =
                        db >= 18 ? 'btn-mini btn-boost-on' : 'btn-mini';
                }
            } catch (_) {}
        }

        sahneleriCiz();
        cihazlariYukle();
        listeyiYukle();
        durumCek();
        setInterval(durumCek, 2000);
        setInterval(cihazlariYukle, 3000);
    </script>
</body>
</html>)HTML";
}

// ============================================================================
// ANA PROGRAM
// ============================================================================

int main(int argc, char* argv[]) {
    WSADATA wsaData;
    WSAStartup(MAKEWORD(2, 2), &wsaData);

    bool zorlaMaster = fs::exists("master.txt");
    bool zorlaNode = fs::exists("node.txt");
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--master") zorlaMaster = true;
        if (arg == "--node") zorlaNode = true;
    }

    fs::path sesKlasorYolu = fs::u8path(SES_KLASORU);
    if (!fs::exists(sesKlasorYolu)) {
        fs::create_directory(sesKlasorYolu);
    }

    if (ma_engine_init(NULL, &sesMotoru) != MA_SUCCESS) {
        std::cerr << "Ses motoru baslatilamadi!" << std::endl;
        WSACleanup();
        return -1;
    }

    soundboardKazancGuncelle();
    yerelIp = yerelIpBul();
    yerelPcAdi = pcAdiBul();
    yerelGrup = pcGrupBul();
    std::string altAgBroadcast = altAgBroadcastBul(yerelIp);

    // UDP kesif soketi olustur
    SOCKET kesifSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (kesifSock != INVALID_SOCKET) {
        int evet = 1;
        setsockopt(kesifSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&evet), sizeof(evet));
        setsockopt(kesifSock, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&evet), sizeof(evet));
        DWORD timeoutMs = 250;
        setsockopt(kesifSock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

        sockaddr_in bindAddr{};
        bindAddr.sin_family = AF_INET;
        bindAddr.sin_port = htons(KESIF_PORT);
        bindAddr.sin_addr.s_addr = INADDR_ANY;
        bind(kesifSock, reinterpret_cast<sockaddr*>(&bindAddr), sizeof(bindAddr));
    }

    // 1.5 saniye agi dinleyip mevcut ANA PC var mi kontrol et
    std::string bulunanAnaIp;
    if (!zorlaMaster && kesifSock != INVALID_SOCKET) {
        std::cout << "Ag taraniyor (1.5 sn)..." << std::endl;
        auto baslangic = std::chrono::steady_clock::now();
        char buf[512];
        while (std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now() - baslangic).count() < 1500) {
            sockaddr_in fromAddr{};
            int fromLen = sizeof(fromAddr);
            int n = recvfrom(kesifSock, buf, sizeof(buf) - 1, 0,
                             reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);
            if (n > 0) {
                buf[n] = '\0';
                char ipStr[INET_ADDRSTRLEN] = {};
                if (inet_ntop(AF_INET, &fromAddr.sin_addr, ipStr, sizeof(ipStr))) {
                    paketIsle(std::string(buf, n), ipStr);
                }
            }
        }
        std::lock_guard<std::mutex> lock(cihazMutex);
        for (const auto& kv : cihazlar) {
            if (kv.second.anaMi) {
                bulunanAnaIp = kv.second.ip;
                break;
            }
        }
    }

    if (zorlaMaster) {
        anaPcMi = true;
    } else if (zorlaNode) {
        anaPcMi = false;
    } else {
        anaPcMi = bulunanAnaIp.empty();
    }

    // Kendimizi cihaz listesine kaydet
    {
        std::lock_guard<std::mutex> lock(cihazMutex);
        CihazBilgi ben;
        ben.ip = yerelIp;
        ben.ad = yerelPcAdi;
        ben.grup = yerelGrup;
        ben.port = PORT;
        ben.anaMi = anaPcMi.load();
        ben.yerelMi = true;
        ben.sonGorulme = std::chrono::steady_clock::now();
        cihazlar[yerelIp] = ben;
    }

    std::cout << "==================================================" << std::endl;
    std::cout << "  JSU-VOX v3 PRO MULTI AKTIF" << std::endl;
    std::cout << "  Cihaz Adi : " << yerelPcAdi << (yerelGrup.empty() ? "" : " [" + yerelGrup + "]") << std::endl;
    std::cout << "  Rol       : " << (anaPcMi.load() ? "ANA PC (MASTER)" : "NODE (ALT CIHAZ)") << std::endl;
    if (!anaPcMi.load() && !bulunanAnaIp.empty()) {
        std::cout << "  Ana PC    : http://" << bulunanAnaIp << ":" << PORT << GIZLI_YOL << std::endl;
    }
    std::cout << "  Bu PC URL : http://" << yerelIp << ":" << PORT << GIZLI_YOL << std::endl;
    std::cout << "==================================================" << std::endl;
    std::cout << "  5 saniye icinde arka plana aliniyor..." << std::endl;

    // UDP kesif & heartbeat thread'i
    std::thread kesifThread([kesifSock, altAgBroadcast]() {
        if (kesifSock == INVALID_SOCKET) return;
        auto sonYayin = std::chrono::steady_clock::now() - std::chrono::seconds(5);
        char buf[512];

        while (calisiyor) {
            auto simdi = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::seconds>(simdi - sonYayin).count() >= 2) {
                udpDuyuruGonder(kesifSock, altAgBroadcast);
                eskiCihazlariTemizle();
                sonYayin = simdi;
            }

            sockaddr_in fromAddr{};
            int fromLen = sizeof(fromAddr);
            int n = recvfrom(kesifSock, buf, sizeof(buf) - 1, 0,
                             reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);
            if (n > 0) {
                buf[n] = '\0';
                char ipStr[INET_ADDRSTRLEN] = {};
                if (inet_ntop(AF_INET, &fromAddr.sin_addr, ipStr, sizeof(ipStr))) {
                    paketIsle(std::string(buf, n), ipStr);
                }
            }
        }
        closesocket(kesifSock);
    });

    std::this_thread::sleep_for(std::chrono::seconds(5));
    FreeConsole();

    // Biten ses temizleyici + Ses Kilidi (Anti-Kısma) watchdog thread'i
    std::thread temizleyici([]() {
        while (calisiyor) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            {
                std::lock_guard<std::mutex> lock(sesMutex);
                bitenSesleriTemizleKilitli();
            }
            if (sesKilitli.load()) {
                bool hedefMute = sesKilitMute.load();
                if (pcMuteAl() != hedefMute) {
                    pcMuteAyarla(hedefMute);
                }
                if (!hedefMute) {
                    float hedefSes = sesKilitSeviye.load();
                    if (std::fabs(pcSesAl() - hedefSes) > 0.015f) {
                        pcSesAyarla(hedefSes);
                    }
                }
            }
        }
    });

    httplib::Server sunucu;

    // Standart POST komutları için tek merkezli yönlendirici (LOCAL / IP / ALL / GROUP / ROULETTE)
    auto standartYonlendir = [](const httplib::Request& req, httplib::Response& res,
                                const std::string& contentType, bool senkronUzak,
                                auto yerelIslem) {
        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) {
            res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        }
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz bulunamadi", "text/plain; charset=utf-8");
            return;
        }

        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, tamYolOlustur(req), req.body, contentType, res);
            return;
        }

        bool yerelVar = false;
        std::vector<CihazBilgi> uzaklar;
        for (const auto& c : hedefler) {
            if (c.yerelMi) yerelVar = true;
            else uzaklar.push_back(c);
        }

        if (!uzaklar.empty()) {
            std::string yol = tamYolOlustur(req);
            std::string body = req.body;
            if (senkronUzak) {
                listeyeParalelPost(uzaklar, yol, body, contentType);
            } else {
                std::thread([uzaklar, yol, body, contentType]() {
                    listeyeParalelPost(uzaklar, yol, body, contentType);
                }).detach();
            }
        }

        if (yerelVar) {
            yerelIslem();
        } else {
            res.set_content("OK", "text/plain");
        }
    };

    sunucu.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.status = 403;
        res.set_content("403 - Yasakli Erisim", "text/plain");
    });

    sunucu.Get(GIZLI_YOL, [](const httplib::Request&, httplib::Response& res) {
        res.set_content(htmlSayfasiUret(), "text/html; charset=utf-8");
    });

    sunucu.Get(GIZLI_YOL + "/cihazlar", [](const httplib::Request&, httplib::Response& res) {
        eskiCihazlariTemizle();
        res.set_content(cihazlarJson(), "application/json; charset=utf-8");
    });

    sunucu.Post(GIZLI_YOL + "/cihaz-ekle", [](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_param("ip")) {
            res.status = 400;
            res.set_content("IP eksik", "text/plain");
            return;
        }
        std::string ip = kirp(req.get_param_value("ip"));
        in_addr testAddr{};
        if (inet_pton(AF_INET, ip.c_str(), &testAddr) != 1 || ip == yerelIp) {
            res.status = 400;
            res.set_content("Gecersiz IP", "text/plain");
            return;
        }
        std::string ad = req.has_param("ad") ? kirp(req.get_param_value("ad")) : "";
        if (ad.empty()) ad = "PC-" + ip;

        std::lock_guard<std::mutex> lock(cihazMutex);
        CihazBilgi c;
        c.ip = ip;
        c.ad = ad;
        c.port = PORT;
        c.anaMi = false;
        c.yerelMi = false;
        c.manuelMi = true;
        c.sonGorulme = std::chrono::steady_clock::now();
        cihazlar[ip] = c;
        res.set_content("OK", "text/plain");
    });

    // Cihaza grup atama (uzak cihazsa ona da iletip grup.txt kaydettirir)
    sunucu.Post(GIZLI_YOL + "/cihaz-grup", [](const httplib::Request& req, httplib::Response& res) {
        std::string grup = req.has_param("grup") ? grupTemizle(req.get_param_value("grup")) : "";
        std::string hedefIp = req.has_param("ip") ? kirp(req.get_param_value("ip")) : yerelIp;

        if (hedefIp.empty() || hedefIp == yerelIp || hedefIp == "LOCAL") {
            yerelGrupGuncelle(grup);
            res.set_content("OK", "text/plain");
            return;
        }

        {
            std::lock_guard<std::mutex> lock(cihazMutex);
            auto it = cihazlar.find(hedefIp);
            if (it != cihazlar.end()) it->second.grup = grup;
        }

        std::string yol = GIZLI_YOL + "/cihaz-grup?ip=LOCAL&grup=" + urlKodla(grup);
        std::thread([hedefIp, yol]() {
            httplib::Client cli(hedefIp, cihazPortuBul(hedefIp));
            cli.set_connection_timeout(2, 0);
            cli.set_read_timeout(3, 0);
            cli.Post(yol, "", "text/plain");
        }).detach();

        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/senkronla", [](const httplib::Request&, httplib::Response& res) {
        auto dosyalar = sesDosyalariniGetir();
        auto uzaklar = uzakCihazlariGetir();
        if (uzaklar.empty()) {
            res.status = 400;
            res.set_content("Agda baska PC yok", "text/plain; charset=utf-8");
            return;
        }
        if (dosyalar.empty()) {
            res.status = 400;
            res.set_content("Kopyalanacak ses yok", "text/plain; charset=utf-8");
            return;
        }

        int gonderilenDosya = 0;
        for (const auto& p : dosyalar) {
            std::ifstream f(p, std::ios::binary);
            if (!f) continue;
            std::string icerik((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            std::string yol = GIZLI_YOL + "/yukle-raw?ad=" + urlKodla(p.filename().u8string()) + "&cal=0";
            listeyeParalelPost(uzaklar, yol, icerik, "application/octet-stream");
            gonderilenDosya++;
        }

        res.set_content(std::to_string(gonderilenDosya) + " SES -> " +
                        std::to_string(uzaklar.size()) + " PC SENKRONLANDI",
                        "text/plain; charset=utf-8");
    });

    sunucu.Get(GIZLI_YOL + "/liste", [](const httplib::Request& req, httplib::Response& res) {
        std::string hedef = hedefAl(req);
        if (hedef != "LOCAL" && hedef != "ALL" && hedef != "ROULETTE" && hedef.rfind("GROUP:", 0) != 0) {
            uzakGet(hedef, tamYolOlustur(req), res);
            return;
        }
        res.set_content(sesListesiJson(), "application/json; charset=utf-8");
    });

    sunucu.Get(GIZLI_YOL + "/durum", [](const httplib::Request& req, httplib::Response& res) {
        std::string hedef = hedefAl(req);
        if (hedef != "LOCAL" && hedef != "ALL" && hedef != "ROULETTE" && hedef.rfind("GROUP:", 0) != 0) {
            uzakGet(hedef, tamYolOlustur(req), res);
            return;
        }
        size_t aktifSayi = 0;
        float sb = 1.0f;
        float db = 0.0f;
        {
            std::lock_guard<std::mutex> lock(sesMutex);
            bitenSesleriTemizleKilitli();
            aktifSayi = aktifSesler.size();
            sb = soundboardSes;
            db = boostDb;
        }
        float pc = pcSesAl();
        bool mute = pcMuteAl();

        std::string json =
            "{\"pcSes\":" + std::to_string(pc) +
            ",\"pcMute\":" + (mute ? "true" : "false") +
            ",\"sesKilitli\":" + (sesKilitli.load() ? "true" : "false") +
            ",\"sbSes\":" + std::to_string(sb) +
            ",\"boostDb\":" + std::to_string(db) +
            ",\"aktif\":" + std::to_string(aktifSayi) +
            ",\"bekleyen\":" + std::to_string(bekleyenZamanlayici.load()) + "}";
        res.set_content(json, "application/json; charset=utf-8");
    });

    // Ses çalma (Dalga + Koro + Rulet + Grup destekli)
    sunucu.Post(GIZLI_YOL + "/cal", [](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_param("dosya")) {
            res.status = 400;
            res.set_content("Dosya parametresi eksik", "text/plain");
            return;
        }

        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz yok", "text/plain");
            return;
        }

        float temelPitch = 1.0f;
        bool loop = false;
        bool tekli = false;
        int temelMs = istekToplamGecikmeMs(req);
        std::string mod = req.has_param("mod") ? req.get_param_value("mod") : "normal";
        int dalgaMs = 300;
        try {
            if (req.has_param("pitch")) temelPitch = std::clamp(std::stof(req.get_param_value("pitch")), 0.5f, 2.0f);
            if (req.has_param("loop")) loop = (req.get_param_value("loop") == "1");
            if (req.has_param("tekli")) tekli = (req.get_param_value("tekli") == "1");
            if (req.has_param("dalgaMs")) dalgaMs = std::clamp(std::stoi(req.get_param_value("dalgaMs")), 50, 3000);
        } catch (...) {}

        std::string temizAd = guvenliDosyaAdi(req.get_param_value("dosya"));
        fs::path tamYol = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);

        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, tamYolOlustur(req), "", "text/plain", res);
            return;
        }

        bool yerelBasarili = false;
        bool yerelCalindi = false;
        bool coklu = (hedefler.size() > 1);

        for (size_t i = 0; i < hedefler.size(); ++i) {
            const auto& c = hedefler[i];
            int ekMs = 0;
            float p = temelPitch;
            if (coklu && mod == "dalga") {
                ekMs = static_cast<int>(i) * dalgaMs;
            } else if (coklu && mod == "koro") {
                ekMs = rastgeleInt(0, 220);
                p = std::clamp(temelPitch * rastgeleFloat(0.88f, 1.12f), 0.5f, 2.0f);
            }

            if (c.yerelMi) {
                yerelCalindi = true;
                yerelBasarili = yerelOynatmaPlanla(tamYol, p, loop, tekli, temelMs + ekMs);
            } else {
                std::ostringstream ps;
                ps << std::fixed << std::setprecision(2) << p;
                std::string yol = yolOlustur(GIZLI_YOL + "/cal", req.params, {
                    {"pitch", ps.str()},
                    {"gecikme", "0"},
                    {"gecikmeMs", std::to_string(temelMs + ekMs)},
                    {"mod", "normal"}
                });
                std::thread([c, yol]() {
                    httplib::Client cli(c.ip, c.port);
                    cli.set_connection_timeout(2, 0);
                    cli.set_read_timeout(5, 0);
                    cli.Post(yol, "", "text/plain");
                }).detach();
            }
        }

        if (!coklu && yerelCalindi && !yerelBasarili) {
            res.status = 404;
            res.set_content("Dosya bulunamadi", "text/plain");
        } else {
            res.set_content("OK", "text/plain");
        }
    });

    // Rastgele ses (Dalga/Koro modunda aynı seçilen sesi tüm hedeflere yayar)
    sunucu.Post(GIZLI_YOL + "/rastgele", [](const httplib::Request& req, httplib::Response& res) {
        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz yok", "text/plain");
            return;
        }

        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, tamYolOlustur(req), "", "text/plain", res);
            return;
        }

        auto dosyalar = sesDosyalariniGetir();
        if (dosyalar.empty()) {
            res.status = (hedefler.size() > 1 ? 200 : 404);
            res.set_content("Klasorde ses yok", "text/plain");
            return;
        }

        const fs::path& secilen = dosyalar[rastgeleInt(0, static_cast<int>(dosyalar.size()) - 1)];
        float temelPitch = 1.0f;
        bool loop = false;
        bool tekli = false;
        int temelMs = istekToplamGecikmeMs(req);
        std::string mod = req.has_param("mod") ? req.get_param_value("mod") : "normal";
        int dalgaMs = 300;
        try {
            if (req.has_param("pitch")) temelPitch = std::clamp(std::stof(req.get_param_value("pitch")), 0.5f, 2.0f);
            if (req.has_param("loop")) loop = (req.get_param_value("loop") == "1");
            if (req.has_param("tekli")) tekli = (req.get_param_value("tekli") == "1");
            if (req.has_param("dalgaMs")) dalgaMs = std::clamp(std::stoi(req.get_param_value("dalgaMs")), 50, 3000);
        } catch (...) {}

        bool coklu = (hedefler.size() > 1);
        for (size_t i = 0; i < hedefler.size(); ++i) {
            const auto& c = hedefler[i];
            int ekMs = 0;
            float p = temelPitch;
            if (coklu && mod == "dalga") {
                ekMs = static_cast<int>(i) * dalgaMs;
            } else if (coklu && mod == "koro") {
                ekMs = rastgeleInt(0, 220);
                p = std::clamp(temelPitch * rastgeleFloat(0.88f, 1.12f), 0.5f, 2.0f);
            }

            if (c.yerelMi) {
                yerelOynatmaPlanla(secilen, p, loop, tekli, temelMs + ekMs);
            } else {
                std::ostringstream ps;
                ps << std::fixed << std::setprecision(2) << p;
                std::string hedefPath = (mod == "dalga" || mod == "koro")
                                            ? (GIZLI_YOL + "/cal")
                                            : (GIZLI_YOL + "/rastgele");
                std::map<std::string, std::string> ek = {
                    {"pitch", ps.str()},
                    {"gecikme", "0"},
                    {"gecikmeMs", std::to_string(temelMs + ekMs)},
                    {"mod", "normal"}
                };
                if (mod == "dalga" || mod == "koro") ek["dosya"] = secilen.filename().u8string();
                std::string yol = yolOlustur(hedefPath, req.params, ek);
                std::thread([c, yol]() {
                    httplib::Client cli(c.ip, c.port);
                    cli.set_connection_timeout(2, 0);
                    cli.set_read_timeout(5, 0);
                    cli.Post(yol, "", "text/plain");
                }).detach();
            }
        }
        res.set_content(secilen.stem().u8string(), "text/plain; charset=utf-8");
    });

    // TTS (Dalga + Koro + Rulet + Grup destekli)
    sunucu.Post(GIZLI_YOL + "/tts", [](const httplib::Request& req, httplib::Response& res) {
        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz yok", "text/plain");
            return;
        }

        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, tamYolOlustur(req), req.body, "text/plain; charset=utf-8", res);
            return;
        }

        int temelHiz = 0;
        int temelMs = istekToplamGecikmeMs(req);
        std::string mod = req.has_param("mod") ? req.get_param_value("mod") : "normal";
        int dalgaMs = 300;
        try {
            if (req.has_param("hiz")) temelHiz = std::clamp(std::stoi(req.get_param_value("hiz")), -6, 6);
            if (req.has_param("dalgaMs")) dalgaMs = std::clamp(std::stoi(req.get_param_value("dalgaMs")), 50, 3000);
        } catch (...) {}

        bool coklu = (hedefler.size() > 1);
        for (size_t i = 0; i < hedefler.size(); ++i) {
            const auto& c = hedefler[i];
            int ekMs = 0;
            int h = temelHiz;
            if (coklu && mod == "dalga") {
                ekMs = static_cast<int>(i) * dalgaMs;
            } else if (coklu && mod == "koro") {
                ekMs = rastgeleInt(0, 300);
                h = std::clamp(temelHiz + rastgeleInt(-2, 2), -6, 6);
            }

            if (c.yerelMi) {
                pcKonustur(req.body, h, temelMs + ekMs);
            } else {
                std::string yol = yolOlustur(GIZLI_YOL + "/tts", req.params, {
                    {"hiz", std::to_string(h)},
                    {"gecikme", "0"},
                    {"gecikmeMs", std::to_string(temelMs + ekMs)},
                    {"mod", "normal"}
                });
                std::string metin = req.body;
                std::thread([c, yol, metin]() {
                    httplib::Client cli(c.ip, c.port);
                    cli.set_connection_timeout(2, 0);
                    cli.set_read_timeout(5, 0);
                    cli.Post(yol, metin, "text/plain; charset=utf-8");
                }).detach();
            }
        }
        res.set_content("OK", "text/plain");
    });

    // Sesle Senkron Windows Hata/Uyarı Penceresi (Dalga + Koro + Rulet + Grup destekli)
    sunucu.Post(GIZLI_YOL + "/popup", [](const httplib::Request& req, httplib::Response& res) {
        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz yok", "text/plain");
            return;
        }

        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, tamYolOlustur(req), req.body, "text/plain; charset=utf-8", res);
            return;
        }

        std::string baslik = req.has_param("baslik") ? req.get_param_value("baslik") : "Sistem Hatasi";
        std::string tip = req.has_param("tip") ? req.get_param_value("tip") : "error";
        std::string ses = req.has_param("ses") ? req.get_param_value("ses") : "";
        std::string mod = req.has_param("mod") ? req.get_param_value("mod") : "normal";
        float temelPitch = 1.0f;
        int temelMs = istekToplamGecikmeMs(req);
        int dalgaMs = 300;
        try {
            if (req.has_param("pitch")) temelPitch = std::clamp(std::stof(req.get_param_value("pitch")), 0.5f, 2.0f);
            if (req.has_param("dalgaMs")) dalgaMs = std::clamp(std::stoi(req.get_param_value("dalgaMs")), 50, 3000);
        } catch (...) {}

        bool coklu = (hedefler.size() > 1);
        for (size_t i = 0; i < hedefler.size(); ++i) {
            const auto& c = hedefler[i];
            int ekMs = 0;
            float p = temelPitch;
            if (coklu && mod == "dalga") {
                ekMs = static_cast<int>(i) * dalgaMs;
            } else if (coklu && mod == "koro") {
                ekMs = rastgeleInt(0, 220);
                p = std::clamp(temelPitch * rastgeleFloat(0.88f, 1.12f), 0.5f, 2.0f);
            }

            if (c.yerelMi) {
                yerelPopupGoster(baslik, req.body, tip, ses, p, temelMs + ekMs);
            } else {
                std::ostringstream ps;
                ps << std::fixed << std::setprecision(2) << p;
                std::string yol = yolOlustur(GIZLI_YOL + "/popup", req.params, {
                    {"pitch", ps.str()},
                    {"gecikme", "0"},
                    {"gecikmeMs", std::to_string(temelMs + ekMs)},
                    {"mod", "normal"}
                });
                std::string mesaj = req.body;
                std::thread([c, yol, mesaj]() {
                    httplib::Client cli(c.ip, c.port);
                    cli.set_connection_timeout(2, 0);
                    cli.set_read_timeout(5, 0);
                    cli.Post(yol, mesaj, "text/plain; charset=utf-8");
                }).detach();
            }
        }
        res.set_content("OK", "text/plain");
    });

    // Proxy ve senkronizasyon için iç binary yükleme ucu
    sunucu.Post(GIZLI_YOL + "/yukle-raw", [](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_param("ad")) {
            res.status = 400;
            res.set_content("Dosya adi eksik", "text/plain");
            return;
        }
        std::string temizAd = guvenliDosyaAdi(req.get_param_value("ad"));
        fs::path kayitYolu = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);
        if (!desteklenenSesMi(kayitYolu)) {
            res.status = 400;
            res.set_content("Desteklenmeyen format", "text/plain");
            return;
        }

        std::ofstream cikti(kayitYolu, std::ios::binary);
        if (!cikti) {
            res.status = 500;
            res.set_content("Kaydedilemedi", "text/plain");
            return;
        }
        cikti.write(req.body.data(), static_cast<std::streamsize>(req.body.size()));
        cikti.close();

        bool anindaCal = (!req.has_param("cal") || req.get_param_value("cal") != "0");
        if (anindaCal) sesCal(kayitYolu, 1.0f, false, false);
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/yukle", [](const httplib::Request& req, httplib::Response& res) {
        if (!req.form.has_file("ses")) {
            res.status = 400;
            res.set_content("Ses dosyasi bulunamadi", "text/plain");
            return;
        }

        const auto& dosya = req.form.get_file("ses");
        std::string temizAd = guvenliDosyaAdi(dosya.filename);
        fs::path kayitYolu = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);

        if (!desteklenenSesMi(kayitYolu)) {
            res.status = 400;
            res.set_content("Sadece .mp3, .wav veya .flac yukleyebilirsin", "text/plain");
            return;
        }

        std::string kurbanAd;
        auto hedefler = hedefCihazlariCoz(req, &kurbanAd);
        if (!kurbanAd.empty()) res.set_header("X-Kurban-Ad", urlKodla(kurbanAd));
        if (hedefler.empty()) {
            res.status = 404;
            res.set_content("Hedef cihaz yok", "text/plain");
            return;
        }

        std::string rawYol = GIZLI_YOL + "/yukle-raw?ad=" + urlKodla(temizAd) + "&cal=1";
        if (hedefler.size() == 1 && !hedefler[0].yerelMi) {
            uzakPost(hedefler[0].ip, rawYol, dosya.content, "application/octet-stream", res);
            return;
        }

        bool yerelVar = false;
        for (const auto& c : hedefler) {
            if (c.yerelMi) yerelVar = true;
        }

        if (yerelVar) {
            std::ofstream cikti(kayitYolu, std::ios::binary);
            if (!cikti) {
                res.status = 500;
                res.set_content("Dosya kaydedilemedi", "text/plain");
                return;
            }
            cikti.write(dosya.content.data(), static_cast<std::streamsize>(dosya.content.size()));
            cikti.close();
            sesCal(kayitYolu, 1.0f, false, false);
        }

        listeyeParalelPost(hedefler, rawYol, dosya.content, "application/octet-stream");
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/yeniden-adlandir", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", true, [&]() {
            if (!req.has_param("eski") || !req.has_param("yeni")) {
                res.status = 400;
                res.set_content("Parametre eksik", "text/plain");
                return;
            }
            std::string eskiAd = guvenliDosyaAdi(req.get_param_value("eski"));
            std::string yeniKok = guvenliDosyaAdi(req.get_param_value("yeni"));
            if (yeniKok.empty()) {
                res.status = 400;
                res.set_content("Gecersiz isim", "text/plain");
                return;
            }

            fs::path eskiYol = fs::u8path(SES_KLASORU) / fs::u8path(eskiAd);
            if (!fs::exists(eskiYol)) {
                res.status = 404;
                res.set_content("Dosya bulunamadi", "text/plain");
                return;
            }

            fs::path yeniYol = fs::u8path(SES_KLASORU) / fs::u8path(yeniKok + eskiYol.extension().u8string());
            std::error_code ec;
            fs::rename(eskiYol, yeniYol, ec);
            if (ec) {
                {
                    std::lock_guard<std::mutex> lock(sesMutex);
                    tumSesleriDurdurKilitli();
                }
                ec.clear();
                fs::rename(eskiYol, yeniYol, ec);
            }

            if (ec) {
                res.status = 500;
                res.set_content("Yeniden adlandirilamadi", "text/plain");
            } else {
                res.set_content(yeniYol.filename().u8string(), "text/plain; charset=utf-8");
            }
        });
    });

    sunucu.Post(GIZLI_YOL + "/sil", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", true, [&]() {
            if (req.has_param("dosya")) {
                std::string temizAd = guvenliDosyaAdi(req.get_param_value("dosya"));
                fs::path tamYol = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);
                std::error_code ec;
                fs::remove(tamYol, ec);
                if (ec) {
                    std::lock_guard<std::mutex> lock(sesMutex);
                    tumSesleriDurdurKilitli();
                    ec.clear();
                    fs::remove(tamYol, ec);
                }
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/pc-ses", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            if (req.has_param("seviye")) {
                try {
                    float s = std::clamp(std::stof(req.get_param_value("seviye")), 0.0f, 1.0f);
                    if (sesKilitli.load()) sesKilitSeviye = s;
                    pcSesAyarla(s);
                } catch (...) {}
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/pc-mute", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            if (req.has_param("durum")) {
                bool m = (req.get_param_value("durum") == "1");
                if (sesKilitli.load()) sesKilitMute = m;
                pcMuteAyarla(m);
            }
            res.set_content("OK", "text/plain");
        });
    });

    // Ses Kilidi (Anti-Kısma)
    sunucu.Post(GIZLI_YOL + "/ses-kilidi", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            bool aktif = (req.has_param("aktif") && req.get_param_value("aktif") == "1");
            if (aktif) {
                float seviye = pcSesAl();
                bool mute = pcMuteAl();
                try {
                    if (req.has_param("seviye")) seviye = std::clamp(std::stof(req.get_param_value("seviye")), 0.0f, 1.0f);
                    if (req.has_param("mute")) mute = (req.get_param_value("mute") == "1");
                } catch (...) {}
                sesKilitSeviye = seviye;
                sesKilitMute = mute;
                sesKilitli = true;
                pcMuteAyarla(mute);
                if (!mute) pcSesAyarla(seviye);
            } else {
                sesKilitli = false;
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/sb-ses", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            if (req.has_param("seviye")) {
                try {
                    float seviye = std::clamp(std::stof(req.get_param_value("seviye")), 0.0f, 1.0f);
                    std::lock_guard<std::mutex> lock(sesMutex);
                    soundboardSes = seviye;
                    soundboardKazancGuncelle();
                } catch (...) {}
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/boost", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            if (req.has_param("db")) {
                try {
                    float db = std::clamp(std::stof(req.get_param_value("db")), 0.0f, 20.0f);
                    std::lock_guard<std::mutex> lock(sesMutex);
                    boostDb = db;
                    soundboardKazancGuncelle();
                } catch (...) {}
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/medya", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            if (req.has_param("komut")) {
                std::string k = req.get_param_value("komut");
                if (k == "playpause") medyaTusuGonder(VK_MEDIA_PLAY_PAUSE);
                else if (k == "next") medyaTusuGonder(VK_MEDIA_NEXT_TRACK);
                else if (k == "prev") medyaTusuGonder(VK_MEDIA_PREV_TRACK);
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/fadeout", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            std::lock_guard<std::mutex> lock(sesMutex);
            auto hedefZaman = std::chrono::steady_clock::now() + std::chrono::milliseconds(1550);
            for (auto& s : aktifSesler) {
                ma_sound_set_fade_in_milliseconds(&s->ses, -1.0f, 0.0f, 1500);
                s->fadeBitiyor = true;
                s->bitisZamani = hedefZaman;
            }
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/sustur", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            zamanlayiciIptal++;
            std::lock_guard<std::mutex> lock(sesMutex);
            tumSesleriDurdurKilitli();
            res.set_content("Susturuldu", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/zamanlayici-iptal", [&standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", false, [&]() {
            zamanlayiciIptal++;
            res.set_content("OK", "text/plain");
        });
    });

    sunucu.Post(GIZLI_YOL + "/kapat", [&sunucu, &standartYonlendir](const httplib::Request& req, httplib::Response& res) {
        standartYonlendir(req, res, "text/plain", true, [&]() {
            res.set_content("Kapatiliyor", "text/plain");
            std::thread([&sunucu]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                sunucu.stop();
            }).detach();
        });
    });

    sunucu.listen("0.0.0.0", PORT);

    calisiyor = false;
    zamanlayiciIptal++;
    if (kesifThread.joinable()) kesifThread.join();
    if (temizleyici.joinable()) temizleyici.join();

    {
        std::lock_guard<std::mutex> lock(sesMutex);
        tumSesleriDurdurKilitli();
        ma_engine_uninit(&sesMotoru);
    }

    WSACleanup();
    return 0;
}