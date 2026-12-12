🇹🇷 **Türkçe** | 🇬🇧 [English](README.en.md)

<div align="center">

# 🔊 JSU-VOX

**Aynı ağdaki Windows bilgisayarlar için tarayıcı tabanlı soundboard ve anons paneli.**

Ses çal · TTS ile konuştur · Medya tuşlarını gönder · Ekrana pencere bastır — hepsi tek bir web arayüzünden.

![Platform](https://img.shields.io/badge/platform-Windows%207%2B-0078D6?logo=windows&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![Bağımlılık](https://img.shields.io/badge/bağımlılık-yok-brightgreen)
![Lisans](https://img.shields.io/badge/lisans-MIT-green)
[![Sürüm](https://img.shields.io/github/v/release/yagzstudio/jsu-vox?label=s%C3%BCr%C3%BCm)](https://github.com/yagzstudio/jsu-vox/releases)

[İndir](https://github.com/yagzstudio/jsu-vox/releases) · [Özellikler](#-özellikler) · [Sürümler](#-sürümler) · [Kurulum](#-kurulum) · [Kullanım](#-kullanım) · [HTTP API](#-http-api)

</div>

![JSU-Vox v3 arayüzü](docs/screenshot.jpg)

---

## 📥 İndir

Derlenmiş exe dosyaları [Releases](https://github.com/yagzstudio/jsu-vox/releases) sayfasında. Her sürüm tek dosya, kurulum gerektirmez.

| Sürüm | Dosya | Ne yapar? |
| :--- | :--- | :--- |
| **v3.0.0** ⭐ | [`VoxV3.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v3.0.0/VoxV3.exe) | Tam sürüm: çoklu cihaz + sahne + TTS + popup + ses kilidi |
| v2.0.0 | [`VoxV2.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v2.0.0/VoxV2.exe) | Çoklu cihaz: ağ keşfi, grup/IP hedefleme |
| v1.0.0 | [`Vox.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v1.0.0/Vox.exe) | Tek cihaz: temel soundboard |

> Windows ilk çalıştırmada "bilinmeyen yayıncı" uyarısı verirse *Ek bilgi → Yine de çalıştır* deyin. Exe'ler imzasızdır; şüpheniz varsa kaynaktan kendiniz derleyin.

---

## 🎯 Nedir?

JSU-VOX, kendi bilgisayarında küçük bir HTTP sunucusu çalıştıran ve tarayıcıdan yönetilen bir **soundboard** uygulamasıdır. Tek başına çalışabildiği gibi, LAN üzerindeki diğer makinelerle otomatik haberleşerek **çoklu cihaz** moduna geçebilir: bir bilgisayardan seçtiğin sesi ağdaki tüm bilgisayarlarda, belirli bir grupta veya rastgele tek bir cihazda çaldırabilirsin.

Tipik kullanım alanları:

- 🏫 Sınıf / atölye / laboratuvar anonsları (zil, "ders bitti", duyuru)
- 🎤 Sunum ve etkinliklerde tek tuşla ses efektİ
- 🎛️ Kendi networkün için uzaktan ses kontrol paneli
- 🧪 WASAPI / DXGI / HTTP tabanlı küçük araçlar geliştirirken test tezgahı

> **Not:** Uygulama tamamen yerel ağda çalışır. İnternete veri göndermez, harici servis kullanmaz.

---

## ✨ Özellikler

### Ses motoru
- `mp3` / `wav` / `flac` desteği — [miniaudio](https://miniaud.io/) üzerinden, ek codec kurulumu gerekmez
- Aynı anda birden fazla ses (overlap), **loop**, **fade-out**
- **Pitch/hız** kaydırıcısı (0.7x – 1.8x hazır tuşlar) ve **boost** (dB)
- Ses seviyesi, çalanları susturma, tek tek durdurma

### Çoklu cihaz (v2+)
- UDP broadcast ile **otomatik cihaz keşfi** — IP elle girmek zorunda değilsin
- Hedef seçimi: `LOCAL`, `ALL`, `GROUP:<ad>`, tek bir IP veya `ROULETTE` (rastgele kurban)
- **ANA PC / NODE** rolü: ağda ilk açılan ana olur, diğerleri ona bağlanır
- Grup atama ve gruplara tek tuşla yayın
- Ses kütüphanesini diğer cihazlara **kopyalama** ("Sesleri Kopyala")
- Çoklu oynatma modları: **Normal**, **Dalga** (cihazlar sırayla), **Koro** (aynı anda, hafif rastgelelikle)

### Sahne & otomasyon (v3)
- **Sahneler**: birden fazla komutu tek tuşa bağla (ör. *Kaos*, *Sessizlik*, *Ders Bitti*)
- **Zamanlayıcı**: "Pusu süresi" ile sesi geciktir, tek tuşla iptal et
- **Rus Ruleti**: hedef cihazı rastgele seçer
- **TTS**: Windows SAPI ile seçili bilgisayarlara metin okut (Türkçe ses varsa Türkçe)
- **Windows pencere bastırma**: başlık + mesaj + ikon (hata/uyarı/bilgi) + isteğe bağlı ses
- **Ses kilidi**: seviyeyi/mute durumunu sabitler (aşağıdaki uyarıya bak)

### Arayüz
- Tek dosyada gömülü HTML/CSS/JS — kurulum yok, tarayıcı yeter
- Koyu tema, arama, favoriler, sürükle-bırak dosya yükleme
- Klavye kısayolları ve anlık durum göstergesi

---

## 🧩 Sürümler

| Klasör | Sürüm | Ne ekler? |
| :--- | :--- | :--- |
| [`VoxV1/`](VoxV1/main.cpp) | **Vox Pro** | Tek bilgisayar: soundboard, ses yükleme, TTS, medya tuşları, fade-out |
| [`VoxV2/`](VoxV2/main.cpp) | **Vox Pro Multi** | LAN keşfi, `ALL` / `GROUP` / IP hedefleme, ana PC–node mimarisi, ses senkronu |
| [`VoxV3/`](VoxV3/main.cpp) | **Vox v3 Pro Multi** | Sahneler, Rus Ruleti, Dalga/Koro modları, zamanlayıcı, popup, ses kilidi, pitch/boost/loop |

Üçü de aynı iki başlık dosyasını (`httplib.h`, `miniaudio.h`) kullanır; her sürüm kendi `main.cpp` dosyasında bağımsızdır. En güncel ve tam özellikli olan **VoxV3**'tür.

---

## 🏗️ Mimari

```mermaid
flowchart LR
    B["Tarayıcı<br/>/vox"] -->|"HTTP :5000"| M["ANA PC<br/>(master)"]
    M -->|"HTTP :5000"| N1["NODE A"]
    M -->|"HTTP :5000"| N2["NODE B"]
    M <-->|"UDP :5001 broadcast"| D["Cihaz keşfi"]
    N1 <-->|"UDP :5001 broadcast"| D
```

- **HTTP `5000`** — web arayüzü ve komut API'si
- **UDP `5001`** — cihaz keşfi ve heartbeat (`JSUVOX3|<anaMi>|<port>|<pcAdi>|<grup>`)
- Her düğüm, gelen komutu kendi WASAPI aygıtında uygular; arayüz yalnızca seçilen hedefe istek yollar.

Rol seçimi: ağda duyulan bir ANA PC varsa düğüm olur, yoksa ana olur. Dosya veya parametreyle zorlanabilir:

```bat
VoxV3.exe --master   :: her zaman ana
VoxV3.exe --node     :: her zaman düğüm
```

(`master.txt` / `node.txt` dosyaları da aynı işi yapar.)

---

## 🚀 Kurulum

### Gereksinimler

- Windows 7 veya üzeri (64-bit önerilir)
- [TDM-GCC](https://jmeubank.github.io/tdm-gcc/) veya MinGW-w64 (`g++` ile C++17)
- Ek kütüphane gerekmez: `ws2_32`, `ole32`, `user32`, `winmm` Windows ile gelir

### Derleme

Depo kökünde:

```bat
build.bat
```

veya elle, her sürümün klasöründe:

```bat
g++ main.cpp -o VoxV3.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -mwindows -I.. ^
    -lws2_32 -lole32 -luser32 -lwinmm
```

`-I..` kökteki `httplib.h` ve `miniaudio.h` dosyalarını gösterir. Çıktı (`*.exe`) bilerek depoya eklenmez.

### Çalıştırma

1. `VoxV3.exe` dosyasını çalıştır.
2. Konsolda adresin yazar: `http://<IP>:5000/vox`
3. Tarayıcıda aç. 5 saniye sonra konsol kendini gizler; sunucu arka planda çalışmaya devam eder.
4. Seslerini `sounds/` klasörüne at **veya** arayüzdeki *Custom Ses Yükle* panelinden yükle.

> Windows Güvenlik Duvarı ilk çalıştırmada sorarsa, **özel ağ** için izin ver — aksi halde diğer cihazlar seni göremez.

---

## 🎮 Kullanım

### Ses ekleme
- `VoxV3.exe`'nin yanındaki `sounds/` klasörüne dosya bırak (otomatik listelenir), veya
- arayüzden **Custom Ses Yükle** → dosyayı seç → *Yükle ve Anında Çal*

### Hedef seçimi

| Hedef | Anlamı |
| :--- | :--- |
| `LOCAL` | Sadece bu bilgisayar |
| `ALL` | Ağdaki tüm cihazlar |
| `GROUP:<ad>` | Belirli grup (ör. `GROUP:9A`) |
| `192.168.1.45` | Tek bir cihaz |
| `ROULETTE` | Rastgele bir cihaz |

### Modlar
- **Normal** — herkes aynı anda, aynı pitch ile
- **Dalga** — cihazlar sırayla, `dalgaMs` aralıklarla
- **Koro** — aynı anda, hafif rastgele pitch/gecikme ile "kalabalık" hissi

### Sahneler
Arayüzdeki **+ YENİ** ile birkaç komutu (ses + TTS + popup + volume) tek tuşa bağla. Hazır gelenler: *Kaos*, *Sessizlik*, *Ders Bitti*.

### TTS & Popup
- **PC Konuştur**: metni yaz, hızı seç, `OKU` — SAPI sesiyle okunur.
- **Windows Hata / Uyarı Penceresi**: başlık + mesaj + ikon; istenirse aynı anda ses çalar.

### Ses kilidi
`ses-kilidi` açıkken uygulama PC ses seviyesini verilen değerde tutar, mute durumunu korur. İstenmeyen müdahaleleri engellemek için tasarlandı; **karşı tarafın sesini zorla açık tutmak** gibi rahatsız edici kullanımlardan kaçın.

---

## 🔌 HTTP API

Tüm uçlar `http://<IP>:5000` altında, ön ek `/vox`.

| Metot | Uç | Parametreler | Açıklama |
| :--- | :--- | :--- | :--- |
| `GET` | `/vox` | — | Web arayüzü |
| `GET` | `/vox/liste` | — | `sounds/` içeriği (JSON) |
| `GET` | `/vox/durum` | — | Çalan sesler / ses seviyesi (JSON) |
| `GET` | `/vox/cihazlar` | — | Keşfedilen cihazlar (JSON) |
| `POST` | `/vox/cal` | `ses`, `hedef`, `pitch`, `loop` | Ses çal |
| `POST` | `/vox/rastgele` | `hedef`, `mod` | Rastgele ses çal |
| `POST` | `/vox/tts` | `hedef`, `hiz`, `gecikmeMs` + gövde: metin | Metni okut |
| `POST` | `/vox/popup` | `hedef`, `baslik`, `tip`, `ses` + gövde: mesaj | Pencere bastır |
| `POST` | `/vox/yukle` | `multipart/form-data` (`dosya`) | Ses yükle |
| `POST` | `/vox/sil` | `dosya` | Ses sil |
| `POST` | `/vox/yeniden-adlandir` | `eski`, `yeni` | Ses adını değiştir |
| `POST` | `/vox/pc-ses` | `seviye` (0–1), `hedef` | PC ses seviyesi |
| `POST` | `/vox/pc-mute` | `durum` (`0`/`1`), `hedef` | PC mute |
| `POST` | `/vox/ses-kilidi` | `aktif`, `seviye`, `mute`, `hedef` | Ses kilidi |
| `POST` | `/vox/sb-ses` | `seviye` | Soundboard seviyesi |
| `POST` | `/vox/boost` | `db` | Boost |
| `POST` | `/vox/medya` | `komut` (`onceki`/`oynat`/`sonraki`) | Medya tuşu |
| `POST` | `/vox/fadeout` | `hedef` | Fade-out |
| `POST` | `/vox/sustur` | `hedef` | Çalanları durdur |
| `POST` | `/vox/zamanlayici-iptal` | — | Bekleyen zamanlayıcıları iptal et |
| `POST` | `/vox/cihaz-ekle` | `ip` | Elle cihaz ekle |
| `POST` | `/vox/cihaz-grup` | `ip`, `grup` | Cihaza grup ata |
| `POST` | `/vox/senkronla` | — | Sesleri diğer cihazlara kopyala |
| `POST` | `/vox/kapat` | — | Sunucuyu kapat |

### Örnekler

```bash
# Tüm cihazlarda zil çal
curl "http://192.168.1.10:5000/vox/cal?ses=zil.mp3&hedef=ALL"

# 9A grubuna anons oku
curl -X POST "http://192.168.1.10:5000/vox/tts?hedef=GROUP:9A&hiz=0" --data "Ders bitti, bilgisayarlari kapatabilirsiniz."

# Tek cihazda uyarı penceresi + ses
curl -X POST "http://192.168.1.10:5000/vox/popup?hedef=192.168.1.45&baslik=Uyari&tip=warning&ses=alarm.wav" --data "Sunum 5 dakika sonra basliyor."

# Rastgele bir cihazda ses çal
curl "http://192.168.1.10:5000/vox/rastgele?hedef=ROULETTE"
```

---

## 📁 Klasör yapısı

```text
JSU-Vox/
├─ VoxV1/
│  ├─ main.cpp          # tek cihaz sürümü
│  └─ sounds/           # seslerin (depoya girmez)
├─ VoxV2/
│  ├─ main.cpp          # çoklu cihaz sürümü
│  └─ sounds/
├─ VoxV3/
│  ├─ main.cpp          # sahne + TTS + popup sürümü
│  └─ sounds/
├─ httplib.h            # cpp-httplib v0.70.0 (MIT)
├─ miniaudio.h          # miniaudio v0.11.26 (public domain)
├─ docs/                # ekran görüntüleri
└─ build.bat            # hepsini derler
```

Çalışma zamanında oluşan `group.txt`, `master.txt`, `node.txt` ve `sounds/` içeriği sürüm kontrolüne dahil edilmez.

---

## ❓ SSS

**Cihazlar birbirini görmüyor.**
Aynı alt ağda olduklarından emin ol; güvenlik duvarında 5000/TCP ve 5001/UDP'ye izin ver. Bazı Wi-Fi ağları client isolation açıktır — bu durumda broadcast çalışmaz.

**Port 5000 dolu.**
`main.cpp` içindeki `PORT` sabitini değiştirip yeniden derle. (UDP keşfi `KESIF_PORT` kullanır.)

**Türkçe karakterler bozuk.**
Kaynak dosyalar UTF-8'dir; eski konsollarda `chcp 65001` gerekebilir. Arayüz ve TTS etkilenmez.

**Antivirüs uyarı veriyor.**
Sunucu açan, `SendInput` ve `MessageBox` kullanan imzasız bir exe olduğu için sezgisel tarama uyarabilir. Kaynak açık — kendin derleyebilirsin.

**Seslerim nerede?**
Exe'nin çalışma klasöründeki `sounds/` içinde. İlk çalıştırmada otomatik oluşturulur.

---

## ⚠️ Sorumlu kullanım

Bu araç, ağdaki **başka bilgisayarlarda** ses çalar, pencere açar ve ses seviyesini değiştirebilir. Yalnızca:

- sahibi olduğun,
- yöneticisi olduğun,
- veya açıkça izin verilen

cihazlarda kullan. Okul/işyeri ağlarında izinsiz kullanım hem kurallara hem de yerel mevzuata aykırı olabilir. "Ses kilidi" ve "Rus Ruleti" gibi özellikler eğlence için tasarlandı; başkalarını rahatsız etmek için değil.

---

## 📜 Lisans & teşekkür

Kod **MIT** lisansı ile paylaşılmıştır — bkz. [LICENSE](LICENSE).

Kullanılan üçüncü parti başlık dosyaları:

- [cpp-httplib](https://github.com/yhirose/cpp-httplib) v0.70.0 — MIT
- [miniaudio](https://github.com/mackron/miniaudio) v0.11.26 — public domain / Unlicense

---

<div align="center">
<sub>JSU-VOX · yerel ağ için küçük ama gürültülü bir araç 🔉</sub>
</div>
