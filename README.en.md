<div align="center">

# 🔊 JSU-VOX

**A browser-based soundboard and announcement panel for Windows PCs on the same network.**

Play sounds · Speak via TTS · Send media keys · Push windows to the screen — all from one web UI.

![Platform](https://img.shields.io/badge/platform-Windows%207%2B-0078D6?style=flat-square&logo=windows&logoColor=white)
![C++](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square&logo=cplusplus&logoColor=white)
![Dependencies](https://img.shields.io/badge/dependencies-none-brightgreen?style=flat-square)
![License](https://img.shields.io/badge/license-MIT-green?style=flat-square)
[![Release](https://img.shields.io/github/v/release/yagzstudio/jsu-vox?style=flat-square)](https://github.com/yagzstudio/jsu-vox/releases)

🇹🇷 [Türkçe](README.md) · 🇬🇧 **English**

</div>

![JSU-Vox v3 UI](docs/screenshot.jpg)

---

## 🎯 Overview

JSU-VOX runs a small HTTP server on your own PC and gives you a browser-based **soundboard**. It can also discover other machines on the LAN and switch to **multi-device** mode: play a sound on every computer, on a specific group, or on a random one.

Typical uses: classroom/workshop announcements, one-key sound effects during presentations, and a remote audio control panel for your own network.

> Everything runs on the local network. No data is sent to the internet and no external service is used.

## ✨ Features

### Audio engine
- `mp3` / `wav` / `flac` via [miniaudio](https://miniaud.io/) — no extra codecs needed
- Overlapping sounds, **loop**, **fade-out**
- **Pitch/speed** slider (0.7x – 1.8x presets) and **boost** (dB)
- Volume control, mute, stop individual sounds

### Multi-device (v2+)
- **Automatic device discovery** over UDP broadcast — no manual IPs
- Targets: `LOCAL`, `ALL`, `GROUP:<name>`, a single IP, or `ROULETTE`
- **MASTER / NODE** roles: the first PC on the network becomes master
- Group assignment and one-click broadcast to groups
- **Copy the sound library** to other devices
- Playback modes: **Normal**, **Wave** (devices in sequence), **Choir** (simultaneous with slight randomness)

### Scenes & automation (v3)
- **Scenes**: bind several commands to one key (e.g. *Chaos*, *Silence*, *Class Over*)
- **Timer**: delay a sound, cancel with one key
- **Russian Roulette**: pick a random target
- **TTS**: speak text on selected PCs via Windows SAPI
- **Window popups**: title + message + icon (error/warning/info) + optional sound
- **Volume lock**: hold a volume/mute state

### UI
- Embedded HTML/CSS/JS in a single binary — no install, just a browser
- Dark theme, search, favorites, drag-and-drop upload
- Keyboard shortcuts and live status

## 🧩 Versions

| Folder | Version | What it adds |
| :--- | :--- | :--- |
| [`VoxV1/`](VoxV1/main.cpp) | **Vox Pro** | Single PC: soundboard, uploads, TTS, media keys, fade-out |
| [`VoxV2/`](VoxV2/main.cpp) | **Vox Pro Multi** | LAN discovery, `ALL` / `GROUP` / IP targeting, master–node architecture, sound sync |
| [`VoxV3/`](VoxV3/main.cpp) | **Vox v3 Pro Multi** | Scenes, Russian Roulette, Wave/Choir modes, timer, popup, volume lock, pitch/boost/loop |

All three share the same two headers (`httplib.h`, `miniaudio.h`); each version lives in its own `main.cpp`. **VoxV3** is the latest and most complete.

## 🏗️ Architecture

```mermaid
flowchart LR
    B["Browser<br/>/vox"] -->|"HTTP :5000"| M["MASTER PC"]
    M -->|"HTTP :5000"| N1["NODE A"]
    M -->|"HTTP :5000"| N2["NODE B"]
    M <-->|"UDP :5001 broadcast"| D["Discovery"]
    N1 <-->|"UDP :5001 broadcast"| D
```

- **HTTP `5000`** — web UI and command API
- **UDP `5001`** — discovery and heartbeat: `JSUVOX3|<masterIP>|<port>|<pcName>|<group>`
- Each node applies commands on its own WASAPI device; the UI only forwards requests to the selected target.

Role selection: a node joins an existing master if one is heard, otherwise it becomes master. This can be forced:

```bat
VoxV3.exe --master   :: always master
VoxV3.exe --node     :: always node
```

(`master.txt` / `node.txt` files do the same.)

## 🚀 Installation

### Prebuilt `.exe`

Binaries are on the [Releases](https://github.com/yagzstudio/jsu-vox/releases) page. Each version is a single file.

| Version | File | What it does |
| :--- | :--- | :--- |
| **v3.0.0** ⭐ | `VoxV3.exe` | Multi-device + scenes + TTS + popups + volume lock |
| v2.0.0 | `VoxV2.exe` | Multi-device: discovery, group/IP targeting |
| v1.0.0 | `Vox.exe` | Single PC: basic soundboard |

> If Windows warns about an "unknown publisher", choose *More info → Run anyway*. The binaries are unsigned — build from source if you prefer.

### Build from source

Requirements: Windows 7+ (64-bit recommended), [TDM-GCC](https://jmeubank.github.io/tdm-gcc/) or MinGW-w64 (C++17 `g++`). No extra libraries.

```bat
build.bat
```

Or manually, inside a version folder:

```bat
g++ main.cpp -o VoxV3.exe -std=c++17 -O2 -DUNICODE -D_UNICODE -static -mwindows -I.. ^
    -lws2_32 -lole32 -luser32 -lwinmm
```

`-I..` points to the shared headers at the repo root. Build output (`*.exe`) is deliberately ignored.

### Running

1. Run `VoxV3.exe`.
2. The console prints `http://<IP>:5000/vox`.
3. Open it in a browser. After 5 seconds the console hides itself; the server keeps running.
4. Drop sounds into `sounds/` **or** upload them from the *Custom Sound Upload* panel.

> If Windows Firewall asks, allow **private networks** — otherwise other devices cannot see you.

## 🎮 Usage

### Targets

| Target | Meaning |
| :--- | :--- |
| `LOCAL` | This computer only |
| `ALL` | Every device on the network |
| `GROUP:<name>` | A specific group (e.g. `GROUP:9A`) |
| `192.168.1.45` | A single device |
| `ROULETTE` | A random device |

### Modes
- **Normal** — everyone at once, same pitch
- **Wave** — devices in sequence, `waveMs` apart
- **Choir** — simultaneous with slight random pitch/delay

### Scenes
Use **+ NEW** to bind several commands (sound + TTS + popup + volume) to one key. Built-in: *Chaos*, *Silence*, *Class Over*.

### TTS & popups
- **Make PC speak**: type text, pick a rate, press `READ`.
- **Windows dialog**: title + message + icon, optionally with a sound.

### Volume lock
While enabled, the app holds the system volume at the given level and keeps the mute state. Please avoid abusive uses such as forcing someone else's volume on.

## 🔌 HTTP API

All endpoints live under `http://<IP>:5000` with the `/vox` prefix.

| Method | Endpoint | Parameters | Description |
| :--- | :--- | :--- | :--- |
| `GET` | `/vox` | — | Web UI |
| `GET` | `/vox/liste` | — | Contents of `sounds/` (JSON) |
| `GET` | `/vox/durum` | — | Playing sounds / volume (JSON) |
| `GET` | `/vox/cihazlar` | — | Discovered devices (JSON) |
| `POST` | `/vox/cal` | `ses`, `hedef`, `pitch`, `loop` | Play a sound |
| `POST` | `/vox/rastgele` | `hedef`, `mod` | Play a random sound |
| `POST` | `/vox/tts` | `hedef`, `hiz`, `gecikmeMs` + body: text | Speak text |
| `POST` | `/vox/popup` | `hedef`, `baslik`, `tip`, `ses` + body: message | Show a dialog |
| `POST` | `/vox/yukle` | `multipart/form-data` (`dosya`) | Upload a sound |
| `POST` | `/vox/sil` | `dosya` | Delete a sound |
| `POST` | `/vox/yeniden-adlandir` | `eski`, `yeni` | Rename a sound |
| `POST` | `/vox/pc-ses` | `seviye` (0–1), `hedef` | Set system volume |
| `POST` | `/vox/pc-mute` | `durum` (`0`/`1`), `hedef` | Mute system audio |
| `POST` | `/vox/ses-kilidi` | `aktif`, `seviye`, `mute`, `hedef` | Volume lock |
| `POST` | `/vox/sb-ses` | `seviye` | Soundboard volume |
| `POST` | `/vox/boost` | `db` | Boost |
| `POST` | `/vox/medya` | `komut` (`onceki`/`oynat`/`sonraki`) | Media key |
| `POST` | `/vox/fadeout` | `hedef` | Fade out |
| `POST` | `/vox/sustur` | `hedef` | Stop playing sounds |
| `POST` | `/vox/zamanlayici-iptal` | — | Cancel pending timers |
| `POST` | `/vox/cihaz-ekle` | `ip` | Add a device manually |
| `POST` | `/vox/cihaz-grup` | `ip`, `grup` | Assign a group |
| `POST` | `/vox/senkronla` | — | Copy sounds to other devices |
| `POST` | `/vox/kapat` | — | Shut down the server |

```bash
# Play the bell everywhere
curl "http://192.168.1.10:5000/vox/cal?ses=zil.mp3&hedef=ALL"

# Announce to group 9A
curl -X POST "http://192.168.1.10:5000/vox/tts?hedef=GROUP:9A&hiz=0" --data "Class is over, you can shut down."
```

## 📂 Project layout

```text
JSU-Vox/
├─ VoxV1/main.cpp       # single-PC version
├─ VoxV2/main.cpp       # multi-device version
├─ VoxV3/main.cpp       # scenes + TTS + popups
├─ httplib.h            # cpp-httplib v0.70.0 (MIT)
├─ miniaudio.h          # miniaudio v0.11.26 (public domain)
├─ docs/                # screenshots
└─ build.bat            # builds every version
```

Runtime files (`group.txt`, `master.txt`, `node.txt`, `sounds/`) are not tracked.

## ❓ FAQ

**Devices don't see each other.** Make sure they are on the same subnet and allow 5000/TCP and 5001/UDP in the firewall. Some Wi-Fi networks enable client isolation, which blocks broadcast.

**Port 5000 is busy.** Change `PORT` in `main.cpp` and rebuild (discovery uses `KESIF_PORT`).

**Turkish characters look garbled.** Sources are UTF-8; older consoles may need `chcp 65001`. The UI and TTS are unaffected.

**Antivirus complains.** The unsigned binary opens a server and uses `SendInput`/`MessageBox`, which can trigger heuristics. The source is open — build it yourself.

## ⚠️ Responsible use

This tool can play audio, open dialogs and change volume on **other computers** on the network. Use it only on machines you own, administer, or have explicit permission for. Features like the volume lock and Russian Roulette are meant for fun, not for disturbing others.

## 📜 License

MIT — see [LICENSE](LICENSE). Bundled headers: [cpp-httplib](https://github.com/yhirose/cpp-httplib) (MIT), [miniaudio](https://github.com/mackron/miniaudio) (public domain).
