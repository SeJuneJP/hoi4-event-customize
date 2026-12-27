# HOI4 Event Customize

![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-315879)
![Friends: Pure Mod](https://img.shields.io/badge/Friends-Pure%20Workshop%20Mod%20(Zero%20DLL)-26866e)
![License](https://img.shields.io/badge/License-Non--Commercial%20%7C%20No%20Modpacks-e5a93c)

An external event controller and pure Steam Workshop companion mod for **Hearts of Iron IV** (`v1.20.2.1`) that lets the host rewrite or subtly tweak the **next three popup events** — including event **titles**, **descriptions**, and **option button labels** — in single-player or consenting private multiplayer sessions.

- **Zero-DLL experience for friends**: Friends only subscribe to the pure Steam Workshop mod. They never need to run an executable or install any DLL.
- **Full rewrite or subtle edits**: Replace an entire event (title, body, up to 4 buttons) or apply targeted keyword find-and-replace rules so an ordinary event only changes by a few words.
- **Real-time event capture & hot-patching**: Capture original event text as popups appear, load them into a slot for quick tweaks, or hot-patch an already-open event window.
- **Built-in event library search**: Index and search Hearts of Iron IV (and optional local mod) event localization files to preview and edit upcoming events before they fire.
- **Native event airlift**: Trigger authentic native country or world news events on demand with custom text and 1–4 buttons.
- **Mobile LAN remote control**: Control the queue from a phone or second device over your local Wi-Fi using a QR code and 4-digit PIN — no Alt-Tabbing required while playing or recording videos.

> **Note:** The current controller web UI ships in Simplified Chinese (`webui/`), and the mod character table supports ASCII, common punctuation, HOI4 color codes (`§R`, `§G`, `§Y`, `§C`, `§W`, `§!`), and 4,100+ Simplified Chinese characters.

![Desktop Event Controller showing 3 queued event slots and built-in presets](docs/controller-desktop.png)

[View mobile 390px remote-control layout](docs/controller-mobile.png)

```text
Host PC (Windows)                       HOI4 Multiplayer Session
┌───────────────────────────┐           ┌────────────────────────────────┐
│ Desktop App ⇄ Local Bridge│ ──Game──▶ │ Host + Friends (Pure Mod Only) │
└─────────────▲─────────────┘   Sync    └────────────────────────────────┘
              │ Local Wi-Fi + 4-digit PIN
            Phone
```

## Quick Start for Friends (10 Seconds)

1. Subscribe to the pure Steam Workshop mod shared by the host.
2. Enable it in your Paradox Launcher playset and join the host's lobby on the same game version.
3. **Do NOT install `version.dll` or run `HOI4EventPrank.exe` on friend PCs.**

## Quick Start for the Host (30 Seconds)

1. Download `HOI4-Event-Customize-v1.0.0-win64.zip` from [GitHub Releases](https://github.com/SeJuneJP/hoi4-event-customize/releases) and extract the full archive (keep its folder layout intact).
2. Close Hearts of Iron IV, then launch `HOI4EventPrank.exe`.
3. Open **One-Click Deploy** (`一键部署`) and install both the **Host Bridge** (`version.dll`, host PC only) and the **Pure Mod** (`hoi4_event_prank`). If auto-detection misses your Steam library, point it to the folder containing `hoi4.exe`.
4. Enable the mod in Paradox Launcher and start the game. Once in a match, verify that the controller shows connected status and `Mod Token` ready.
5. Edit the **Next 3 Events** queue (or apply a built-in preset), click **Sync All 3 Slots**, or fire a native event immediately.

For full instructions — including uploading the pure mod to your own Steam Workshop item, mobile QR setup, live hot-patching, troubleshooting, and clean uninstallation — see the [User Guide](docs/USER_GUIDE.md).

## Building from Source

Requirements: Windows x64, CMake 3.21+, Ninja, MinGW-w64 UCRT x64 (on `PATH`), and Node.js 20+.

```powershell
# Regenerate the pure Workshop mod & charset table (optional; committed in repo)
node scripts/generate_charset_mod.mjs
node scripts/verify_mod.mjs

# Build everything (controller EXE, host bridge DLL, and all 8 CTest suites) and package release
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_release.ps1
```

Build outputs and packaged release artifacts are written to `dist/`:
- `dist/HOI4-Event-Customize-v1.0.0-win64.zip` — Complete Windows x64 host package (zero external runtime dependencies).
- `dist/workshop_mod/hoi4_event_prank/` — Clean pure-script Workshop mod directory (contains zero executables or DLLs).

## License & Usage Terms

This project is released under the **HOI4 Event Customize Source-Available License** — see [LICENSE](LICENSE) for full legal terms:

- **Allowed**: Personal non-commercial use in single-player or consenting private multiplayer games; studying, modifying, and contributing improvements; recording/streaming gameplay or showcase videos with attribution.
- **Strictly Prohibited**:
  - **Commercial use** (selling, paywalling, or monetizing access to the software/mod or derivatives).
  - **Secondary integration / Modpacks / Repackaging** (bundling, merging, or redistributing this mod or its binaries inside any third-party modpack, overhaul pack, or all-in-one archive without explicit written permission).

Third-party libraries (`cpp-httplib`, `nlohmann/json`, `qrcode.js`, `MinHook`) retain their own open-source licenses. This project is not affiliated with Paradox Interactive AB or Valve Corporation.
