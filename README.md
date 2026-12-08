# ZenithPSP — PlayStation Portable RetroAchievements Frontend

**ZenithPSP** is a lightweight, native PlayStation Portable (PSP-1000 / 2000 / 3000 / Go) Libretro frontend with built-in **RetroAchievements** support powered by [`rcheevos`](https://github.com/RetroAchievements/rcheevos) and **native TLS 1.2 HTTPS** via [BearSSL](https://www.bearssl.org/).

Play **SNES** (`snes9x2005`) and **GBA** (`gpSP`) games at 60 FPS with Softcore achievements directly over Wi-Fi — **no PC or external proxy required**.

---

## Key Features

- **Native TLS 1.2 HTTPS (BearSSL):** Connects directly to `https://retroachievements.org:443` with embedded Root CA trust anchors (`ISRG Root X1`, `GTS Root R1/R4`, `DigiCert Global Root G2/G3`, `SSL.com`) and a minimal 32-bit MIPS (`i31`/`m31`) footprint suitable for PSP-1000.
- **Optional HTTP Proxy Fallback:** Supports routing through `proxy/proxy.py` on a local PC when enabled in **Network & Proxy Settings** or `config.ini`.
- **Softcore Mode (Locked):** Permanently locked to Softcore mode (bundled PSP cores are not Hardcore-approved), keeping Save States and Load States always available.
- **Native Offline Cache & Auto-Sync (Softcore):** Launch a ROM once while online to cache its achievement set in `ra_cache/`. Subsequent offline sessions earn Softcore achievements locally and automatically sync them back to RetroAchievements on your next Wi-Fi connection.
- **Unified Dynamic PRX Build:** Single `EBOOT.PBP` that dynamically loads `cores/snes9x2005.prx` or `cores/gpsp.prx` depending on the selected ROM, plus standalone single-core builds.
- **In-Game Home Menu & Button-by-Button Remapping:** Pause menu with Save/Load States (10 slots), live Achievements viewer, Resolution/Filter/FPS toggles, per-button remapping, and a **Save Settings** action that writes active preferences to `config.ini`.
- **Standby / Resume Safe:** Automatically flushes SRAM on PSP suspend, re-asserts 333/166 MHz clocks, and reconnects Wi-Fi after waking from sleep.

---

## Hardware Compatibility & Testing Status

| Device | Status | Notes |
| --- | --- | --- |
| **PSP-2000 (Slim)** | **Tested (Primary)** | Primary development and testing hardware. Verified with SNES (`snes9x2005`) & GBA (`gpSP`), native TLS 1.2 HTTPS, RetroAchievements unlocking, offline cache/sync, save states, button remapping, and standby/resume. |
| **PSP-1000 (Phat)** | **Untested** | 32 MB RAM. BearSSL is configured with a compact 32-bit MIPS (`i31`/`m31`) footprint, but memory headroom on real hardware has not been verified yet. |
| **PSP-3000 (Brite)** | **Untested** | Same 64 MB RAM and Wi-Fi stack as PSP-2000; expected to work identically. Community reports welcome. |
| **PSP Go (N1000)** | **Untested** | All runtime paths are relative to `EBOOT.PBP` to support `ef0:/` internal storage, but not yet verified on real hardware. |
| **PSP Street (E1000)** | **Untested (Offline only)** | No Wi-Fi hardware; offline gameplay only. |
| **PPSSPP (Emulator)** | **Untested** | Built for real PSP hardware; dynamic PRX loading and networking behavior may differ on emulators. |

> Using another PSP model? Test reports via GitHub Issues are very welcome!

---

## Installation on PSP

1. Extract the release zip (`ZenithPSP-v0.1.0-Unified.zip`) to the root of your PSP Memory Stick (`ms0:/`) or PSP Go internal storage (`ef0:/`), or copy the built `EBOOT.PBP` and `cores/` folder manually. All runtime paths are strictly relative to the `EBOOT.PBP` folder:

```text
ms0:/PSP/GAME/ZenithPSP/
├── EBOOT.PBP
├── config.ini
├── cores/                  # Required for CORE=unified build
│   ├── snes9x2005.prx
│   └── gpsp.prx
├── roms/                   # Place your .sfc, .smc, .gba ROMs here
├── saves/                  # Auto-created (SRAM .srm & save states)
├── system/                 # Auto-created (optional gba_bios.bin)
└── ra_cache/               # Auto-created (offline achievement cache & sync queue)
```

2. Configure your RetroAchievements credentials in either of two ways:
   - **On the PSP (recommended):** Launch ZenithPSP, open **Network & Proxy Settings** (`TRIANGLE`) → **RetroAchievements & Network Setup**, enter your username/password using the PSP On-Screen Keyboard (OSK), and choose **Save & Test Login** to generate `config.ini` automatically.
   - **Manually on PC:** Copy `config.ini.example` to `config.ini` in the same folder as `EBOOT.PBP` and enter your RetroAchievements credentials:

```ini
[retroachievements]
username = YOUR_RA_USERNAME
password = YOUR_RA_PASSWORD
hardcore_mode = 0

[network]
# use_proxy = 0 uses Direct HTTPS (TLS 1.2) to retroachievements.org (default)
# use_proxy = 1 uses the optional HTTP proxy.py fallback (requires proxy_ip)
use_proxy = 0
proxy_ip =
proxy_port = 8080
wifi_profile = 1

[video]
video_scale = 1
video_filter = 1
show_fps = 0

[controls]
button_layout = 0
```

> **Important:** Make sure your PSP's **Date & Time** is set accurately in XMB Settings so BearSSL can validate TLS certificates (`retroachievements.org`).

---

## Controls & Menus

### Games Library (Main Menu)
- **`UP / DOWN`** — Select game
- **`CROSS (X)`** — Launch selected game
- **`TRIANGLE`** — Open **Network & Proxy Settings**
- **`START`** — Exit to XMB

### Network & Proxy Settings
1. **Connect to Wi-Fi Network** — Select a saved PSP Wi-Fi profile (or auto-scan) and automatically sync any pending offline unlocks.
2. **Switch to Direct HTTPS / HTTP Proxy** — Toggle between native TLS 1.2 (no PC needed) and optional `proxy.py`, saved automatically to `config.ini`.
3. **Sync Pending Offline Unlocks** — Manually upload queued offline Softcore unlocks while connected to Wi-Fi.
4. **Disconnect Wi-Fi (Play Offline)** — Disconnect Wi-Fi to play offline (cached games still earn Softcore achievements).
5. **Back to Games Library** (`CIRCLE (O)` also returns).

### In-Game Controls
- **`HOME`** — Open In-Game Pause Menu (Resume, Save/Load State, Achievements, Resolution, Video Filter, FPS Counter, **Controls / Remap Buttons**, **Save Settings**, Close Content, Exit to XMB)
- **`L + R + START + SELECT`** — Emergency exit to XMB (flushes SRAM first)
- **Button Remapping:** Open **Controls / Remap Buttons** in the Pause Menu, press **`X`** on any SNES/GBA button, then press any physical PSP button (`X`, `O`, `Square`, `Triangle`, `L`, `R`, `START`, `SELECT`) to bind it (auto-swaps duplicates and saves to `config.ini`).

---

## Offline Achievements & Sync Workflow

1. Connect to Wi-Fi in **Network & Proxy Settings** and launch a game once. ZenithPSP automatically caches the login session and game achievement sets into `ra_cache/`.
2. Next time you launch that game **without Wi-Fi**, ZenithPSP loads the cached Softcore achievements automatically and queues any unlocks into `ra_cache/pending_unlocks.txt`.
3. When you reconnect to Wi-Fi in **Network & Proxy Settings**, all queued Softcore unlocks sync automatically to `retroachievements.org`.

---

## Building from Source

Requires the [PSPDEV SDK (`psp-gcc`, `psp-ar`, `psp-fixup-imports`, `pack-pbp`)](https://pspdev.github.io/).

### 1. Fetch and Patch External Dependencies
```bash
./scripts/setup_deps.sh
```
This initializes the `rcheevos` submodule, clones pinned commits of `BearSSL`, `gpSP`, and `snes9x2005` into `external/`, and applies the PSP patches from `patches/`.

### 2. Build BearSSL for PSP (MIPS)
```bash
make -C external/bearssl -f Makefile.psp -j8
```

### 3. Build ZenithPSP Targets
```bash
# Unified build (recommended — SNES + GBA via dynamic PRXs)
make -C psp_libretro CORE=unified clean && make -C psp_libretro CORE=unified -j8

# Standalone SNES build (snes9x2005)
make -C psp_libretro CORE=snes9x2005 clean && make -C psp_libretro CORE=snes9x2005 -j8

# Standalone GBA build (gpSP)
make -C psp_libretro CORE=gpsp clean && make -C psp_libretro CORE=gpsp -j8

# Build and package release archive (ZenithPSP-v0.1.0-Unified.zip)
make -C psp_libretro release
```

Outputs are placed in:
- `psp_libretro/build/unified/EBOOT.PBP` + `psp_libretro/build/unified/cores/{snes9x2005,gpsp}.prx`
- `psp_libretro/build/snes/EBOOT.PBP`
- `psp_libretro/build/gba/EBOOT.PBP`

### Custom XMB Artwork (`ICON0.PNG` / `PIC1.PNG`)
Place your PNG assets in `psp_libretro/assets/`:
- `psp_libretro/assets/ICON0.PNG` (144×80, 32-bit PNG)
- `psp_libretro/assets/PIC1.PNG` (480×272, 32-bit PNG)

The `Makefile` automatically detects and embeds them into `EBOOT.PBP` on the next build.

---

## License

See [LICENSE](LICENSE) for details. Third-party libraries (`rcheevos`, `BearSSL`, `snes9x2005`, `gpSP`) retain their respective licenses.
