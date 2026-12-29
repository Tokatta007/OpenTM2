# Android port for upstream review

Base tag v1.1.36 (158240b984a258caca9d2e7244296e56d1e4cedf).

This is a source proposal. The existing v1.1.36 Windows release rejects
the Android candidate. The regular build derives its simulation ID from
source, build options, dependencies and game inputs. Both the ID and the
layout must agree. A previous Windows and ARM64 test pair played together.
That result only covers the test pair.

## App switch during online play

While hosting or joined, an Android pause keeps the normal game and
network loop polling for up to 20 seconds. It sends neutral player
inputs, disables the microphone and uses the existing background audio
and display handling. Offline pause and host timeouts stay unchanged.
On a physical device, check a 10-second app switch during a match and
a lobby, including voice chat, return video and controller behavior.
Android may still suspend the process or drop network access.

## Native build

Initialize the pinned submodules and follow the project's hybrid build
instructions. CMake reapplies patches to PSY-Z and SDL during configuration.
Keep local edits out of those submodules. Use the same authoritative hybrid
output on every platform, including TM2_SOURCE_PORT.EXE, TM2_SOURCE_PORT.json,
and the full TM2_SOURCE_PORT directory with the inventory, address map,
rollback regions and section data. No disc or hybrid data is distributed here.

Use Ninja, RelWithDebInfo and the existing tm2pc target. Set TM2_EXE,
TM2_PORT_JSON, TM2_INVENTORY and TM2_ADDRMAP to the corresponding files.
For Android use NDK r27d's build/cmake/android.toolchain.cmake with
ANDROID_ABI=arm64-v8a, ANDROID_PLATFORM=android-28 and
ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON. Disable SDL_EXAMPLES and SDL_TEST_LIBRARY.

TM2_CROSSPLAY_PAIR=ON on BOTH targets is for a separate Windows x64
(llvm-mingw) and Android test pair only. It records both toolchains' flags.
For official support, agree on a shared release configuration covering
all supported platforms, preserve the simulation checks and build all
clients from one release commit and one hybrid input set. Compare generated
simulation IDs, rollback layouts, sections and tables before testing play
and reconnects on all clients. Publish only after synchronized matches pass.

## Android package

On Windows set JAVA_HOME to JDK 17, ANDROID_SDK_ROOT to an SDK with
platform 35 and build-tools 35.0.0, and ANDROID_NDK_HOME to NDK r27d.
From the repository root run python android/assemble.py <arm-build-dir>.
This proposed helper uses the patched SDL Java sources with a 16 MiB
SDL thread stack. It assembles libmain.so, libSDL3.so, runtime assets,
notices and a SHA-256 asset index. The result is unsigned. The helper
has not been tested in upstream CI. No personal mod packs are included.

Review the application ID and version values before release. Sign with the
maintainer's own key and verify the APK with apksigner. A different key
cannot upgrade an existing test install with the same application ID.
The exported updater checks the official GitHub releases only. Use an
OpenTM2-prefixed arm64 APK name and increment the Android versionCode.
Players supply their own disc files.
