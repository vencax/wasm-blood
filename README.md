# NotBlood-WASM: Blood (1997) in the Browser

A client-side WebAssembly port of Monolith Productions' legendary 1997 FPS **Blood**, bringing Caleb's dark, occult vengeance directly to modern web browsers with zero installation.

This project ports **[NotBlood](https://github.com/clipmove/NotBlood)** (an enhanced fork of NBlood by clipmove) to WebAssembly via Emscripten, leveraging SDL3 over HTML5 Canvas/WebGL, the Web Audio API for atmospheric sound and music, IndexedDB for persistent local storage, and WebSockets for browser-based Bloodbath multiplayer.

---

## Table of Contents

- [Overview](#overview)
- [Background & Upstream Engine (NotBlood)](#background--upstream-engine-notblood)
- [Architecture & Technology Stack](#architecture--technology-stack)
  - [Core Engine](#core-engine)
  - [Build System & Toolchain](#build-system--toolchain)
  - [Video & Rendering](#video--rendering)
  - [Audio Subsystem](#audio-subsystem)
  - [Main Loop Execution Model](#main-loop-execution-model)
  - [Filesystem & Storage](#filesystem--storage)
- [Game Asset Strategy & Legal Compliance](#game-asset-strategy--legal-compliance)
  - [Bundled Shareware (Episode 1)](#bundled-shareware-episode-1)
  - [Client-Side Retail Asset Loader](#client-side-retail-asset-loader)
- [Web Frontend, Controls & UX](#web-frontend-controls--ux)
- [Multiplayer (Bloodbath)](#multiplayer-bloodbath)
  - [Architecture & Transport Protocol](#architecture--transport-protocol)
  - [Relay Protocol](#relay-protocol)
  - [Lobby Workflow & Features](#lobby-workflow--features)
- [Quick Start: Building & Running](#quick-start-building--running)
- [Deploying Behind a Reverse Proxy](#deploying-behind-a-reverse-proxy)
  - [Backend Server Setup](#backend-server-setup)
  - [Nginx](#nginx)
  - [Important Deployment Notes](#important-deployment-notes)
- [Technical Challenges & Implemented Solutions](#technical-challenges--implemented-solutions)
- [References & Prior Art](#references--prior-art)

---

## Overview

_Blood_ (1997), built on Ken Silverman's Build Engine, is renowned for its intense combat, detailed voxel and sprite art, intricate level mechanics, and macabre atmosphere. While ports like [EDuke32-WASM](https://github.com/DigitalCyberSoft/eduke32-wasm) have successfully brought _Duke Nukem 3D_ to browser environments, _Blood_ has historically relied either on DOSBox web emulation or native desktop source ports.

**NotBlood-WASM** provides a true native source port running compiled C/C++ code inside WebAssembly at 60+ FPS, offering crisp rendering, low input latency, responsive mouse look, and seamless asset persistence without needing full DOS machine emulation.

---

## Background & Upstream Engine (NotBlood)

Unlike _Duke Nukem 3D_ whose source code was released early on, _Blood_'s original source code was never officially released by Monolith / Atari. The community reconstructed the engine through [NBlood](https://github.com/nukeykt/NBlood) (by Alexander Makarov / NukeyKT), a byte-accurate reverse engineering of the DOS executable built atop the EDuke32 Build engine framework.

This project specifically targets **[NotBlood](https://github.com/clipmove/NotBlood)** as its upstream base. NotBlood builds upon NBlood while introducing essential modern quality-of-life improvements, gameplay refinements, and fixes:

- **Autosaving**: Automatic saves at level start and when collecting keycards (ideal for browser sessions where tab closures may occur).
- **Positional Audio**: Room-over-room positional audio calculations for enhanced immersion.
- **Weapon & Movement QoL**: Auto-switching from TNT/spray cans when entering water, weapon selection bar, auto-crouch options, and BloodGDX-style difficulty settings.
- **Physics & Collision Fixes**: Raymarching collision testing for player projectiles, fixes for missiles colliding with water edges, and corrected sector dragging for debris/casings.
- **Mod & Demo Support**: Retains full compatibility with NBlood user maps and DOS-compatible demo recording.

Because NotBlood inherits the EDuke32/NBlood build architecture (`GNUmakefile` / `Common.mak`), the WebAssembly compilation patterns established by [DigitalCyberSoft/eduke32-wasm](https://github.com/DigitalCyberSoft/eduke32-wasm) informed the Emscripten build integration used in this port.

---

## Architecture & Technology Stack

```mermaid
graph TD
    subgraph Browser ["Web Browser Environment"]
        subgraph WebLayer ["Web Frontend & Controls (index.html / shell.html)"]
            HTML5["HTML5 Canvas + Slide-Out Control Panel (F10)"]
            InputHandler["Keyboard, Pointer Lock & Gamepad API"]
            AssetPicker["Asset Manager (Drag & Drop / Folder / ZIP / Server Sync)"]
            NetBridge["WebSocket Bridge (window.NotBloodNet)"]
        end

        subgraph EmscriptenBridge ["Emscripten Platform Layer"]
            SDL3_Video["SDL3 Video -> Canvas / WebGL Surface"]
            SDL3_Audio["SDL3 AudioStream -> Web Audio API"]
            MainLoop["emscripten_set_main_loop() -> requestAnimationFrame"]
            VFS["Emscripten Virtual Filesystem (MEMFS)"]
            IDBFS["IndexedDB (IDBFS at /home/web_user/.config/notblood)"]
        end

        subgraph CoreWasm ["WebAssembly Engine Core"]
            NotBloodCore["NotBlood C/C++ Engine (clipmove/NotBlood)"]
            BuildEngine["Build Engine Software Renderer (USE_OPENGL=0)"]
            GameLogic["Blood Game Logic (Caleb, Enemies, Traps, QoL)"]
            ResourceLoader["RFF / ART / MAP / OGG / MIDI Loaders"]
            WasmNet["WebSocket ENet-Shim Netcode (network.cpp)"]
        end
    end

    Relay["HTTP + WebSocket Relay Server (tools/ws_relay.py)"]

    HTML5 <--> SDL3_Video
    InputHandler --> NotBloodCore
    AssetPicker --> VFS
    VFS <--> IDBFS
    SDL3_Audio <--> NotBloodCore
    MainLoop <--> NotBloodCore
    NetBridge <--> WasmNet
    NetBridge <--> Relay
    NotBloodCore --> BuildEngine
    NotBloodCore --> GameLogic
    NotBloodCore --> ResourceLoader
    NotBloodCore --> WasmNet
```

### Core Engine

- **Upstream Repository**: [clipmove/NotBlood](https://github.com/clipmove/NotBlood)
- **Language**: C / C++
- **Dependencies**: SDL3 (`-sUSE_SDL=3`), Dear ImGui (`imgui_impl_sdl3`), Ogg/Vorbis (`HAVE_VORBIS=1`), Zlib, `libsmackerdec`, `hmpplay`, and `libxmplite`. Native `enet` is excluded on Emscripten and replaced by an in-tree WebSocket ENet-compatible shim in `source/blood/src/network.cpp`.

### Build System & Toolchain

- **Compiler**: [Emscripten](https://emscripten.org/) (`emcc` / `em++`) targeting WebAssembly (`wasm32`) via `GNUmakefile` and `Common.mak` (`PLATFORM=EMSCRIPTEN`).
- **Key Build & Linker Flags**:
  - `-sUSE_SDL=3` for windowing, video surface presentation, input events, and audio streaming.
  - `-sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=256MB -sSTACK_SIZE=16MB` for heap growth and deep Build engine call stacks.
  - `-sMIN_WEBGL_VERSION=1 -sMAX_WEBGL_VERSION=2` and `-lidbfs.js` for WebGL canvas backing and IndexedDB persistence.
  - `NOASM=1`, `USE_OPENGL=0`, `NETCODE=1`, `HAVE_VORBIS=1`, `HAVE_FLAC=0`, `LTO=0`.
  - **Multi-file output** (default): `--preload-file build/shareware@/` producing `notblood.js`, `notblood.wasm`, and `notblood.data`.
  - **Single-file output** (`EM_SINGLE_FILE=1`): `-sSINGLE_FILE=1 --embed-file build/shareware@/ --shell-file platform/emscripten/shell.html` producing a self-contained `notblood.html`.

### Video & Rendering

- **Backend**: Classic Build software renderer (`USE_OPENGL=0`) outputting to an SDL3 window surface (`SDL_GetWindowSurface`) presented on an HTML5 `<canvas>` element with crisp pixel scaling (`image-rendering: pixelated`).
- **Aspect Ratio**: Defaults to full-viewport **Fill** mode (`aspect-fill`) with a one-click toggle to classic **4:3** pillarboxed display (`aspect-4-3`) in the slide-out Game panel.

### Audio Subsystem

- **Sound Effects & Mixing**: Driven by MultiVoc through SDL3's `SDL_AudioStream` callback (`source/audiolib/src/driver_sdl.cpp` via `SDL_PutAudioStreamData`), feeding directly into the browser's Web Audio `AudioContext`.
- **Music**:
  - CD audio ambient soundtrack (`blood02.ogg`–`blood09.ogg` by Daniel Bernstein and Guy Whitmore) streamed via Ogg/Vorbis (`HAVE_VORBIS=1`).
  - Built-in MIDI playback fallback when CD audio tracks are not present.

### Main Loop Execution Model

- The engine runs as a non-blocking frame-stepped callback registered via `emscripten_set_main_loop(blood_main_frame, 0, 1)` in `source/blood/src/blood.cpp`, synchronized with the browser's `requestAnimationFrame()` without requiring `ASYNCIFY`.
- Menu loops, multiplayer lobby waiting states, and campaign/asset soft restarts (`_wasm_soft_restart`) all execute cooperatively within the frame tick so the browser tab remains responsive.

### Filesystem & Storage

- **In-Memory (`MEMFS`)**: Preloaded or embedded Shareware Episode 1 files are mounted at `/` at startup for fast synchronous POSIX file I/O.
- **Persistent Storage (`IDBFS`)**: Mounted at `/home/web_user/.config/notblood` during `Module.preRun` (initial pull via `FS.syncfs(true)`). Savegames (`*.SAV`), NotBlood's automatic saves, user configuration (`NOTBLOOD.CFG` / `BLOOD.CFG`), and ingested retail game files are flushed back to IndexedDB via debounced asynchronous `FS.syncfs(false)` calls (`syncIDBFS`).

---

## Game Asset Strategy & Legal Compliance

To ensure compliance with intellectual property laws while allowing immediate browser play, NotBlood-WASM uses a **dual-asset delivery model**:

### Bundled Shareware (Episode 1)

- During compilation, `tools/fetch_shareware.py` automatically downloads Blood Shareware v1.11, unpacks `SHARE.SHR` using the bundled PKWARE DCL unpacker (`tools/blast_unpack`), and prepares `BLOOD.INI`, `BLOOD.RFF`, `GUI.RFF`, `SOUNDS.RFF`, `SURFACE.DAT`, `TABLES.DAT`, `TILES000.ART`, `VOXEL.DAT`, and `notblood.pk3` into `build/shareware`.
- Players can start Episode 1 immediately in the browser without downloading or configuring external files.

### Client-Side Retail Asset Loader

- Players who own the full game (_One Unit: Whole Blood_, GOG, or Steam releases) can unlock Episodes 2–6, _Plasma Pak_, _Cryptic Passage_, and CD audio tracks via the **Assets** tab in the slide-out control panel (`F10`).
- **Ingestion Methods**: Drag-and-drop zone, individual file picker, full directory picker (`webkitdirectory`), and client-side `.zip` extraction.
- **Local-Only Persistence**: User-selected files are written directly into the browser's local `IDBFS` (IndexedDB) and are **never uploaded to any server**.
- **Asset Audit & Campaign Switching**: A live **Asset Audit Checklist** verifies base RFFs, `TILES000.ART`–`TILES017.ART`, expansion files (`CRYPTIC.INI`, `CP01`–`CP09.MAP`), and CD audio (`blood02.ogg`–`blood09.ogg`). Once loaded, players can switch between **Standard Blood** (`BLOOD.INI`) and **Cryptic Passage** (`CRYPTIC.INI`) and pick unlocked episodes directly from the **Game** tab (`_wasm_select_campaign`, `_wasm_select_episode`, `_wasm_soft_restart`).
- **Optional Private/LAN Server Sync**: When `tools/ws_relay.py` serves a populated `retail/` directory (via `/api/retail-assets` and `/retail/*`), the **Assets** tab offers a **Sync from Server** option for private LAN setups.

---

## Web Frontend, Controls & UX

The web shell (`index.html` for multi-file builds; `platform/emscripten/shell.html` for single-file bundles) keeps the game viewport clean while exposing all controls on demand:

- **Minimalist Shell & Slide-Out Control Panel**: Full-viewport HTML5 `<canvas>` with a compact corner gear button (`F10`) that opens a three-tab slide-out panel (**Game**, **Bloodbath (MP)**, **Assets**), plus a minimalist bottom progress bar during initial WASM/asset loading and toast notifications for IndexedDB saves.
- **Display & Performance**: One-click **Fullscreen** toggle (HTML5 Fullscreen API), **Aspect Ratio** toggle (**Fill** default / **4:3**), and a real-time **FPS & frame-time HUD**.
- **Mouse & Keyboard**: Full **Pointer Lock API** integration (clicking the canvas locks the cursor for 360° mouse-look and unlocks web audio; `Escape` releases lock and opens the in-game menu), with configurable keybindings persisted in `IDBFS`.
- **PC Gamepad API Support**: Plug-and-play support for Xbox, PlayStation (DualShock/DualSense), and standard PC controllers via the W3C Gamepad API bridged to the engine (`_wasm_gamepad_update` and `wasm_js_gamepad_rumble`). Includes **Radial Weapon Wheel** (hold `Y` / `Triangle`), **Target Aim Assist**, **Dual-Rumble Haptics** (`vibrationActuator`), and **Left Analog Stick** menu navigation.

---

## Multiplayer (Bloodbath)

NotBlood-WASM includes full browser-based **Bloodbath** multiplayer supporting up to **16 players** (`kMaxPlayers = 16`) over standard WebSockets (`ws://` / `wss://`), eliminating the need for UDP port forwarding or NAT traversal.

### Architecture & Transport Protocol

1. **WASM Engine Netcode (`source/blood/src/network.cpp`)**:
   - On Emscripten, native UDP/ENet is replaced by an ENet-compatible shim that bridges directly to JavaScript via `EM_JS` outbound functions (`wasm_js_net_host`, `wasm_js_net_join`, `wasm_js_net_send`, `wasm_js_net_lock_room`, `wasm_js_net_disconnect`, `wasm_js_net_status`) and `EMSCRIPTEN_KEEPALIVE` inbound hooks (`_wasm_net_host`, `_wasm_net_join`, `_wasm_net_start_now`, `_wasm_net_disconnect`, `_wasm_net_on_event`, `_wasm_net_on_packet`).
   - Incoming events and packets are queued in an internal ring buffer (`gWasmEventFifo`) drained on each engine frame tick (`netUpdate()`).
   - Preserves NotBlood's deterministic lockstep input FIFO (`gFifoInput`) and periodic sync checksum validation (`netCheckSync`).
2. **Browser WebSocket Bridge (`window.NotBloodNet` in `index.html` / `shell.html`)**:
   - Opens a binary (`arraybuffer`) WebSocket connection to the relay server, automatically selecting `wss://<host>/ws` on HTTPS pages or `ws://<host>/ws` on HTTP pages (with a manual Relay URL override field in the UI).
   - Routes JSON text frames to lobby state management and binary frames directly into WASM heap memory via `_wasm_net_on_packet`.
3. **All-in-One Relay Server (`tools/ws_relay.py`)**:
   - Dependency-free Python 3 `asyncio` server implementing RFC 6455 WebSockets alongside static HTTP serving on the same port.
   - Multiplexes isolated named rooms in memory, assigning peer ID `0` to the room host and peer IDs `1..15` to joining clients.

### Relay Protocol

- **JSON Control Frames (Text Opcode `0x1`)**:
  - Client -> Relay: `list_rooms`, `host` (`room`, `maxPlayers`, `playerName`), `join` (`room`, `playerName`), `lock_room`, `leave`.
  - Relay -> Client: `room_list`, `hosted`, `joined`, `peer_connect`, `peer_disconnect`, `host_disconnect`, `left`, `error`.
- **Gameplay Data Frames (Binary Opcode `0x2`)**:
  - Encoded with a 2-byte routing header: `[peer_id (1 byte), channel_id (1 byte), payload...]`.
  - **Host -> Client**: `peer_id` selects a specific peer (`1..15`) or broadcasts to all peers (`0` / `0xFF`).
  - **Client -> Host**: Routed to peer `0` with the sender's `peer_id` stamped in byte `0`. Peer-to-peer service packets (`BLOOD_ENET_SERVICE` / `BLOOD_SERVICE_SENDTOID`) are forwarded by the host to the target peer over `BLOOD_ENET_GAME`.

### Lobby Workflow & Features

- **In-Game & Web UI Access**: Host or join matches from the **Bloodbath (MP)** tab in the slide-out control panel (`F10`) or directly through Blood's in-game **Multiplayer** menu.
- **Room Codes & Live Lobby Browser**: Hosts can enter a custom room code or leave it blank to auto-generate a 5-character code (2–16 players). Joining players can type a room code or click **Refresh** to browse all open, unlocked rooms on the relay.
- **Direct Invite Links (`?room=CODE`)**: Clicking **Copy Invite Link** copies a shareable URL (`https://<host>/?room=CODE`). Opening an invite link automatically connects to that lobby once the engine initializes.
- **Early Match Start**: As soon as at least 2 players are connected in the waiting room, the host can click **Start Match Now** (or press `Enter`, `Space`, or Gamepad `Start`) to send `lock_room` and launch immediately without waiting for all player slots to fill.
- **Graceful Disconnect Handling**: If a client leaves mid-match, the host broadcasts a player-quit packet (`249`) so remaining players can continue cleanly; if the host disconnects, the relay closes the room and notifies all connected peers.

---

## Quick Start: Building & Running

### 1. Development Shell (Nix)

Enter the nix development environment containing Emscripten, GNU Make, Python 3, and tools:

```bash
nix develop
# or with legacy Nix:
nix-shell
```

### 2. Compiling

Shareware assets (Episode 1) are automatically fetched and unpacked during the build if not already present.

- **Multi-File Build** (`notblood.js`, `notblood.wasm`, `notblood.data`):
  ```bash
  make blood PLATFORM=EMSCRIPTEN
  ```
- **Single-File Standalone Bundle** (`notblood.html`):
  ```bash
  make blood PLATFORM=EMSCRIPTEN EM_SINGLE_FILE=1
  ```

### 3. Running Locally (Single-Player & Multiplayer Relay)

Start the built-in all-in-one HTTP & WebSocket Multiplayer Relay server (requires only standard Python 3):

```bash
python3 tools/ws_relay.py --port 8080
```

_(Alternatively, for single-player only, any static server such as `python3 -m http.server 8080` also works)._

Open your browser at:

- **`http://localhost:8080/`** (multi-file web launcher)
- or **`http://localhost:8080/notblood.html`** (single-file bundle)

Click the canvas to lock the mouse and begin playing Episode 1. Press **`F10`** (or click the corner gear icon) to open the slide-out control panel for display settings, campaign/episode selection, [Bloodbath multiplayer](#multiplayer-bloodbath), and retail asset loading.

---

## Deploying Behind a Reverse Proxy

`tools/ws_relay.py` serves both the static web frontend (plus `/api/retail-assets` and `/retail/*`) and the Bloodbath WebSocket multiplayer relay (`/ws`) over plain HTTP/1.1 with no built-in TLS. For public or LAN HTTPS deployments, run `ws_relay.py` bound to `127.0.0.1` behind a TLS-terminating reverse proxy (such as Nginx, Caddy, or Apache).

When the page is loaded over `https://`, the web frontend automatically switches the default multiplayer relay URL to `wss://<your-domain>/ws`.

### Backend Server Setup

Bind the built-in server to localhost so it is only reachable through the reverse proxy:

```bash
python3 tools/ws_relay.py --host 127.0.0.1 --port 8080 --dir /path/to/wasm-blood
```

Optionally run it as a `systemd` service (`/etc/systemd/system/notblood-wasm.service`):

```ini
[Unit]
Description=NotBlood-WASM HTTP & WebSocket Multiplayer Relay
After=network.target

[Service]
Type=simple
User=www-data
WorkingDirectory=/opt/wasm-blood
ExecStart=/usr/bin/python3 /opt/wasm-blood/tools/ws_relay.py --host 127.0.0.1 --port 8080 --dir /opt/wasm-blood
Restart=on-failure
RestartSec=3

[Install]
WantedBy=multi-user.target
```

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now notblood-wasm
```

### Nginx

The configuration below proxies both HTTP traffic and WebSocket upgrades on `/ws`, disables buffering for low-latency multiplayer packets, and extends WebSocket timeouts so idle lobbies are not dropped after Nginx's default 60-second timeout:

```nginx
map $http_upgrade $connection_upgrade {
    default upgrade;
    ''      close;
}

server {
    listen 80;
    server_name blood.example.com;
    return 301 https://$host$request_uri;
}

server {
    listen 443 ssl http2;
    server_name blood.example.com;

    ssl_certificate     /etc/letsencrypt/live/blood.example.com/fullchain.pem;
    ssl_certificate_key /etc/letsencrypt/live/blood.example.com/privkey.pem;

    # Compress WASM, JS, JSON, and CSS for faster initial loading (text/html is gzipped by default)
    gzip on;
    gzip_types application/javascript application/wasm application/json text/css;

    # Bloodbath multiplayer WebSocket relay
    location /ws {
        proxy_pass http://127.0.0.1:8080;
        proxy_http_version 1.1;
        proxy_set_header Upgrade $http_upgrade;
        proxy_set_header Connection $connection_upgrade;
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;

        proxy_buffering off;
        proxy_read_timeout 3600s;
        proxy_send_timeout 3600s;
    }

    # Static files and /api/retail-assets
    location / {
        proxy_pass http://127.0.0.1:8080;
        proxy_http_version 1.1;
        proxy_set_header Host $host;
        proxy_set_header X-Real-IP $remote_addr;
        proxy_set_header X-Forwarded-For $proxy_add_x_forwarded_for;
        proxy_set_header X-Forwarded-Proto $scheme;

        # Avoid buffering ~100 MB notblood.data / notblood.html downloads to disk
        proxy_buffering off;
        proxy_read_timeout 300s;
    }
}
```

> **Optional performance tip**: For higher throughput and browser caching, you can let Nginx serve the large static files (`index.html`, `notblood.js`, `notblood.wasm`, `notblood.data`, `favicon.ico`) directly via `root /opt/wasm-blood;` (making sure `application/wasm wasm;` is in your Nginx `mime.types`) and only `proxy_pass` `/ws` and `/api/retail-assets` to `127.0.0.1:8080`.

To copy just the static files served by Nginx to your server:

```bash
scp index.html notblood.js notblood.wasm notblood.data favicon.ico user@your-server:/opt/wasm-blood/
```

When serving those static files directly from Nginx, configure caching headers so `index.html` is always revalidated while `notblood.js`, `notblood.wasm`, `notblood.data`, and `favicon.ico` are cached (note that `index.html` also caches `notblood.data` and `notblood.wasm` in IndexedDB and validates them via `HEAD` using Nginx's `ETag`/`Last-Modified`):

```nginx
location = /index.html {
    root /opt/wasm-blood;
    add_header Cache-Control "no-cache";
}

location ~* \.(js|wasm|data|ico)$ {
    root /opt/wasm-blood;
    expires 7d;
    add_header Cache-Control "public";
}
```

### Important Deployment Notes

- **Use a Dedicated Subdomain (Recommended)**: The web frontend uses root-relative paths for `/ws`, `/api/retail-assets`, and `/retail/*`. Deploying at the root of a domain or subdomain (e.g., `https://blood.example.com/`) works with zero code changes. If you deploy under a subpath (e.g., `https://example.com/blood/`), you must also expose `/ws` (or enter a custom `wss://...` relay URL in the **Bloodbath (MP)** tab) and handle `/api/retail-assets` / `/retail/` accordingly.
- **WebSocket Timeouts**: `tools/ws_relay.py` responds to WebSocket ping frames with pongs, but does not send periodic server-initiated keepalive pings. Configure generous read/send timeouts (such as `3600s`) on `/ws` so waiting lobbies stay connected.
- **HTTPS & Browser APIs**: Serving over HTTPS is required for `wss://` (avoiding browser mixed-content blocks) and unlocks secure-context features such as the Clipboard API (**Copy Invite Link**), Gamepad API, and reliable persistent `IDBFS` storage.
- **Large Payloads & Compression**: `notblood.data` (~100 MB), `notblood.wasm` (~3 MB), or the single-file `notblood.html` (~150 MB) are large downloads. Enabling `gzip` / `zstd` compression and disabling proxy disk buffering significantly improves initial load time.
- **Public Hosting & Retail Assets**: When deploying publicly, do **not** place copyrighted retail Blood files in the server's `retail/` directory (or block `/retail/` at the proxy). Players can load their own retail files privately in the browser via the built-in Asset Manager (stored locally in IndexedDB and never uploaded).

---

## Technical Challenges & Implemented Solutions

| Challenge                              | Risk                                                                             | Implemented Solution                                                                                                                                                                     |
| :------------------------------------- | :------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Blocking Game Loop**                 | Browser tabs freeze when C code executes an infinite `while` loop.               | Refactored the game loop, menus, and multiplayer lobby waits into a non-blocking frame callback registered via `emscripten_set_main_loop(blood_main_frame, 0, 1)` (no `ASYNCIFY`).       |
| **Browser Networking (No Raw UDP)**    | Web browsers cannot open raw UDP sockets required by ENet multiplayer.           | Replaced ENet on Emscripten with a WebSocket shim (`source/blood/src/network.cpp` + `window.NotBloodNet`) multiplexed through the Python 3 `asyncio` relay server (`tools/ws_relay.py`). |
| **IndexedDB Asynchrony**               | POSIX file I/O in C expects synchronous reads, while IndexedDB is asynchronous.  | Mounts `IDBFS` at `/home/web_user/.config/notblood` with a `preRun` pull (`FS.syncfs(true)`) into `MEMFS` and debounced async flushes (`syncIDBFS`) on saves, config, and asset writes.  |
| **Audio Latency & Web Audio Policies** | Browsers block Web Audio playback until a user gesture occurs.                   | Streams MultiVoc output through SDL3's `SDL_AudioStream` callback (`driver_sdl.cpp`) and resumes the browser `AudioContext` on the first canvas click/interaction.                       |
| **Pointer Lock Escape**                | Pressing `Escape` exits pointer lock and needs to interact cleanly with menus.   | Coordinates browser Pointer Lock release with the in-game menu and re-engages pointer lock smoothly when clicking the canvas to resume.                                                  |
| **Memory Consumption**                 | Unpacking large retail ART, RFF, and audio assets can exceed static heap limits. | Configured `-sINITIAL_MEMORY=256MB`, `-sSTACK_SIZE=16MB`, and `-sALLOW_MEMORY_GROWTH=1` for dynamic WebAssembly heap expansion.                                                          |

---

## References & Prior Art

- [clipmove/NotBlood](https://github.com/clipmove/NotBlood) — Upstream enhanced source port of Blood with QoL improvements, fixes, and mutators.
- [nukeykt/NBlood](https://github.com/nukeykt/NBlood) — Base reverse-engineered C source port of Blood by Alexander Makarov.
- [DigitalCyberSoft/eduke32-wasm](https://github.com/DigitalCyberSoft/eduke32-wasm) — Reference WebAssembly port of EDuke32.
- [EDuke32 Project Family](https://wiki.eduke32.com/wiki/EDuke32_Project_Family) — Documentation of the Build engine source port lineage.
- [Emscripten Documentation](https://emscripten.org/docs/) — Guide to porting C/C++ and SDL applications to WebAssembly.
