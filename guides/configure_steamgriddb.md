# Configure SteamGridDB

SteamGridDB finds covers for installed Vita games and ROMs in your configured local folders, such as `gba=ux0:roms/gba`. Sync uses the games already in your library. It skips RomM entries, including RomM downloads recognized in a shared folder.

## Sync covers

1. Check that [Image Service](configure_image_service.md) connects successfully.
2. Get an API key from your [SteamGridDB preferences](https://www.steamgriddb.com/profile/preferences/api).
3. Open **Settings → Integrations → SteamGridDB** and enter the key.
4. Select **Test connection**, then **Sync covers**.

**Expected result:** unambiguous matches gain cached covers. Matches are remembered by Vita title ID or local ROM path. Missing or ambiguous matches keep their fallback artwork.

## What the setting does

`steamgriddb_api_key` authorizes searches against SteamGridDB. It is separate from RomM pairing and image-service authentication. The UI masks it, but the saved configuration still contains it: keep the file private.

Covers already cached on the Vita remain available offline.

**Next:** [Browse your games](initialize_games.md). Failures: [Problems and debugging](problems_debugging.md).
