# Land of the Dead VR

An experimental OpenXR mod for *Land of the Dead: Road to Fiddler's Green*
on Windows. The mod uses the game's native UE2 camera, skeletal arms and
inventory for tracked gameplay, controller aiming, weapon selection and
gesture melee. Menus and cinematics use a floating panel.

Gameplay stereo pairs consecutive game frames, so fast motion can differ
between the eyes. Developer checks with synthetic poses covered aim alignment,
reloads, melee and one level interaction. Physical comfort, headset
performance and full campaign compatibility still need testing.

Support development on Boosty with a **[one-time donation](https://boosty.to/andreystashev/donate)** (no subscription required) or a [monthly subscription](https://boosty.to/andreystashev).

## Build and run

On 64-bit Windows, install LLVM-MinGW (tested with 20261006 UCRT). The build
and offline tests can run without the game or a headset. The shader test uses
Direct3D 11 or its WARP software fallback.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Build-Prototype.ps1 -Toolchain '<LLVM-MinGW directory>'
```

Open `build/VR-Settings.cmd` and select `System/LOTD.exe` from your game
installation. The launcher checks the specific supported versions of
`LOTD.exe`, `Core.dll`, `Engine.dll` and `D3DDrv.dll`. The default headset
connection uses the system OpenXR runtime. Use `-OutputDirectory` to
build under a different directory.

During gameplay, use the left stick to move and the right stick to turn.
Click the right stick to recenter. Hold right grip to open the weapon wheel,
select with the stick and release grip to equip. See the
[controller guide](docs/CONTROLS.md) for both wheel modes and the menu pointer.

## Development

[Build layout and offline tests](docs/DEVELOPMENT.md) |
[Native rig research](docs/NATIVE-RIG-NOTES.md)

Project code is available under the [MIT license](LICENSE).
[Third-party notices](THIRD_PARTY_NOTICES.md) cover the vendored dependencies.
