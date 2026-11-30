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

## Transfer savestates with RomM

For an installed RomM game launched through RetroArch, press **Square → Savestate sync**.
This uses RomM's **States**, not the **Saves / autosave** slot. Nothing uploads or downloads a state automatically.

1. Use the D-pad to select the RomM card, then left/right to browse remote states, newest first.
2. Select one of the four local RetroArch slots, **0–3**.
3. Press **Square** to download the selected remote state into that slot, or **X** to upload that slot as a new remote copy. Choose **Confirm** in the dialog; **Cancel** is selected initially.
4. Launch the game and use RetroArch's **Load State** on the downloaded slot. To upload new progress, create a state in one of these slots in RetroArch, close the emulator, then return to VitaShelf.

**Triangle** refreshes the list and local files. Tapping a local slot only selects it; use the footer buttons to transfer. Dates and previews are shown when available. Only the newest 32 remote entries are retained in the picker; a `+` indicates additional entries. Unsupported/missing previews use a placeholder.

The launcher reads `ux0:data/retroarch/retroarch.cfg`, including state-directory sorting and core/content overrides. If RetroArch is elsewhere, set `retroarch_root` in VitaShelf's configuration. Unsupported profiles, playlist/multi-disc paths, includes, and ambiguous paths are refused rather than writing to a guessed location. Standalone emulators are not supported by this initial implementation.

Use the same ROM and compatible core builds on every device. A matching core name is **not** proof of cross-device state compatibility. Known core mismatches cannot be downloaded; missing core metadata is explicitly warned about before confirmation. The emulator still creates/loads states; VitaShelf transfers their bytes without converting formats. Previews require a supported PNG (at most 512×512).

Downloads are staged before replacing a local slot. If replacement cannot be rolled back, `.vp-recovery` files preserve the old data; recover these in VitaShell before retrying. Uploads never intentionally replace/delete remote entries and are never automatically retried. If a request fails after reaching the server, **refresh before retrying** to check whether the new copy already exists. Actual RomM-server and cross-device loading validation remain an end-to-end check for your setup.

Launch failed? See [Problems and debugging](problems_debugging.md).
