# Initialize games

VitaShelf discovers installed Vita titles and browses games from RomM. Other platforms need their own launcher or emulator; VitaShelf does not install those for you.

## Installed Vita games

Open VitaShelf after installing a title. Games are discovered on startup and resume under **PS Vita**; press `X` to launch one. Discovery and cached artwork work offline.

The shared library holds up to 256 entries, prioritizing installed Vita titles. Enable [SteamGridDB](configure_steamgriddb.md) if you want additional covers.

## Games from RomM

1. [Connect and sync RomM](configure_romm.md).
2. Install the required platform launcher below.
3. Download a game from its library entry, then press `X` to launch it.
4. For paused downloads, press `X` to resume or `Square` to remove the queued item.

| Platform | Preparation | Download location |
| --- | --- | --- |
| PSP | Install Adrenaline. On first launch, confirm installation/enabling of the bundled `vitashelf.prx` if prompted; no extra VPK or bubble is needed. | `ux0:/pspemu/ISO/` |
| NDS | Install [DSVita](https://github.com/Grarak/DSVita) and its documented dependencies (`libshacccg.suprx`, `kubridge.skprx` 0.3.1+). Create `ux0:/data/dsvita/` **before downloading**. | `ux0:/data/dsvita/` |
| 3DS | Install [Azahar Vita](https://github.com/SaNch0sE/azahar-vita-mh4u). The default launcher is `AZAHARPSV`. | `ux0:/data/vitashelflauncher/downloads/romm/3ds/` |
| Dreamcast | Install Flycast Vita (`FLYCASTDC`) with `libshacccg.suprx`, `kubridge.skprx`, and `fd_fix.skprx` or `repatch_ex.skprx`. | `ux0:/data/vitashelflauncher/downloads/romm/dreamcast/` |

PSP supports `.iso` / `.cso`; a ZIP containing exactly one image is extracted and then removed. NDS does the same for a ZIP containing exactly one `.nds` ROM. 3DS launches single-file ROMs. Dreamcast supports single-file `.chd`, `.cdi`, `.gdi`, or `.cue`; multi-file disc sets must be downloaded outside the app and placed in Flycast's content folder.

## Launch settings

Default NDS, 3DS, and Dreamcast launch profiles are included; no INI override is needed for normal use. `launch_<platform>` entries override the installed launcher/title ID and optional core. Use the [example configuration](../config.example.ini) only if your setup needs a different profile.

## Browse and organize

- `Triangle`: switch between grid, list, and carousel; the view is saved.
- `SELECT`: open filters from the library or a platform page. Downloaded-only and hidden-game filters persist across platforms and restarts.
- `Square` inside a platform: favorite/unfavorite or hide/show a game. Hidden titles appear dimmed when shown; **Favourites** is the first library card.

## Transfer saves and states with RomM

For an installed RomM game launched through RetroArch, press **Square → Saves & states**.
The screen opens on **States**. Press **L/R** or tap a tab to switch between **Saves** (in-game progress) and **States** (emulator snapshots). Switching tabs refreshes that mode's list; it does not transfer game data. Tabs are locked during a transfer or confirmation dialog.

If another background task occupies the worker, opening or refreshing a tab retries automatically up to **five times, two seconds apart**. You can leave or switch tabs while waiting. If all attempts are exhausted, **Triangle** remains available to refresh manually and start a new retry cycle. Only starting a list refresh is retried—not failed network requests, uploads, or downloads.

### In-game saves

1. Save using the game's own save feature, then close RetroArch before transferring.
2. Switch to **Saves**. Select the RomM card and use D-pad left/right to choose a remote save, newest first.
3. Select the single local **In-game save** card. Press **X** to download into the game's `.srm` path, or **Square** to upload the local save.
4. Confirm the transfer as described below. Launch the same game and load progress through the game's own menu, not RetroArch's **Load State**.

This mode uses RomM's **Saves API** and supports raw, single-file RetroArch SRAM. Remote `.srm` and `.sav` files are candidates, **not proof of compatibility**: only pull a file whose game/version and raw save format match. No format conversion is performed. Known compressed containers are rejected; disable RetroArch save-file compression before using this mode. Memory cards, arcade save sets, RTC sidecars, PSP/Adrenaline, and standalone-emulator saves are not transferred.

The local file defaults to `<retroarch_root>/savefiles/<core-name>/<installed-ROM-stem>.srm`, following `savefile_directory`, `savefiles_in_content_dir`, save-file sorting, and core/content overrides. RetroArch defaults `sort_savefiles_enable` to true; an explicit false omits the core folder. A save pull replaces only this file, never a state slot. In-game saves do not have four numbered slots or snapshot previews. Nothing transfers automatically.

### Emulator states

1. Use the D-pad to select the RomM card, then left/right to browse remote states, newest first.
2. Select one of the four local RetroArch slots, **0–3**.
3. Press **X** to download the selected remote state into that slot, or **Square** to upload that slot. Confirm the transfer as described below.
4. Launch the game and use RetroArch's **Load State** on the downloaded slot. To upload new progress, create a state in one of these slots in RetroArch, close the emulator, then return to VitaShelf.

**Triangle** refreshes the list and local files. Tapping a local slot only selects it; use the footer buttons to transfer. Dates and previews are shown when available. Only the newest 32 remote entries are retained in the picker; a `+` indicates additional entries. Unsupported/missing previews use a placeholder.

### Confirm a transfer

- Downloads ask for **Confirm**, with **Cancel** selected initially.
- Uploads offer **Overwrite** (selected initially) and **New copy** when the selected remote entry can be replaced. The newest entry is selected by default; browse the RomM card first to target a different entry. The dialog shows the file that **Overwrite** will replace. Press **X** to execute the highlighted choice, or **Circle** to cancel.
- Without a replaceable entry, uploads ask for **Confirm** to create a new copy, with **Cancel** selected initially. Missing remote files and states from a different core cannot be overwritten; raw `.srm`/`.sav` saves can be overwritten regardless of emulator metadata.

The launcher reads `ux0:data/retroarch/retroarch.cfg`, including mode-specific directory sorting and core/content overrides. If RetroArch is elsewhere, set `retroarch_root` in VitaShelf's configuration. Unsupported profiles, playlist/multi-disc paths, includes, and ambiguous paths are refused rather than writing to a guessed location.

Use the same ROM and compatible core builds on every device. A matching core name is **not** proof of cross-device state compatibility. Downloads warn about different or unknown cores before confirmation. The emulator still creates/loads states; VitaShelf transfers their bytes without converting formats. Previews require a supported PNG (at most 512×512).

### Transfer safety

Both modes stage downloads and check the game, server, screen generation, and mode before replacing local data. If replacement cannot be rolled back, `.vp-recovery` files preserve the old data; recover these in VitaShell before retrying. **New copy** uploads use unique timestamped names. **Overwrite** replaces the selected entry's bytes in place, retaining its file name and emulator metadata; it does not preserve the previous remote content. Uploads are never automatically retried. If a request fails after reaching the server, **refresh before retrying** to check whether the new copy or overwrite was accepted. Actual RomM-server and cross-device loading validation remain an end-to-end check for your setup.

Launch failed? See [Problems and debugging](problems_debugging.md).
