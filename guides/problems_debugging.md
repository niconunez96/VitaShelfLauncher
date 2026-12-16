# Problems and debugging

Start with the symptom below. Detailed TLS capture is optional and should be enabled only for a short investigation.

## Quick fixes

| Problem | Check first |
| --- | --- |
| RomM will not connect | Check Wi-Fi, the server URL/port, and whether that address is reachable from the Vita. Pair again if access was revoked. [RomM setup](configure_romm.md). |
| Image Service will not connect | Use the intended hostname and exposed port. Its `/health` must return HTTP `200` and `ok`; official-service authentication can still fail afterward. [Image setup](configure_image_service.md). |
| Covers do not change | Test Image Service and SteamGridDB, then sync covers. Ambiguous matches intentionally keep the installed icon. |
| PSP launch/plugin installation fails | Check Adrenaline and `ux0:data/vitashelflauncher/psp-plugin.log`. The screen includes the Vita error code. |
| NDS download does not start | Create `ux0:/data/dsvita/` and verify the emulator/dependencies. |
| 3DS or Dreamcast will not launch | Install the correct launcher and use a supported single-file ROM. [Game preparation](initialize_games.md). |
| A title is missing | Check hidden/downloaded-only filters. The library has a 256-entry limit; installed Vita titles take priority. |

## Native saves or snapshots do not transfer

**Save and close the game first.** Keep a backup before replacing progress, and match the ROM and emulator version on both devices. VitaShelf does not convert save or snapshot formats.

| Symptom | Check |
| --- | --- |
| No **Saves & states** action | The installed game's effective launch profile must support at least one mode. Unsupported profiles are hidden; a missing save alone does not hide the action. |
| A tab says it is unsupported | Use the supported tab. Refresh, touch, and transfer controls are unavailable for the unsupported mode. |
| DSVita save appears empty | Check `<dsvita_root>/saves/<full-ROM-filename>.sav`, including the ROM extension (`Game.nds.sav`). Do not substitute a `savestates/Game-N.sav` snapshot: it has a different format. |
| Azahar identity/path error | Use a supported single-file ROM with a resolvable title identity and the correct emulator root. The launcher refuses to guess a title or unrelated extra-data directory. This is not the same as no local progress. |
| Azahar remote save rejected | Use this title's validated save ZIP, including data, sibling format metadata, and ROM-resolvable extra data. A raw SRAM file or whole-emulator archive is not supported. |
| Native snapshot marked incompatible | Check the native extension and emulator metadata. Matching emulator names still require compatible versions; unknown or different emulators cannot be forced through. |
| Snapshot number is not visible | Native snapshots are paged four at a time. Move left/right across a local-page edge or tap a page arrow. Labels show actual slot numbers. RetroArch remains slots 0–3. |

If a transfer reports a replacement/recovery error, **do not retry immediately**. Close the game, preserve `.vp-recovery` files or directories, and restore the original targets in VitaShell before retrying. Azahar replacements cover the title's main save and any included extra data together; do not restore only half of a recovery set. Never delete a recovery copy until the game loads the expected progress.

If an upload's outcome is unknown, refresh RomM before submitting again; the server may already have accepted it. Transfers are not automatically retried. See [native paths and transfer steps](initialize_games.md#transfer-saves-and-states-with-romm).

## A downloaded RetroArch state appears in several slots

Slots 0–3 use separate files: `<game>.state`, `<game>.state1`,
`<game>.state2`, and `<game>.state3`, with matching `.png` previews.
Affected older builds can create `<game>.statezu`, causing slots 1–3 to refer
to the same file instead of separate states.

Use a build containing the slot filename fix. Existing `.statezu` files and
their previews are left untouched, not migrated automatically. Back them up
before making manual changes; if the desired copy is still on RomM, download
it into the intended slot again after updating.

## Read the connection log

Run **Test connection**, then open `ux0:data/vitashelflauncher/network.log` in VitaShell. Logging needs writable storage and a build containing these diagnostics.

