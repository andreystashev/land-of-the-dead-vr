# Development

- `src/` contains the x86 D3D8 and UE2 adapter, x64 OpenXR host, and settings app.
  The `ffvr_` files contain code derived from Freedom Fighters VR.
- `tests/` contains offline C++ tests. The build runs the logic tests and a
  D3D11 fixture that checks original pixels, FSR and output formats.
- `profiles/lotdvr.ini` is the tracked default. The build creates a user
  copy in its output directory and preserves it on subsequent builds.
  If an output directory has an older `ffvr.ini`, the build uses it to
  initialize `lotdvr.ini`.
- `scripts/` contains the launcher commands copied into the build directory.
- `shaders/` contains runtime shaders and the license for the AMD headers.
- `tools/` contains offline log analyzers. Run, for example,
  `python tools/analyze-controls.py build` from the repository root.

`LOTDVRLauncher.exe` starts the supported game and loads `LOTDVRProbe.dll`.
`LOTDVRHost.exe` consumes captured frames and publishes headset and controller
poses. The host and probe use PID-scoped IPC. The adapter publishes context and
stereo metadata independently of the input mapping.

The host log is `LOTDVRHost.log`. Native events are in `LOTDVR.trace.jsonl`.
Use the smallest relevant excerpts when reporting an issue. Include the game
and runtime versions, what you did, and what you expected to happen.
