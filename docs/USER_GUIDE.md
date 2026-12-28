# HOI4 Event Customize — User Guide

**English** | [简体中文](USER_GUIDE.zh-CN.md) | [日本語](USER_GUIDE.ja.md)

## Roles & Requirements

| Role | What is Required |
| --- | --- |
| **Friends** | Same Hearts of Iron IV version as the host + the pure Steam Workshop mod only. **No DLL, no EXE.** |
| **Host** | Extracted Windows x64 release package (`HOI4EventPrank.exe` + `version.dll` + `mod/`), deployed via One-Click Deploy. |
| **Phone (Optional)** | Any modern mobile browser on the same trusted local Wi-Fi network. No app install required. |

> **Fair-Play Notice:** Only use this tool in single-player or private multiplayer lobbies where all participating friends agree. Because the host bridge hooks `hoi4.exe` internals (`v1.20.2.1`), disable/uninstall the host bridge after major game patches until a compatible update is released.

---

## 1. Friend Setup (Pure Workshop Mod Only)

1. Open the Steam Workshop link shared by the host and click **Subscribe**.
2. Enable the mod in your Paradox Launcher playset. Make sure you do not enable both a local copy and a Workshop copy at the same time.
3. Verify your game version and checksum match the host, then join the lobby. Friends must **never** place `version.dll` in their game directory.

---

## 2. Host Setup (One-Click Deploy)

1. Download `HOI4-Event-Customize-v1.0.0-win64.zip` from [GitHub Releases](https://github.com/SeJuneJP/hoi4-event-customize/releases) and extract the entire archive into a writable folder. Keep `HOI4EventPrank.exe`, `version.dll`, `mod/`, and `presets/` together.
2. Exit Hearts of Iron IV completely.
3. Launch `HOI4EventPrank.exe` and open **One-Click Deploy** (`一键部署`). If auto-detection cannot find your game, enter the folder containing `hoi4.exe` (in Steam: right-click the game → *Manage* → *Browse local files*) and save.
4. Click **Install Host Bridge** (`安装房主桥接`) and **Deploy Workshop Mod** (`部署创意工坊 Mod`):
   - If another `version.dll` already exists, the installer safely backs it up to `version.dll.before-event-prank.bak`.
   - Updating the local mod preserves any existing Workshop `remote_file_id` and keeps a timestamped backup of the previous folder.
5. Enable `自定义事件文本恶搞模组 (HOI4 Event Prank)` in Paradox Launcher and launch the game. Once in a campaign, check that the controller status shows connected and `Mod Token` ready.
6. Closing the browser/app window keeps the controller running in the Windows system tray. Right-click the tray icon to reopen the panel, copy the mobile URL, or exit cleanly.

---

## 3. Queueing & Customizing the Next 3 Events

1. Select one of the 3 slots (`Slot 1` / `Slot 2` / `Slot 3`) and toggle the slot **ON**.
2. Choose the trigger mode:
   - **Hijack Next Real Event (`劫持下一个真实事件`)**: Intercepts upcoming vanilla or mod events and replaces only the displayed text while keeping the real event options and effects intact. Leave *Event ID* empty to match the next event sequentially, or enter a specific ID (e.g., `germany.4`).
   - **Fire Native Event (`空投原生事件`)**: Fires the mod's authentic native country event or world news popup with your custom title, body, and 1–4 buttons. Click **Fire Now (`立刻空投弹窗`)** to pop it immediately.
3. Choose the editing style:
   - **Replace / Partial Replace (`全改 / 部分字段改`)**: Any field you fill replaces the original text; any field left blank preserves the original text (including individual buttons).
   - **Keyword Micro-Edit (`关键词微调`)**: Add one or more `Find -> Replace` rules to subtly alter just a few words in an original event (for example, swapping a country name or treaty title).
   - **Hybrid (`混合`)**: Applies keyword replacements first, then overrides any non-empty fields.
4. Choose the target scope (**All Players**, **Friends Only**, or **Host Only**).
5. Character budgets for lockstep multiplayer sync: **36** chars for Title, **160** chars for Description, and **24** chars per Button (up to 4 buttons). HOI4 color tags (`§R`, `§G`, `§Y`, `§C`, `§W`, `§!`) count as 1 token each. Unmapped rare characters fall back to `?`.
6. Drafts are saved automatically to `config.json` next to the executable. Click **Sync to Game** or **Sync All 3 Slots** to push changes into the live match.

---

## 4. Editing from Original Game Text

- **Upcoming Events (`即将弹出`)**: Scheduled events appear first, with local events prioritized. Focus rewards and follow-ups to recent events are predictions; choices and conditions can change what fires. Select a slot to load the original text and exact event ID, make your edits, then sync.
- **Fire Early (`提前发`)**: From Upcoming Events or search, queue a native popup using the selected slot’s audience without changing your drafts. This sends a copy of the text, not the original event’s gameplay effects. The original remains scheduled.
- **Live Event Capture (`实时捕获`)**: Whenever an event fires in-game, its original title, description, and option buttons appear in the capture feed. Load any captured event into Slot 1–3 to tweak it, or click **Hot-Patch Open Event (`一键热更新当前屏幕事件`)** to live-edit an event window currently open on screen.
- **Event Library Search (`事件库搜索`)**: Search Hearts of Iron IV localization files (and optionally local mods, toggled in One-Click Deploy) by keyword or Event ID to preview original text and options, then load into a slot for quick edits before the event triggers.
- **Preset Scripts (`整蛊剧本包`)**: Includes 3 ready-to-use multi-event scripts plus JSON import/export for saving and sharing your own non-commercial scripts.

---

## 5. Mobile LAN Remote Control (No Alt-Tabbing)

1. Open **Mobile Remote (`手机遥控`)** on the host PC and enable LAN control. Optionally set your own 4-digit PIN (or leave blank for a random PIN).
2. Connect your phone to the same local Wi-Fi network, scan the displayed QR code (or type the LAN URL), and enter the 4-digit PIN. The QR code encodes only the URL, never the PIN.
3. Switch between Queue, Upcoming Events, Live Capture, Event Library, and Presets directly from your phone without leaving fullscreen HOI4.
4. Turn off LAN control or rotate the PIN when finished.

> **Security Note:** LAN remote control uses unencrypted local HTTP. Never enable it on public Wi-Fi, never port-forward it to the internet, and allow Windows Firewall only on **Private Networks**. The controller always resets to localhost-only mode on restart.

---

## 6. Publishing the Pure Mod to Your Own Steam Workshop Item

If you want friends to subscribe with one click via Steam Workshop:

1. Use ONLY the pure mod folder (`dist/workshop_mod/hoi4_event_prank/` or `mod/hoi4_event_prank/`). Never upload `HOI4EventPrank.exe`, `version.dll`, or `config.json` to Workshop.
2. In Paradox Launcher's Mod Tools, create a local mod entry, copy `common/`, `events/`, `gfx/`, `interface/`, and `localisation/` into it (preserving the launcher's descriptor metadata), and upload to Steam Workshop.
3. Share the Workshop link with friends. When testing your subscribed copy, disable the local copy in your playset so both are not active simultaneously.