| Record / field | Meaning |
| --- | --- |
| `health-start`, `health-ok`, `health-failed` | The image health test and its result. |
| `service-http`, `challenge`, `session` | Transport result for a health/service request or authentication step. |
| `curl`, `http`, `truncated` | Transfer error, HTTP status, and oversized-response indicator. `http=0` means no HTTP response was received. |
| `auth-ok`, `auth-cached`, `auth-failed` | Session established, reused, or not obtained. A successful health check alone does not prove authentication worked. |
| `curl_version`, `ssl_version`, `tls_detail`, `reason` | Runtime versions and recognized TLS error details. `unavailable` means the detail was absent or not recognized. |
| `openssl_error_present` | Distinguishes an extracted zero error code from no extracted code; neither proves success. |
| `errorbuffer_nonempty`, `errorbuffer_result` | Whether curl supplied detail and accepted its buffer (`result=0`). |
| `rng_ready` | OpenSSL RNG readiness before the request (`1` ready). Never work around failure with predictable randomness. |
| `os_errno`, `os_errno_result`, `trace_result` | Saved socket error and diagnostic setup/query results; zero socket error does not prove TLS succeeded. |
| `event=http-perf` | Opt-in timing and reuse records. See [Measure connection reuse](#measure-connection-reuse). |

`curl=35` means TLS negotiation failed; it does not identify the cause by itself. Use a current build: a missing SNI hostname in older builds was resolved by the Vita IPv4 parser compatibility fix. Do not disable certificate or hostname verification.

## Measure connection reuse

`http_debug=1` records timing and connection reuse for cover requests. It is off by default. Close VitaShelf and edit `ux0:data/vitashelflauncher/config.ini`:

```ini
http_debug=1
```

1. Relaunch, delete `ux0:data/vitashelflauncher/cache/covers/`, and run **Test connection** once so authentication is warm.
2. Run **Sync metadata** and wait for the completion toast.
3. Open `network.log` and compare the first `stage=source` record with later ones.
4. Close the app, set `http_debug=0`, and relaunch.

| Field | Meaning |
| --- | --- |
| `stage=source`, `stage=transform` | RomM source download and Image Service transform request. |
| `seq` | Request order within one app session. |
| `shared=1` | The curl handle came from the shared connection cache. |
| `reused=1` | Connect and TLS times were ~0 ms, so the connection was reused. |
| `total_ms`, `connect_ms`, `tls_ms` | Request wall time, TCP connect, and TLS handshake. |
| `bytes`, `curl`, `http` | Payload size, curl result, and HTTP status. No URLs or tokens are logged. |
| `stage=sync-start`, `stage=sync-end` | Job boundaries; `elapsed_ms`, `total`, `ready`, `failed` summarize the run. |

The first request normally shows `shared=1 reused=0`; later requests should show `reused=1`. Repeated `stage=challenge` or `stage=session` means authentication is not cached, which is separate from connection reuse.

## Capture TLS details

Close VitaShelf and edit `ux0:data/vitashelflauncher/config.ini`:

```ini
tls_debug=1
tls12=0
```

| Setting | What it does |
| --- | --- |
| `tls_debug=1` | Captures original curl text and the first complete outgoing ClientHello per request. Default: `0` (off). |
| `tls12=1` | Diagnostic comparison restricted to TLS 1.2, with verification still enabled. `0` restores normal negotiation. Not a general connection fix. |

1. Relaunch and run **Test connection** once.
2. Inspect these files in `ux0:data/vitashelflauncher/`:
   - `tls-debug.log`: original curl text, capped at 4096 bytes per message.
   - `tls-clienthello.log`: initial ClientHello hex, capped at 16 KiB per message; requires backend callback support.
3. Close the app, set both switches to `0`, and relaunch.
4. Delete private captures when no longer needed. Disabling capture does not erase them; logs can grow while enabled.

Only the exact INI value `1` enables any switch. Saves preserve all three settings; the old `.enabled` marker files are ignored. RomM requests are not affected by the TLS switches.

**Keep logs private.** Raw text can contain URLs, addresses, and paths. ClientHello data can contain SNI hostnames, random/session identifiers, and resumption tickets. These captures exclude HTTP headers/bodies and TLS private keys, but still need inspection before sharing. Older RomM records in `network.log` may contain response bodies or URLs too. Never share the real `config.ini` or API tokens.

## PSP-specific logs

`ms0:` is Adrenaline's alias, not a VitaShell folder. Check `ux0:/pspemu/seplugins/` for `vitashelf.prx`; Adrenaline 8.x can use EPI entries in `plugins.txt`.

The boot request and runtime log are under `ux0:/pspemu/VitaShelfLauncher/` (inside Adrenaline: `ms0:/VitaShelfLauncher/`). Installation failures use the separate `psp-plugin.log` path above.

## Report a problem

Include the app version, reproduction steps, expected/actual result, and only the relevant redacted log lines. **Settings → About** shows the version, free space, storage paths, and server sync details. A computer reaching the server does not prove the Vita can reach it.

[Back to setup guides](../README.md#setup-guides)
