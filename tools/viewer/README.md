# MSL Viewer

Browser viewer for `MSLTRACE1` files and live WASM play.

All shell commands below are meant to be run from the repository root. Paths in
commands are repository-root relative unless stated otherwise.

## Build

Prerequisites:

- Emscripten (`emcc`) on `PATH` for WASM export of the sim
- extracted simulator data; defaults to repository-root `data/`, or set `MSL_DATA_DIR`
- network access on first build to install Slippi viewer npm dependencies
- network access on first build to fetch character display assets from Slippi Lab,
  unless `refs/slippilab` (see `refs/README.md`) is checked out locally, in which
  case the zips are copied from there instead

```bash
cd /path/to/melee-sim-light
make viewer-build
```

Build the full registry data root before building:

```bash
uv run python -m tools.data.extract --iso /path/to/SSBM.iso
```

`make viewer-build` writes a self-contained browser asset tree under
repository-root `build/viewer`. The WASM output bundles only the simulator data
files required by the live viewer, staged from `MSL_DATA_DIR` or repository-root
`data/`. Character display zips are copied from a local `refs/slippilab`
checkout if present, otherwise downloaded from Slippi Lab; either way they land
in repository-root `build/cache/viewer-zips/` and are reused on later builds
after checksum verification.

## Run

```bash
make viewer
```

Open:

```text
http://127.0.0.1:8001/tools/viewer/
```

The viewer opens `*.msltrace.json` files. The `Live Play` link opens the same
local server's interactive sim page with keyboard/controller input and trace
export.

Use `OPEN=0` to skip opening the browser:

```bash
make viewer OPEN=0
```

## Trace Format

`MSLTRACE1` is documented in `tools/viewer/TRACE_FORMAT.md`. It is compact JSON
with sparse-delta frame, input, and item streams. Live viewer export,
and downstream users should write this format rather than the renderer's
internal replay shape.

## Optional video export

`export_video.mjs` renders saved traces through the existing viewer and writes
silent 1280×720 H.264 MP4s at 60 fps. Each simulation frame is rendered once;
the opening frame holds for 0.5 seconds and the final frame for one second.
Use optional `metadata.presentation` fields `label`, `title`, `subtitle` and a
`facts` dictionary for the information panel.

Requires Node 20+, FFmpeg on `PATH`, the `playwright` Node package, and Chromium.
Playwright can be installed separately from the viewer build:

```bash
npm install --prefix "$HOME/.local/share/msl-video-export" playwright
export NODE_PATH="$HOME/.local/share/msl-video-export/node_modules"
"$HOME/.local/share/msl-video-export/node_modules/.bin/playwright" install chromium

node tools/viewer/export_video.mjs --output-dir reports/triage/videos \
  /path/to/first.msltrace.json /path/to/second.msltrace.json
```

Use `--browser-path /usr/bin/google-chrome` for an existing Chrome installation,
or `--viewer-root /path/to/built/viewer` for assets outside `build/viewer`.
The exporter starts and closes its own loopback server and headless browser;
it does not alter open viewer tabs or rerun the simulator. Existing MP4s are
rejected before rendering. Each video also receives a poster and a `.video.json`
record with the source hash, frame count and timing.
