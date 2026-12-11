# Third-party components

- Pinstant SDK: MIT, pinned Git submodule pinstant-sdk. SDK packaging includes
  its own notices. Diagnostic UI uses the SDK's Plus Jakarta Sans font, SIL OFL
  1.1; pinstant-sdk/games/fonts/OFL.txt is packaged.
- bflat 8.0.2 compiler and binary runtime distribution: MIT release, SHA-256
  checked by tools/setup.py. Its MIT licence and third-party notices are included.
  This is an isolated bootstrap/audit dependency, not a production KNI decision.
- bflat SOURCE reference submodule: AGPL-3.0-or-later. It is not modified or
  copied into the project's own source. The MIT binary release is the compiler
  input. Do not copy source runtime code into a differently licensed port.
- dotnet/runtime SOURCE reference submodule: see its LICENSE.TXT and notices
  (MIT with third-party components). It is pinned for source investigation and
  has not been compiled into this bootstrap.
- Host acceptance tests use the installed .NET 10 runtime; the NativeAOT host
  build pins .NET 10.0.15 through NuGet. Host executables are ignored outputs.

Project-owned platform code is MIT; games retain their own declared licences. The Fissure game and assets are not included here. A real
runtime port must review the licences/notices of its exact selected source
revision and dependencies before any distribution.

Mesa source is pinned as vendor/mesa (upstream mirrored by chaotic-cx). Its
licences/notices remain with the source; V3DV and the touched Meson files are MIT.
graphics/mesa-patches contains isolated build-profile and buffer-transport
patches. graphics/mesa-native is original MIT transport code using Mesa's DRM
structure declarations and the pinned SDK helper. Linux reference
driver binaries are ignored build outputs and are not shipped in the diagnostic
package. ARM64 reference libdrm is fetched from Mesa's hash-checked wrap; it is
also a reference-build dependency, not a Pinstant runtime implementation.


`vendor/willems-shadowmapping` retains an unmodified MIT reference subset of
Sascha Willems' Vulkan sample, pinned with per-file hashes in SOURCE.json.
Vulkan Courtyard adapts its two-pass renderer and shadow shaders. Its geometry
and surface textures are original procedural assets; upstream models/textures
are not redistributed. A raster DejaVu Sans atlas is covered by the bundled
FONT-LICENSE. The SDK packages the static native driver's Mesa/Khronos notices.
