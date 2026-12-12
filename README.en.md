🇹🇷 [Türkçe](README.md) | 🇬🇧 **English**

<div align="center">

# 🔊 JSU-VOX

**A browser-based soundboard and announcement panel for Windows PCs on the same network.**

Play audio · Speak via TTS · Send media keys · Trigger on-screen popups — all from a single web interface.

![Platform](https://img.shields.io/badge/platform-Windows%207%2B-0078D6?logo=windows&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen)
![License](https://img.shields.io/badge/license-MIT-green)
[![Version](https://img.shields.io/github/v/release/yagzstudio/jsu-vox?label=version)](https://github.com/yagzstudio/jsu-vox/releases)

[Download](https://github.com/yagzstudio/jsu-vox/releases) · [Features](#-features) · [Versions](#-versions) · [Setup](#-setup) · [Usage](#-usage) · [HTTP API](#-http-api)

</div>

![JSU-Vox v3 interface](docs/screenshot.jpg)

---

## 📥 Download

Compiled exe files are on the [Releases](https://github.com/yagzstudio/jsu-vox/releases) page. Each version is a single file, no installation required.

| Version | File | What does it do? |
| :--- | :--- | :--- |
| **v3.0.0** ⭐ | [`VoxV3.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v3.0.0/VoxV3.exe) | Full version: multi-device + scenes + TTS + popup + volume lock |
| v2.0.0 | [`VoxV2.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v2.0.0/VoxV2.exe) | Multi-device: network discovery, group/IP targeting |
| v1.0.0 | [`Vox.exe`](https://github.com/yagzstudio/jsu-vox/releases/download/v1.0.0/Vox.exe) | Single device: basic soundboard |

> If Windows shows an "unknown publisher" warning on first run, click *More info → Run anyway*. The executables are unsigned; if you have any doubts, compile from source yourself.

---

## 🎯 What is it?

JSU-VOX is a **soundboard** application that runs a small HTTP server on your PC and is managed from a browser. It can work standalone, or automatically communicate with other machines on the LAN to switch into **multi-device** mode: you can play a sound selected on one computer across all computers on the network, in a specific group, or on a single random device.

Typical use cases:

- 🏫 Classroom / workshop / lab announcements (bell, "class is over", notices)
- 🎤 One-click sound effects during presentations and events
- 🎛️ Remote audio control panel for your own network
- 🧪 Test bench while developing small WASAPI / DXGI / HTTP-based tools

> **Note:** The application runs completely on the local network. It does not send data to the internet or use external services.

---

## ✨ Features

### Audio engine
- `mp3` / `wav` / `flac` support — via [miniaudio](https://miniaud.io/), no extra codec installation required
- Multiple simultaneous sounds (overlap), **loop**, **fade-out**
- **Pitch/speed** slider (0.7x – 1.8x presets) and **boost** (dB)
- Volume level, mute all playing sounds, stop individual sounds

### Multi-device (v2+)
- **Automatic device discovery** via UDP broadcast — no need to enter IPs manually
- Target selection: `LOCAL`, `ALL`, `GROUP:<name>`, a single IP, or `ROULETTE` (random victim)
- **MASTER PC / NODE** role: the first one launched on the network becomes the master, others connect to it
- Group assignment and one-click broadcast to groups
- **Copy** sound library to other devices ("Sesleri Kopyala" / Copy Sounds)
- Multi-playback modes: **Normal**, **Wave** (devices sequentially), **Chorus** (simultaneously, with slight randomness)

### Scenes & automation (v3)
- **Scenes**: bind multiple commands to a single button (e.g., *Kaos*, *Sessizlik*, *Ders Bitti*)
- **Timer**: delay the sound with "Ambush duration" (Pusu süresi), cancel with one click
- **Russian Roulette**: randomly selects the target device
- **TTS**: read text aloud on selected computers using Windows SAPI (Turkish if a Turkish voice is installed)
- **Windows popup trigger**: title + message + icon (error/warning/info) + optional sound
- **Volume lock**: locks the volume level/mute state (see the warning below)

### Interface
- Embedded HTML/CSS/JS in a single file — no installation, a browser is enough
- Dark theme, search, favorites, drag-and-drop file upload
- Keyboard shortcuts and live status indicator

---

## 🧩 Versions

| Folder | Version | What does it add? |
| :--- | :--- | :--- |
| [`VoxV1/`](VoxV1/main.cpp) | **Vox Pro** | Single computer: soundboard, audio upload, TTS, media keys, fade-out |
| [`VoxV2/`](VoxV2/main.cpp) | **Vox Pro Multi** | LAN discovery, `ALL` / `GROUP` / IP targeting, master PC–node architecture, audio sync |
| [`VoxV3/`](VoxV3/main.cpp) | **Vox v3 Pro Multi** | Scenes, Russian Roulette, Wave/Chorus modes, timer, popup, volume lock, pitch/boost/loop |

All three use the same two header files (`httplib.h`, `miniaudio.h`); each version is standalone in its own `main.cpp` file. The most up-to-date and full-featured version is **VoxV3**.

---

## 🏗️ Architecture

```mermaid
flowchart LR
    B["Browser<br/>/vox"] -->|"HTTP :5000"| M["MASTER PC<br/>(master)"]
    M -->|"HTTP :5000"| N1["NODE A"]
    M -->|"HTTP :5000"| N2["NODE B"]
    M <-->|"UDP :5001 broadcast"| D["Device discovery"]
    N1 <-->|"UDP :5001 broadcast"| D
```

- **HTTP `5000`** — web interface and command API
- **UDP `5001`** — device discovery and heartbeat (`JSUVOX3|<isMaster>|<port>|<pcName>|<group>`)
- Each node executes the incoming command on its own WASAPI device; the interface only sends requests to the selected target.

Role selection: if a MASTER PC is heard on the network, it becomes a node; otherwise it becomes the master. It can be forced via file or parameter:

```bat
VoxV3.exe --master   :: always master
VoxV3.exe --node     :: always node
```

(`master.txt` / `node.txt` files do the same thing.)

---

## 🚀 Setup

### Requirements

- Windows 7 or later (64-bit recommended)
- [TDM-GCC](https://jmeubank.github.io/tdm-gcc/) or MinGW-w64 (C++17 with `g++`)
- No extra libraries needed: `ws2_32`, `ole32`, `user32`, `winmm` come with Windows

### Building

At the repository root:

```bat
build.bat
```

or manually, in each version's folder:

```bat
g++ main.cpp -o VoxV3.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -mwindows -I.. ^
    -lws2_32 -lole32 -luser32 -lwinmm
```

`-I..` points to `httplib.h` and `miniaudio.h` in the root. The output (`*.exe`) is intentionally excluded from the repository.

### Running

1. Run `VoxV3.exe`.
2. Your address will appear in the console: `http://<IP>:5000/vox`
3. Open it in a browser. After 5 seconds, the console hides itself; the server continues running in the background.
4. Put your audio files in the `sounds/` folder **or** upload them from the *Custom Ses Yükle* (Upload Custom Sound) panel in the interface.

> If Windows Firewall prompts on first run, allow access for **private networks** — otherwise other devices will not be able to see you.

---

## 🎮 Usage

### Adding sounds
- Drop files into the `sounds/` folder next to `VoxV3.exe` (automatically listed), or
- from the interface: **Custom Ses Yükle** → select file → *Yükle ve Anında Çal* (Upload and Play Immediately)

### Target selection

| Target | Meaning |
| :--- | :--- |
| `LOCAL` | Only this computer |
| `ALL` | All devices on the network |
| `GROUP:<name>` | Specific group (e.g. `GROUP:9A`) |
| `192.168.1.45` | A single device |
| `ROULETTE` | A random device |

### Modes
- **Normal** — everyone at the same time, with the same pitch
- **Wave** (Dalga) — devices sequentially, at `dalgaMs` intervals
- **Chorus** (Koro) — simultaneously, with slight random pitch/delay for a "crowd" effect

### Scenes
Bind multiple commands (sound + TTS + popup + volume) to a single button with **+ YENİ** (+ NEW) in the interface. Built-in presets: *Kaos*, *Sessizlik*, *Ders Bitti*.

### TTS & Popup
- **PC Konuştur** (Speak PC): type text, choose speed, click `OKU` (READ) — read aloud using the SAPI voice.
- **Windows Error / Warning Window**: title + message + icon; optionally plays a sound at the same time.

### Volume lock
When `ses-kilidi` (volume lock) is enabled, the app keeps the PC volume at the specified level and preserves the mute state. It was designed to prevent unwanted interference; avoid disruptive uses such as **forcing someone else's volume to stay on**.

---

## 🔌 HTTP API

All endpoints are under `http://<IP>:5000`, prefixed with `/vox`.

| Method | Endpoint | Parameters | Description |
| :--- | :--- | :--- | :--- |
| `GET` | `/vox` | — | Web interface |
| `GET` | `/vox/liste` | — | `sounds/` contents (JSON) |
| `GET` | `/vox/durum` | — | Playing sounds / volume level (JSON) |
| `GET` | `/vox/cihazlar` | — | Discovered devices (JSON) |
| `POST` | `/vox/cal` | `ses`, `hedef`, `pitch`, `loop` | Play sound |
| `POST` | `/vox/rastgele` | `hedef`, `mod` | Play random sound |
| `POST` | `/vox/tts` | `hedef`, `hiz`, `gecikmeMs` + body: text | Read text aloud |
| `POST` | `/vox/popup` | `hedef`, `baslik`, `tip`, `ses` + body: message | Trigger popup window |
| `POST` | `/vox/yukle` | `multipart/form-data` (`dosya`) | Upload sound |
| `POST` | `/vox/sil` | `dosya` | Delete sound |
| `POST` | `/vox/yeniden-adlandir` | `eski`, `yeni` | Rename sound |
| `POST` | `/vox/pc-ses` | `seviye` (0–1), `hedef` | PC volume level |
| `POST` | `/vox/pc-mute` | `durum` (`0`/`1`), `hedef` | PC mute |
| `POST` | `/vox/ses-kilidi` | `aktif`, `seviye`, `mute`, `hedef` | Volume lock |
| `POST` | `/vox/sb-ses` | `seviye` | Soundboard volume |
| `POST` | `/vox/boost` | `db` | Boost |
| `POST` | `/vox/medya` | `komut` (`onceki`/`oynat`/`sonraki`) | Media key |
| `POST` | `/vox/fadeout` | `hedef` | Fade-out |
| `POST` | `/vox/sustur` | `hedef` | Stop playing sounds |
| `POST` | `/vox/zamanlayici-iptal` | — | Cancel pending timers |
| `POST` | `/vox/cihaz-ekle` | `ip` | Manually add device |
| `POST` | `/vox/cihaz-grup` | `ip`, `grup` | Assign group to device |
| `POST` | `/vox/senkronla` | — | Copy sounds to other devices |
| `POST` | `/vox/kapat` | — | Shut down server |

### Examples

```bash
# Play bell on all devices
curl "http://192.168.1.10:5000/vox/cal?ses=zil.mp3&hedef=ALL"

# Read announcement to group 9A
curl -X POST "http://192.168.1.10:5000/vox/tts?hedef=GROUP:9A&hiz=0" --data "Ders bitti, bilgisayarlari kapatabilirsiniz."

# Warning popup + sound on a single device
curl -X POST "http://192.168.1.10:5000/vox/popup?hedef=192.168.1.45&baslik=Uyari&tip=warning&ses=alarm.wav" --data "Sunum 5 dakika sonra basliyor."

# Play a sound on a random device
curl "http://192.168.1.10:5000/vox/rastgele?hedef=ROULETTE"
```

---

## 📁 Folder structure

```text
JSU-Vox/
├─ VoxV1/
│  ├─ main.cpp          # single device version
│  └─ sounds/           # your sounds (excluded from repo)
├─ VoxV2/
│  ├─ main.cpp          # multi-device version
│  └─ sounds/
├─ VoxV3/
│  ├─ main.cpp          # scenes + TTS + popup version
│  └─ sounds/
├─ httplib.h            # cpp-httplib v0.70.0 (MIT)
├─ miniaudio.h          # miniaudio v0.11.26 (public domain)
├─ docs/                # screenshots
└─ build.bat            # builds all versions
```

`group.txt`, `master.txt`, `node.txt`, and `sounds/` contents generated at runtime are not included in version control.

---

## ❓ FAQ

**Devices don't see each other.**
Make sure they are on the same subnet; allow 5000/TCP and 5001/UDP in the firewall. Some Wi-Fi networks have client isolation enabled — in that case, broadcast will not work.

**Port 5000 is in use.**
Change the `PORT` constant in `main.cpp` and recompile. (UDP discovery uses `KESIF_PORT`.)

**Turkish characters are garbled.**
Source files are UTF-8; older consoles may require `chcp 65001`. The web interface and TTS are unaffected.

**Antivirus gives a warning.**
Because it is an unsigned executable that opens a server and uses `SendInput` and `MessageBox`, heuristic scanning may trigger a warning. The source is open — you can compile it yourself.

**Where are my sounds?**
Inside `sounds/` in the exe's working directory. It is created automatically on first run.

---

## ⚠️ Responsible use

This tool can play audio, open windows, and change volume levels on **other computers** on the network. Only use it on devices that you:

- own,
- administer,
- or have explicit permission to use.

Unauthorized use on school/workplace networks may violate both rules and local laws. Features like "Volume lock" and "Russian Roulette" were designed for fun, not to bother others.

---

## 📜 License & acknowledgments

The code is shared under the **MIT** license — see [LICENSE](LICENSE).

Third-party header files used:

- [cpp-httplib](https://github.com/yhirose/cpp-httplib) v0.70.0 — MIT
- [miniaudio](https://github.com/mackron/miniaudio) v0.11.26 — public domain / Unlicense

---

<div align="center">
<sub>JSU-VOX · a small but loud tool for the local network 🔉</sub>
</div>
