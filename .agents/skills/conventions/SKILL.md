---
name: vitashelf-conventions
description: "Use when preparing commits or PR titles, editing C code, configuration, assets, themes, or maintaining repository hygiene."
---

# Conventions guide

## Commits and squash merges

Check `git branch --show-current` before committing.

- On `main`, require `PATCH: summary`, `MINOR: summary`, or `MAJOR: summary`. A scope is optional, e.g. `PATCH(ci): fix the release build`.
- On feature branches, any subject is valid. Prefer `fix: ...` or `feat: ...` when appropriate.
- Use the release format for PR titles and preserve it as the squash commit subject on `main`.

## Code and packaging

- Follow the style and naming of the file being changed; compile with warnings as errors.
- Keep configuration backward compatible and do not commit real `config.ini` files or credentials.
- Update packaged-resource declarations in `CMakeLists.txt` when adding a runtime Vita asset.
- Build target artifacts with `./scripts/build-vpk-local.sh --clean`; it defaults to the local VitaSDK at `~/.local/vitasdk` and accepts `VITASDK` for another location.
- If the local VitaSDK is unavailable, fall back to `./scripts/build-vpk.sh --clean`, which builds the VPK inside the Docker VitaSDK image and needs no host install; `VITASDK_IMAGE` selects the image and Docker must be available.
- Preserve third-party licenses and provenance alongside shipped assets.
- Keep generated output, IDE state, local captures, and task notes out of Git.
