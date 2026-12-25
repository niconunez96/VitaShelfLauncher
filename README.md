# VitaShelf Launcher

A homebrew launcher for PS Vita/PSTV. Browse installed Vita games and your personal [RomM](https://romm.app/) library in one place.

> VitaShelf does not include games, emulators, or a RomM server. Use only software you are entitled to use.

## Screenshots

Screenshots captured in Vita3K.

### Library

![VitaShelf library synchronized with RomM](docs/images/vitashelf-home.png)

### Game views

| Grid | List | Carousel |
| --- | --- | --- |
| ![Grid view](docs/images/vitashelf-roms-grid.png) | ![List view](docs/images/vitashelf-roms-list.png) | ![Carousel view](docs/images/vitashelf-roms-carousel.png) |

### Game information

Tap the information icon at the top-right of a game cover to see its available
RomM metadata: size, genre, players, release year, region, and language. In list
view, use the icon on the large selected-game cover. Tap again or press Circle to
close; scrolling or changing views also closes the popover. Information is saved
with the catalog for offline use; sync RomM again to populate older catalogs.
Missing fields are omitted. Sizes use decimal KB/MB/GB. Playtime is not tracked.
Cover taps select games but never download or launch them. Press the physical
`X` button or tap the download/play action in the bottom bar to activate the
selected game.

### Hide platforms

In the Library platform view, select a console and press **Square → Hide platform**
(or tap **Options** in the bottom bar). Its games are also hidden from Favorites;
no games are deleted. The choice persists across restarts.
To restore a platform, open **Select → Show hidden games**, select the platform,
then choose **Square → Show platform**.

### RomM connection

![RomM connection settings](docs/images/vitashelf-romm-connection.png)

## Install

**Required:** a homebrew-enabled PS Vita/PSTV with [VitaShell](https://github.com/TheOfficialFloW/VitaShell).

1. Download `vitashelflauncher.vpk` from the [latest release](https://github.com/niconunez96/VitaShelfLauncher/releases/latest).
2. Transfer the VPK to any folder in `ux0:` using VitaShell over USB or FTP.
3. Select the VPK in VitaShell, press `X`, and confirm installation.
4. Open **VitaShelf Launcher** from LiveArea.

### Updating on the Vita

Official releases check GitHub in the background at launch. When an update appears, use Up/Down to read the notes. Press `X` on **Accept** to download, verify, install and restart. Select **Skip** or press `Circle` to continue until the next launch. You can also tap either button. Offline launches proceed normally.

To check again after skipping, open **Settings → About → Check for updates**. If you're already up to date, a notification confirms it.

If you're on v0.25.1 or earlier, install the first release with this fix through VitaShell. Future updates use a temporary **VitaShelf Updater** bubble so the launcher can close before being replaced. Let it restart automatically. Local builds without a release tag skip the check.

## Language / Idioma

In **Settings → Language**, choose **Español** or **English** with the directional pad and `X`, or tap the option; the choice saves automatically. If no language is configured, the app shows a full-screen selector before the library on first launch.

En **Ajustes → Idioma**, elegí **Español** o **English** con la cruceta y `X`, o tocá la opción; el cambio se guarda automáticamente. Si no hay un idioma configurado, la app muestra un selector a pantalla completa antes de la biblioteca en el primer inicio.

## Setup guides

| I want to… | Guide |
| --- | --- |
| Connect my server and sync its catalog | [Configure RomM](guides/configure_romm.md) |
| Set up the shared artwork service | [Configure Image Service](guides/configure_image_service.md) |
| Find covers for installed Vita games | [Configure SteamGridDB](guides/configure_steamgriddb.md) |
| Discover, download, and launch games | [Initialize games](guides/initialize_games.md) |
| Change the wallpaper, text, or game view | [Customize appearance](guides/customize_appearance.md) |
| Fix a connection or launch problem | [Problems and debugging](guides/problems_debugging.md) |

## Contribute and license

Contributors: [Development guide](DEVELOPMENT.md). AI agents: [agents.md](agents.md).

Licensed under [GPL-3.0](LICENSE). Third-party notices are included in [artwork assets](assets/blueglass/) and [PSP assets](assets/bin/psp/).
