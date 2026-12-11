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
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace fs = std::filesystem;

// --- AYARLAR ---
const std::string GIZLI_YOL = "/vox";
const int PORT = 5000;
const std::string SES_KLASORU = "sounds";

// MinGW/TDM-GCC uyumu için WASAPI GUID tanımları (ekstra -luuid gerekmez)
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

// Global durum
ma_engine sesMotoru;
std::mutex sesMutex;
std::vector<std::unique_ptr<AktifSes>> aktifSesler;

float soundboardSes = 1.0f;  // 0.0 - 1.0
float boostDb = 0.0f;        // 0.0 - 20.0 dB (1x - 10x)

std::atomic<bool> calisiyor{true};
std::atomic<uint64_t> zamanlayiciIptal{0};
std::atomic<int> bekleyenZamanlayici{0};

// ============================================================================
// YARDIMCI FONKSİYONLAR
// ============================================================================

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
    std::wstring res(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()), &res[0], len);
    return res;
}

// Gerçek yerel ağ IP adresini bulur
std::string yerelIpBul() {
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) return "127.0.0.1";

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

    WSACleanup();
    return bulunanIp;
}

// ============================================================================
// WINDOWS PC ANA SES & MEDYA KONTROLÜ (WASAPI + SendInput)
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

// Arka planda konsol açmadan Windows SAPI ile metin okur
void pcKonustur(const std::string& metin, int hiz) {
    if (metin.empty()) return;
    hiz = std::clamp(hiz, -6, 6);
    std::string b64 = base64Kodla(metin);

    std::string psKod =
        "Add-Type -AssemblyName System.Speech;"
        "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer;"
        "$s.Rate = " + std::to_string(hiz) + ";"
        "$t = [System.Text.Encoding]::UTF8.GetString([System.Convert]::FromBase64String('" + b64 + "'));"
        "$s.Speak($t);";

    std::wstring cmd = L"powershell.exe -NoProfile -WindowStyle Hidden -Command \"" + utf8ToWide(psKod) + L"\"";

    std::thread([cmd]() mutable {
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
// SOUNDBOARD MOTORU (BOOST, PITCH, LOOP, FADE-OUT, OVERLAP)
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
// WEB ARAYÜZÜ (TEK DOSYA, SIFIR HARİCİ BAĞIMLILIK)
// ============================================================================

std::string htmlSayfasiUret() {
    return R"HTML(<!DOCTYPE html>
<html lang="tr">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <title>JSU-Vox Pro</title>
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
        .badge {
            font-size: 11px; padding: 4px 8px; border-radius: 4px;
            background: #161616; border: 1px solid #2c2c2c; color: #a3a3a3;
        }
        .badge.live { border-color: #22c55e; color: #4ade80; }
        .panel {
            background: #121212; border: 1px solid #242424; border-radius: 8px;
            padding: 12px; margin-bottom: 12px;
        }
        .panel-title {
            font-size: 11px; color: #737373; letter-spacing: 1px;
            margin-bottom: 10px; display: flex; justify-content: space-between;
        }
        .row { display: flex; gap: 8px; align-items: center; margin-bottom: 8px; }
        .row:last-child { margin-bottom: 0; }
        .lbl { font-size: 12px; min-width: 78px; color: #d4d4d4; }
        .val { font-size: 12px; min-width: 52px; text-align: right; color: #fff; font-weight: 700; }
        input[type="range"] { flex: 1; accent-color: #ffffff; cursor: pointer; }
        input[type="range"].boost { accent-color: #f59e0b; }
        input[type="text"], select {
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
        .btn-danger { background: #260d0d; border-color: #7f1d1d; color: #fca5a5; }
        .btn-danger:active { background: #dc2626; color: #fff; }
        .btn-mini { padding: 5px 8px; font-size: 11px; }
        .grid-3 { display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px; }
        .grid-4 { display: grid; grid-template-columns: repeat(4, 1fr); gap: 6px; }
        .sound-grid { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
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
        <h1>JSU-VOX</h1>
        <span class="badge" id="durumBadge">HAZIR</span>
    </header>

    <!-- 1. AYRI SES MIKSERI & VOLUME BOOSTER -->
    <div class="panel">
        <div class="panel-title">
            <span>SES MIKSERI & BOOSTER</span>
            <span id="aktifBilgi">0 caliyor</span>
        </div>

        <div class="row">
            <span class="lbl">PC ANA</span>
            <input type="range" id="pcSlider" min="0" max="100" value="50"
                   onpointerdown="surukleniyor=true" onpointerup="surukleniyor=false"
                   oninput="pcSesAyarla(this.value)">
            <span class="val" id="pcVal">50%</span>
            <button class="btn-mini" id="pcMuteBtn" onclick="pcMuteToggle()">MUTE</button>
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

    <!-- 2. PC MEDYA KUMANDASI & HIZLI DURDURMA -->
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

    <!-- 3. EFEKT, PITCH, LOOP, PUSU ZAMANLAYICI -->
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

    <!-- 4. SES LISTESI -->
    <div class="panel">
        <div class="row" style="margin-bottom:10px;">
            <input type="text" id="arama" placeholder="Ses ara..." oninput="listeyiCiz()">
            <button id="favFiltreBtn" onclick="favFiltreToggle()" style="white-space:nowrap;">★ FAV</button>
        </div>
        <div class="sound-grid" id="liste"></div>
    </div>

    <!-- 5. CANLI YAZ-KONUSTUR (TTS) -->
    <div class="panel">
        <div class="panel-title"><span>PC KONUSTUR (TTS)</span><span id="ttsHizVal">Hiz: 0</span></div>
        <div class="row">
            <input type="text" id="ttsMetin" placeholder="PC'nin soyleyecegi metni yaz..."
                   onkeydown="if(event.key==='Enter') ttsGonder()">
            <button class="btn-white" onclick="ttsGonder()" style="white-space:nowrap;">OKU</button>
        </div>
        <div class="row">
            <span class="lbl">KONUSMA</span>
            <input type="range" id="ttsHiz" min="-6" max="6" value="0"
                   oninput="document.getElementById('ttsHizVal').textContent='Hiz: '+this.value">
        </div>
    </div>

    <!-- 6. CUSTOM SES YUKLE -->
    <div class="panel">
        <div class="panel-title"><span>CUSTOM SES YUKLE (.mp3 / .wav / .flac)</span></div>
        <input type="file" id="sesDosyasi" accept=".mp3,.wav,.flac,audio/*">
        <button class="btn-white" style="width:100%;" onclick="customSesGonder()">YUKLE VE ANINDA CAL</button>
    </div>

    <script>
        const BASE = location.pathname.replace(/\/$/, '');
        let tumSesler = [];
        let favoriler = new Set(JSON.parse(localStorage.getItem('jsuvox_favs') || '[]'));
        let sadeceFav = false;
        let tekliMod = false;
        let loopMod = false;
        let pcMuted = false;
        let surukleniyor = false;

        function badgeYaz(metin, canli = false) {
            const el = document.getElementById('durumBadge');
            el.textContent = metin;
            el.className = canli ? 'badge live' : 'badge';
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

        async function listeyiYukle() {
            const res = await fetch(BASE + '/liste');
            tumSesler = await res.json();
            listeyiCiz();
        }

        function listeyiCiz() {
            const q = document.getElementById('arama').value.toLowerCase();
            const alan = document.getElementById('liste');
            alan.innerHTML = '';

            let suzulmus = tumSesler.filter(s => {
                if (sadeceFav && !favoriler.has(s.file)) return false;
                return s.name.toLowerCase().includes(q);
            });

            // Favorileri her zaman en uste sabitle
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
            return `&pitch=${pitch}&loop=${loopMod ? 1 : 0}&tekli=${tekliMod ? 1 : 0}&gecikme=${gecikme}`;
        }

        async function sesCal(dosya, ad) {
            const gecikme = parseInt(document.getElementById('gecikmeSec').value, 10);
            badgeYaz(gecikme > 0 ? `PUSU ${gecikme}s: ${ad}` : `CALIYOR: ${ad}`, true);
            await fetch(BASE + '/cal?dosya=' + encodeURIComponent(dosya) + calParametreleri(), { method: 'POST' });
            durumCek();
        }

        async function rastgeleCal() {
            const res = await fetch(BASE + '/rastgele?x=1' + calParametreleri(), { method: 'POST' });
            const ad = await res.text();
            badgeYaz('RASTGELE: ' + ad, true);
            durumCek();
        }

        let pcTimer = null;
        function pcSesAyarla(v) {
            document.getElementById('pcVal').textContent = v + '%';
            clearTimeout(pcTimer);
            pcTimer = setTimeout(() => {
                fetch(BASE + '/pc-ses?seviye=' + (v / 100), { method: 'POST' });
            }, 50);
        }

        async function pcMuteToggle() {
            pcMuted = !pcMuted;
            await fetch(BASE + '/pc-mute?durum=' + (pcMuted ? 1 : 0), { method: 'POST' });
            pcMuteButonGuncelle();
        }

        function pcMuteButonGuncelle() {
            const b = document.getElementById('pcMuteBtn');
            b.textContent = pcMuted ? 'MUTED' : 'MUTE';
            b.className = pcMuted ? 'btn-mini btn-danger' : 'btn-mini';
        }

        let sbTimer = null;
        function sbSesAyarla(v) {
            document.getElementById('sbVal').textContent = v + '%';
            clearTimeout(sbTimer);
            sbTimer = setTimeout(() => {
                fetch(BASE + '/sb-ses?seviye=' + (v / 100), { method: 'POST' });
            }, 50);
        }

        let boostTimer = null;
        function boostAyarla(db) {
            document.getElementById('boostVal').textContent = '+' + db + ' dB';
            document.getElementById('overdriveBtn').className =
                parseInt(db, 10) >= 18 ? 'btn-mini btn-boost-on' : 'btn-mini';
            clearTimeout(boostTimer);
            boostTimer = setTimeout(() => {
                fetch(BASE + '/boost?db=' + db, { method: 'POST' });
            }, 50);
        }

        function overdriveToggle() {
            const sl = document.getElementById('boostSlider');
            const yeni = parseInt(sl.value, 10) >= 18 ? 0 : 20;
            sl.value = yeni;
            boostAyarla(yeni);
        }

        async function medya(komut) {
            await fetch(BASE + '/medya?komut=' + komut, { method: 'POST' });
            badgeYaz('MEDYA: ' + komut.toUpperCase());
        }

        async function fadeOut() {
            await fetch(BASE + '/fadeout', { method: 'POST' });
            badgeYaz('FADE OUT...');
        }

        async function hepsiniSustur() {
            await fetch(BASE + '/sustur', { method: 'POST' });
            badgeYaz('SUSTURULDU');
            durumCek();
        }

        async function zamanlayiciIptalEt() {
            await fetch(BASE + '/zamanlayici-iptal', { method: 'POST' });
            badgeYaz('PUSULAR IPTAL');
            durumCek();
        }

        async function ttsGonder() {
            const inp = document.getElementById('ttsMetin');
            const metin = inp.value.trim();
            if (!metin) return;
            const hiz = document.getElementById('ttsHiz').value;
            badgeYaz('TTS OKUYOR...', true);
            await fetch(BASE + '/tts?hiz=' + hiz, { method: 'POST', body: metin });
            inp.value = '';
        }

        async function customSesGonder() {
            const input = document.getElementById('sesDosyasi');
            if (!input.files.length) return alert('Once bir ses dosyasi sec!');
            badgeYaz('YUKLENIYOR...');
            const formData = new FormData();
            formData.append('ses', input.files[0]);
            const res = await fetch(BASE + '/yukle', { method: 'POST', body: formData });
            if (res.ok) {
                input.value = '';
                badgeYaz('YUKLENDI', true);
                await listeyiYukle();
            } else {
                badgeYaz('HATA');
                alert(await res.text());
            }
        }

        async function sesYenidenAdlandir(dosya, eskiAd) {
            const yeniAd = prompt('Yeni isim:', eskiAd);
            if (!yeniAd || yeniAd.trim() === eskiAd) return;
            const res = await fetch(
                BASE + '/yeniden-adlandir?eski=' + encodeURIComponent(dosya) +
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
            await fetch(BASE + '/sil?dosya=' + encodeURIComponent(dosya), { method: 'POST' });
            favoriler.delete(dosya);
            favKaydet();
            badgeYaz('SILINDI');
            await listeyiYukle();
        }

        async function sunucuyuKapat() {
            if (!confirm('Bilgisayardaki JSU-Vox tamamen kapatilsin mi?')) return;
            await fetch(BASE + '/kapat', { method: 'POST' });
            badgeYaz('KAPANDI');
        }

        async function durumCek() {
            try {
                const res = await fetch(BASE + '/durum');
                const d = await res.json();
                document.getElementById('aktifBilgi').textContent = d.aktif + ' caliyor';
                document.getElementById('iptalBtn').textContent = '⏱ ' + d.bekleyen;
                document.getElementById('iptalBtn').className = d.bekleyen > 0 ? 'btn-boost-on' : '';

                pcMuted = d.pcMute;
                pcMuteButonGuncelle();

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

        listeyiYukle();
        durumCek();
        setInterval(durumCek, 2000);
    </script>
</body>
</html>)HTML";
}

// ============================================================================
// ANA PROGRAM
// ============================================================================

int main() {
    fs::path sesKlasorYolu = fs::u8path(SES_KLASORU);
    if (!fs::exists(sesKlasorYolu)) {
        fs::create_directory(sesKlasorYolu);
    }

    if (ma_engine_init(NULL, &sesMotoru) != MA_SUCCESS) {
        std::cerr << "Ses motoru baslatilamadi!" << std::endl;
        return -1;
    }

    soundboardKazancGuncelle();
    std::string ip = yerelIpBul();

    std::cout << "==================================================" << std::endl;
    std::cout << "  JSU-VOX PRO AKTIF" << std::endl;
    std::cout << "  Telefon Adresi: http://" << ip << ":" << PORT << GIZLI_YOL << std::endl;
    std::cout << "==================================================" << std::endl;
    std::cout << "  5 saniye icinde arka plana aliniyor..." << std::endl;

    std::this_thread::sleep_for(std::chrono::seconds(5));
    FreeConsole();

    // Biten veya fade-out tamamlanan sesleri otomatik temizleyen hafif thread
    std::thread temizleyici([]() {
        while (calisiyor) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            std::lock_guard<std::mutex> lock(sesMutex);
            bitenSesleriTemizleKilitli();
        }
    });

    httplib::Server sunucu;

    auto oynatmaTetikle = [](const fs::path& tamYol, const httplib::Request& req) {
        float pitch = 1.0f;
        bool loop = false;
        bool tekli = false;
        int gecikme = 0;

        try {
            if (req.has_param("pitch")) pitch = std::stof(req.get_param_value("pitch"));
            if (req.has_param("loop")) loop = (req.get_param_value("loop") == "1");
            if (req.has_param("tekli")) tekli = (req.get_param_value("tekli") == "1");
            if (req.has_param("gecikme")) gecikme = std::clamp(std::stoi(req.get_param_value("gecikme")), 0, 60);
        } catch (...) {}

        if (gecikme <= 0) {
            return sesCal(tamYol, pitch, loop, tekli);
        }

        uint64_t mevcutNesil = zamanlayiciIptal.load();
        bekleyenZamanlayici++;
        std::thread([tamYol, pitch, loop, tekli, gecikme, mevcutNesil]() {
            for (int i = 0; i < gecikme * 10; ++i) {
                if (!calisiyor || zamanlayiciIptal.load() != mevcutNesil) {
                    bekleyenZamanlayici--;
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            bekleyenZamanlayici--;
            if (calisiyor && zamanlayiciIptal.load() == mevcutNesil) {
                sesCal(tamYol, pitch, loop, tekli);
            }
        }).detach();
        return true;
    };

    sunucu.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.status = 403;
        res.set_content("403 - Yasakli Erisim", "text/plain");
    });

    sunucu.Get(GIZLI_YOL, [](const httplib::Request&, httplib::Response& res) {
        res.set_content(htmlSayfasiUret(), "text/html; charset=utf-8");
    });

    sunucu.Get(GIZLI_YOL + "/liste", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(sesListesiJson(), "application/json; charset=utf-8");
    });

    sunucu.Get(GIZLI_YOL + "/durum", [](const httplib::Request&, httplib::Response& res) {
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
            ",\"sbSes\":" + std::to_string(sb) +
            ",\"boostDb\":" + std::to_string(db) +
            ",\"aktif\":" + std::to_string(aktifSayi) +
            ",\"bekleyen\":" + std::to_string(bekleyenZamanlayici.load()) + "}";
        res.set_content(json, "application/json; charset=utf-8");
    });

    sunucu.Post(GIZLI_YOL + "/cal", [&oynatmaTetikle](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_param("dosya")) {
            res.status = 400;
            res.set_content("Dosya parametresi eksik", "text/plain");
            return;
        }
        std::string temizAd = guvenliDosyaAdi(req.get_param_value("dosya"));
        fs::path tamYol = fs::u8path(SES_KLASORU) / fs::u8path(temizAd);
        if (oynatmaTetikle(tamYol, req)) {
            res.set_content("OK", "text/plain");
        } else {
            res.status = 404;
            res.set_content("Dosya bulunamadi", "text/plain");
        }
    });

    sunucu.Post(GIZLI_YOL + "/rastgele", [&oynatmaTetikle](const httplib::Request& req, httplib::Response& res) {
        auto dosyalar = sesDosyalariniGetir();
        if (dosyalar.empty()) {
            res.status = 404;
            res.set_content("Klasorde ses yok", "text/plain");
            return;
        }
        static std::mt19937 rng(std::random_device{}());
        std::uniform_int_distribution<size_t> dist(0, dosyalar.size() - 1);
        const fs::path& secilen = dosyalar[dist(rng)];
        oynatmaTetikle(secilen, req);
        res.set_content(secilen.stem().u8string(), "text/plain; charset=utf-8");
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

        std::ofstream cikti(kayitYolu, std::ios::binary);
        if (!cikti) {
            res.status = 500;
            res.set_content("Dosya kaydedilemedi", "text/plain");
            return;
        }
        cikti.write(dosya.content.data(), static_cast<std::streamsize>(dosya.content.size()));
        cikti.close();

        sesCal(kayitYolu, 1.0f, false, false);
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/yeniden-adlandir", [](const httplib::Request& req, httplib::Response& res) {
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

    sunucu.Post(GIZLI_YOL + "/sil", [](const httplib::Request& req, httplib::Response& res) {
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

    // PC Ana Ses & Mute
    sunucu.Post(GIZLI_YOL + "/pc-ses", [](const httplib::Request& req, httplib::Response& res) {
        if (req.has_param("seviye")) {
            try { pcSesAyarla(std::stof(req.get_param_value("seviye"))); } catch (...) {}
        }
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/pc-mute", [](const httplib::Request& req, httplib::Response& res) {
        if (req.has_param("durum")) {
            pcMuteAyarla(req.get_param_value("durum") == "1");
        }
        res.set_content("OK", "text/plain");
    });

    // Soundboard Sesi & Boost (dB)
    sunucu.Post(GIZLI_YOL + "/sb-ses", [](const httplib::Request& req, httplib::Response& res) {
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

    sunucu.Post(GIZLI_YOL + "/boost", [](const httplib::Request& req, httplib::Response& res) {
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

    // Medya Kumandası
    sunucu.Post(GIZLI_YOL + "/medya", [](const httplib::Request& req, httplib::Response& res) {
        if (req.has_param("komut")) {
            std::string k = req.get_param_value("komut");
            if (k == "playpause") medyaTusuGonder(VK_MEDIA_PLAY_PAUSE);
            else if (k == "next") medyaTusuGonder(VK_MEDIA_NEXT_TRACK);
            else if (k == "prev") medyaTusuGonder(VK_MEDIA_PREV_TRACK);
        }
        res.set_content("OK", "text/plain");
    });

    // PC Konuştur (TTS)
    sunucu.Post(GIZLI_YOL + "/tts", [](const httplib::Request& req, httplib::Response& res) {
        int hiz = 0;
        try {
            if (req.has_param("hiz")) hiz = std::stoi(req.get_param_value("hiz"));
        } catch (...) {}
        pcKonustur(req.body, hiz);
        res.set_content("OK", "text/plain");
    });

    // Fade-Out, Sustur ve Zamanlayıcı İptal
    sunucu.Post(GIZLI_YOL + "/fadeout", [](const httplib::Request&, httplib::Response& res) {
        std::lock_guard<std::mutex> lock(sesMutex);
        auto hedefZaman = std::chrono::steady_clock::now() + std::chrono::milliseconds(1550);
        for (auto& s : aktifSesler) {
            ma_sound_set_fade_in_milliseconds(&s->ses, -1.0f, 0.0f, 1500);
            s->fadeBitiyor = true;
            s->bitisZamani = hedefZaman;
        }
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/sustur", [](const httplib::Request&, httplib::Response& res) {
        zamanlayiciIptal++;
        std::lock_guard<std::mutex> lock(sesMutex);
        tumSesleriDurdurKilitli();
        res.set_content("Susturuldu", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/zamanlayici-iptal", [](const httplib::Request&, httplib::Response& res) {
        zamanlayiciIptal++;
        res.set_content("OK", "text/plain");
    });

    sunucu.Post(GIZLI_YOL + "/kapat", [&sunucu](const httplib::Request&, httplib::Response& res) {
        res.set_content("Kapatiliyor", "text/plain");
        std::thread([&sunucu]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            sunucu.stop();
        }).detach();
    });

    sunucu.listen("0.0.0.0", PORT);

    calisiyor = false;
    zamanlayiciIptal++;
    if (temizleyici.joinable()) temizleyici.join();

    {
        std::lock_guard<std::mutex> lock(sesMutex);
        tumSesleriDurdurKilitli();
        ma_engine_uninit(&sesMotoru);
    }
    return 0;
}