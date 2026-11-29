# Native camera and skeletal rig

The adapter targets the fingerprinted Unreal Engine 2 build listed in
`scripts/Start-VR.ps1`. Its camera, reflection, skeleton layout and trace
result structures are specific to that build.

- `src/ffvr_native_camera.cpp` adapts the player view and routes the weapon
  pass through the same frozen eye pose. The engine calls
  `PlayerCalcView` both for the world and from `UCanvas::DrawActor`.
- `src/lotd_rig.cpp` uses the native skeleton. The rig measures the wrist
  and grip basis from the reference skeleton, anchors the forearms to
  body-relative shoulder positions and applies inverse kinematics.
  `SetBoneDirection` with `Space=1` sets the bone world direction.
- `src/lotd_pair_anchor.hpp` holds the native base camera across the two eye
  frames. Each pair also uses one headset, hand and turn sample. Simulation
  continues between the two frames.
- The weapon path uses grip pose for placement and calibrated aim pose for
  firearms. Reloads and trigger melee preserve the game's animation cycle.
  `src/lotd_inventory.cpp` reads the inventory and requests native weapon
  selection.
- `src/lotd_video.cpp` publishes mono Bink frames alongside normal
  decoding. The host presents menus and cinematics on its quad layer.

The tested engine stores the mesh at actor offset `0xd0`, with its reference
skeleton at mesh offset `0x1dc`. Reference bones have a 64-byte stride and
parent index at offset 52. The tested `FCheckResult` is 48 bytes. Keep the
startup fingerprint checks enabled when working with these layouts.

UEViewer and UELib were used as references for skeletal data and package
format research. [UEViewer mesh definitions](https://github.com/gildor2/UEViewer/blob/master/Unreal/UnrealMesh/UnMesh2.h) |
[UELib](https://github.com/EliotVU/Unreal-Library)

OpenXR defines the grip and aim pose conventions used by the rig.
[OpenXR pose identifiers](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html#semantic-paths-standard-pose-identifiers)