> **Reminder:** Under [CC BY-NC-ND 4.0](../LICENSE), commercial use and redistributing modified versions or third-party modpacks/bundles containing this mod are prohibited without permission.

---

## 7. Troubleshooting & Clean Uninstallation

| Symptom | Check |
| --- | --- |
| Window does not open | Right-click the Windows system tray icon and choose **Open Control Panel**, or run `HOI4EventPrank.exe --headless` to inspect the bound local URL. |
| Status stays "Not Running" | Ensure `version.dll` is installed in the folder containing `hoi4.exe`, restart HOI4, and inspect `hoi4_event_prank.log` in the game folder. |
| Connected, but `Mod Token` not ready | Confirm the mod is enabled in the active Paradox Launcher playset and enter an actual campaign (tokens initialize on game load). |
| Phone cannot open LAN URL | Verify both devices are on the same private subnet, Wi-Fi client isolation is disabled, Windows Firewall allows Private networks, and LAN mode is enabled. |

### Clean Uninstall (Host)

1. Exit Hearts of Iron IV completely.
2. In the controller, open **One-Click Deploy** and click **Uninstall Host Bridge (`卸载房主桥接`)** — any previous `version.dll` backup is restored automatically.
3. Disable the mod in Paradox Launcher and delete `Documents\Paradox Interactive\Hearts of Iron IV\mod\hoi4_event_prank\` and `hoi4_event_prank.mod` (or unsubscribe on Steam).
4. Exit the controller from the system tray.
