# Application icon

`sources/vitashelf_playstation.png` is the original user-supplied artwork,
received as `assets/vitashelf_playstation.png`. Its authorship and license were
not specified; no new ownership or license claim is made here.

Original SHA-256:
`43b8694844503e817bf6bb8a41c57758e055574e5cafebbd350f32b03ea81547`

`icon0.png` is the packaged application icon at `sce_sys/icon0.png`. It was
generated with Pillow by resizing the 683x671 RGBA source to 128x126 using Lanczos,
centering it on a transparent 128x128 canvas, and quantizing to a 256-color,
8-bit indexed PNG with alpha (FASTOCTREE). The artwork is not cropped or stretched.
The original source is retained for future edits but is not included in the VPK.

# LiveArea startup and background art

`sources/startup.png` and `sources/bg.png` are the updated user-supplied artwork.
Their authorship and licenses were not specified; no new ownership or license
claim is made here.

Retained source SHA-256 values:
- `sources/startup.png`: `fe2b2836327d98d15d06cce55fc0a54b1d353a440b487ff62907ced2482558e2`
- `sources/bg.png`: `9acca79b7a23fdc0f8239001afa288efe902c0ac296e9d5d803d072007c9b5da`

`startup.png` (280x158) and `bg0.png` (840x500) were generated with Pillow by
center-cropping each source to the LiveArea aspect ratio, resizing with Lanczos,
and quantizing to a 256-color, 8-bit indexed PNG. Each is packaged at
`sce_sys/livearea/contents/` alongside `template.xml`. `template.xml` uses the
`psmobile` style so the startup gate is aligned to the right instead of centered.
The sources are retained for future edits but are not included in the VPK.
