# NotBlood-WASM: Blood (1997) in the Browser

A client-side WebAssembly port of Monolith Productions' legendary 1997 FPS **Blood**, bringing Caleb's dark, occult vengeance directly to modern web browsers with zero installation.

This project ports **[NotBlood](https://github.com/clipmove/NotBlood)** (an enhanced fork of NBlood by clipmove) to WebAssembly via Emscripten, leveraging WebGL for hardware-accelerated rendering, the Web Audio API for atmospheric sound and music, and IndexedDB for persistent local storage.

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
- [Web Frontend & UX Requirements](#web-frontend--ux-requirements)
- [Quick Start: Building & Running](#quick-start-building--running)
- [Deploying Behind a Reverse Proxy](#deploying-behind-a-reverse-proxy)
  - [Backend Server Setup](#backend-server-setup)
  - [Nginx](#nginx)
  - [Caddy](#caddy)
  - [Apache (`mod_proxy`)](#apache-mod_proxy)
  - [Important Deployment Notes](#important-deployment-notes)
- [Roadmap & Phased Milestones](#roadmap--phased-milestones)
  - [Phase 1: Proof-of-Concept (PoC)](#phase-1-proof-of-concept-poc)
  - [Phase 2: Minimum Viable Product (MVP)](#phase-2-minimum-viable-product-mvp)
  - [Phase 3: Retail Asset Support & Optimization](#phase-3-retail-asset-support--optimization)
  - [Phase 4: Extended Features & Multiplayer](#phase-4-extended-features--multiplayer)
- [Technical Challenges & Mitigations](#technical-challenges--mitigations)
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

Because NotBlood inherits the EDuke32/NBlood build architecture (`GNUmakefile` / `Common.mak`), the WebAssembly compilation patterns established by [DigitalCyberSoft/eduke32-wasm](https://github.com/DigitalCyberSoft/eduke32-wasm) provide a clear roadmap for the port.

---

## Architecture & Technology Stack

```mermaid
graph TD
    subgraph Browser ["Web Browser Environment"]
        subgraph WebLayer ["Web Frontend & UX"]
            HTML5["HTML5 Canvas + UI Shell"]
            InputHandler["Keyboard & Pointer Lock API"]
            AssetPicker["Local Asset File Picker (Drag & Drop)"]
        end

        subgraph EmscriptenBridge ["Emscripten Platform Layer"]
            SDL3_Video["SDL3 Video -> WebGL 1.0 / 2.0"]
            SDL3_Audio["SDL3 AudioStream -> Web Audio API"]
            Asyncify["Emscripten ASYNCIFY / Loop Bridge"]
            VFS["Emscripten Virtual Filesystem (MEMFS)"]
            IDBFS["IndexedDB File System (Persistent Saves & Assets)"]
        end

        subgraph CoreWasm ["WebAssembly Engine Core"]
            NotBloodCore["NotBlood C/C++ Engine (clipmove/NotBlood)"]
            BuildEngine["Build Engine Core (Polymost / Software)"]
            GameLogic["Blood Game Logic (Caleb, Enemies, Traps)"]
            ResourceLoader["RFF / ART / MAP / Sound Handlers"]
            QoLEnhancements["NotBlood Features: Autosaves, Collision Fixes"]
        end
    end

    HTML5 <--> SDL3_Video
    InputHandler --> NotBloodCore
    AssetPicker --> VFS
    VFS <--> IDBFS
    SDL3_Audio <--> NotBloodCore
    Asyncify <--> NotBloodCore
    NotBloodCore --> BuildEngine
    NotBloodCore --> GameLogic
    NotBloodCore --> ResourceLoader
    NotBloodCore --> QoLEnhancements
```

### Core Engine

- **Upstream Repository**: [clipmove/NotBlood](https://github.com/clipmove/NotBlood)
- **Language**: C / C++
- **Dependencies**: SDL3, Dear ImGui (SDL3 backend), Vorbis / Ogg, Zlib.

### Build System & Toolchain

- **Compiler**: [Emscripten](https://emscripten.org/) (`emcc` / `em++`) targeting WebAssembly (`wasm32`).
- **Flags & Options**:
  - `-s USE_SDL=3` for windowing, video context, input events, gamepad API, and modern audio streaming.
  - `-s WASM=1` with optimized code generation (`-O2` / `-O3`).
  - `-s ALLOW_MEMORY_GROWTH=1` (starting with an initial memory pool of 256 MB, expandable up to 2 GB).

### Video & Rendering

- **Backend**: SDL3 video initialized over an HTML5 `<canvas>` element via WebGL 1.0 or 2.0 context.
- **Render Modes**:
  - Classic 8-bit software rendering (blitted to WebGL texture) for authentic retro palette effects.
  - Polymost 3D accelerated renderer for higher resolutions and widescreen aspect ratios.
- **Aspect Ratio**: Correct 4:3 pillarboxed display with optional widescreen scaling.

### Audio Subsystem

- **Sound Effects & Music**: Driven by SDL3's modern `SDL_AudioStream` architecture (`SDL_OpenAudioDeviceStream` with dynamic stream binding) feeding directly into the browser's `AudioContext`.
- **Music**:
  - CD Audio tracks (ambient score by Daniel Bernstein and Guy Whitmore) supported via OGG / Vorbis files streamed directly.
  - MIDI playback supported via bundled soundfonts (SoundFont2 / Timidity engine or Web Audio synthesizer).

### Main Loop Execution Model

1. **Phase 1 (Proof-of-Concept)**: Utilize Emscripten **`ASYNCIFY`** (`-s ASYNCIFY=1`). This allows the existing synchronous `while (gameRunning) { ... }` game loop in NotBlood to yield execution to the browser's event loop with minimal intrusive code refactoring.
2. **Phase 2 & 3 (Performance Optimization)**: Refactor the primary game loop into a non-blocking callback registered via `emscripten_set_main_loop_arg()` synchronized with the browser's `requestAnimationFrame()`. This eliminates the memory and call-stack overhead of ASYNCIFY.

### Filesystem & Storage

- **In-Memory (MEMFS)**: Fast virtual memory filesystem containing active game resources during play.
- **Persistent Storage (`IDBFS`)**: Emscripten's IndexedDB filesystem synchronizes local savegames (`*.SAV`), NotBlood's automatic saves, custom configuration (`NOTBLOOD.CFG` / `BLOOD.CFG`), and user-uploaded retail files between browser sessions across reloads.

---

## Game Asset Strategy & Legal Compliance

To ensure compliance with intellectual property laws while maximizing ease of use, NotBlood-WASM employs a **dual-asset delivery model**:

### Bundled Shareware (Episode 1)

- The initial release includes Monolith's original, freely distributable **Blood Shareware Episode 1 ("They Shall Not Pass")** (files `BLOOD0.DAT`, `BLOOD.INI`, `SOUNDS.RFF`, `TILES000.ART`, etc.).
- Users can click and play immediately in their browser without downloading, extracting, or configuring any files.

### Client-Side Retail Asset Loader

- Players who own the full game (_One Unit: Whole Blood_, GOG, or Steam releases) can load their retail assets (`BLOOD.RFF`, `GUI.RFF`, CD audio tracks, _Cryptic Passage_ / _Plasma Pak_ expansions).
- Assets are selected via an intuitive HTML5 drag-and-drop zone or file picker.
- Files are parsed and written directly into the browser's local `IDBFS` (IndexedDB). **No game files are ever uploaded to a remote server.**
- Once saved in IndexedDB, retail content persists permanently on the client machine.

---

## Web Frontend & UX Requirements

- **Canvas & Scaling**: Resizable HTML5 canvas with integer scaling options, aspect ratio preservation, and a one-click Fullscreen toggle (using the HTML5 Fullscreen API).
- **Mouse & Aiming**: Full **Pointer Lock API** integration, locking the cursor to the canvas on click for smooth 360° mouse-look and crosshair aiming without cursor drift.
- **Controls & Keymapping**: Support for standard WASD + mouselook FPS controls, with configurable bindings stored in local configuration.
- **Status Overlay**:
  - Loading bar indicating asset unpacking and WebAssembly instantiation progress.
  - Performance HUD (FPS counter, frame times, WebAssembly memory utilization).
  - Error dialogs with actionable hints (e.g., missing RFF file detection).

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

Click the canvas to lock the mouse and begin playing Episode 1.

### 4. Bloodbath Multiplayer & PC Gamepad Support

- **Browser-Based Bloodbath (Multiplayer)**:
  - Click **Bloodbath (MP)** in the top bar (or navigate to **Multiplayer** in the in-game Blood menu) to host or join a room over the `/ws` WebSocket relay.
  - **Invite Links**: Click **Copy Invite Link (`?room=CODE`)** to share a direct join URL; opening a `?room=CODE` link automatically connects to that lobby on launch.
  - **Early Match Start**: Once at least 2 players are connected in the waiting room, the host can press `Enter` / `Space` / Gamepad `Start` or click **Start Match Now** in the top bar to lock the room and start immediately without waiting for all slots to fill.
- **PC Gamepad API Support**:
  - Plug-and-play support for Xbox, PlayStation (DualShock/DualSense), and standard PC controllers via the W3C Gamepad API.
  - Enabled by default: **Radial Weapon Wheel** (hold `Y` / `Triangle`), **Target Aim Assist**, **Dual-Rumble Haptics** (`vibrationActuator`), and **Left Analog Stick** menu navigation.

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

### Important Deployment Notes

- **Use a Dedicated Subdomain (Recommended)**: The web frontend uses root-relative paths for `/ws`, `/api/retail-assets`, and `/retail/*`. Deploying at the root of a domain or subdomain (e.g., `https://blood.example.com/`) works with zero code changes. If you deploy under a subpath (e.g., `https://example.com/blood/`), you must also expose `/ws` (or enter a custom `wss://...` relay URL in the Bloodbath multiplayer dialog) and handle `/api/retail-assets` / `/retail/` accordingly.
- **WebSocket Timeouts**: `tools/ws_relay.py` responds to WebSocket ping frames with pongs, but does not send periodic server-initiated keepalive pings. Configure generous read/send timeouts (such as `3600s`) on `/ws` so waiting lobbies stay connected.
- **HTTPS & Browser APIs**: Serving over HTTPS is required for `wss://` (avoiding browser mixed-content blocks) and unlocks secure-context features such as the Clipboard API (**Copy Invite Link**), Gamepad API, and reliable persistent `IDBFS` storage.
- **Large Payloads & Compression**: `notblood.data` (~100 MB), `notblood.wasm` (~3 MB), or the single-file `notblood.html` (~150 MB) are large downloads. Enabling `gzip` / `zstd` compression and disabling proxy disk buffering significantly improves initial load time.
- **Public Hosting & Retail Assets**: When deploying publicly, do **not** place copyrighted retail Blood files in the server's `retail/` directory (or block `/retail/` at the proxy). Players can load their own retail files privately in the browser via the built-in Asset Manager (stored locally in IndexedDB and never uploaded).

---

## Roadmap & Phased Milestones

### Phase 1: Proof-of-Concept (PoC)

- [x] Set up Emscripten build configuration for the [NotBlood](https://github.com/clipmove/NotBlood) codebase.
- [x] Resolve SDL3, Zlib, and Ogg/Vorbis dependencies under Emscripten.
- [x] Integrate Emscripten `ASYNCIFY` into NotBlood's main execution loop.
- [x] Compile a minimal WASM binary capable of mounting bundled Shareware Episode 1 assets.
- [x] Verify playable rendering, keyboard movement, and map progression on **E1M1: Cradle to the Grave**.

### Phase 2: Minimum Viable Product (MVP)

- [x] Integrate Pointer Lock API for smooth mouselook and mouse firing.
- [x] Implement full digital sound effects playback via SDL3 audio stream (`SDL_AudioStream`) / Web Audio.
- [x] Implement modern Dear ImGui SDL3 backend integration (`imgui_impl_sdl3`).
- [x] Integrate CD audio music playback (OGG track streaming with MIDI fallback).
- [x] Connect `IDBFS` to persist user settings and NotBlood's autosaves across page reloads.
- [x] Build a clean, responsive web wrapper with fullscreen support, aspect ratio toggle, and pause handling.

### Phase 3: Retail Asset Support & Optimization

- [x] Create a client-side Asset Manager UI supporting drag-and-drop ingestion of retail _One Unit: Whole Blood_ and expansions (individual files, directories, and ZIP archives).
- [x] Implement episode selector supporting Episodes 2 through 6 and _Cryptic Passage_.
- [x] Refactor the main loop from `ASYNCIFY` to `emscripten_set_main_loop()` for higher framerates and lower memory overhead.
- [x] Optimize WebGL texture uploads, palette caching, and WebGL 2 rendering pipeline.

### Phase 4: Extended Features & Multiplayer

- [x] Implement browser-based **Bloodbath (Multiplayer)** using NotBlood's enhanced multiplayer logic over WebSocket relay servers (`tools/ws_relay.py`).
- [x] Add PC Gamepad API support for standard game controllers (with Radial Weapon Wheel, Aim Assist, and Dual-Rumble Haptics).

---

## Technical Challenges & Mitigations

| Challenge                              | Risk                                                                             | Proposed Mitigation                                                                                                                                                            |
| :------------------------------------- | :------------------------------------------------------------------------------- | :----------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **Blocking Game Loop**                 | Browser tabs freeze when C code executes an infinite `while` loop.               | Use Emscripten `ASYNCIFY` in Phase 1 for fast prototyping; refactor to `requestAnimationFrame` ticks in Phase 3.                                                               |
| **IndexedDB Asynchrony**               | POSIX file I/O in C expects synchronous reads, but IndexedDB is asynchronous.    | Preload essential game files from IndexedDB to in-memory `MEMFS` at startup; flush saves back to `IDBFS` asynchronously on save events (leveraging NotBlood's autosave hooks). |
| **Audio Latency & Web Audio Policies** | Browsers block audio playback until user interaction.                            | Suspend audio initialization until the user clicks the "Start Game" canvas banner; use small SDL audio buffer sizes (512–1024 samples).                                        |
| **Pointer Lock Escape**                | Pressing `Escape` exits pointer lock but opens the in-game menu.                 | Detect pointer lock release and trigger the in-game menu; click-to-resume re-engages lock smoothly.                                                                            |
| **Memory Consumption**                 | Unpacking large retail ART and sound files could exceed initial heap allocation. | Configure dynamic memory growth (`-s ALLOW_MEMORY_GROWTH=1`) and optimize asset streaming from MEMFS.                                                                          |

---

## References & Prior Art

- [clipmove/NotBlood](https://github.com/clipmove/NotBlood) — Upstream enhanced source port of Blood with QoL improvements, fixes, and mutators.
- [nukeykt/NBlood](https://github.com/nukeykt/NBlood) — Base reverse-engineered C source port of Blood by Alexander Makarov.
- [DigitalCyberSoft/eduke32-wasm](https://github.com/DigitalCyberSoft/eduke32-wasm) — Reference WebAssembly port of EDuke32.
- [EDuke32 Project Family](https://wiki.eduke32.com/wiki/EDuke32_Project_Family) — Documentation of the Build engine source port lineage.
- [Emscripten Documentation](https://emscripten.org/docs/) — Guide to porting C/C++ and SDL applications to WebAssembly.
