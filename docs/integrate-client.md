<!-- SPDX-License-Identifier: MIT -->
# Integrate the platform layer into your client

How to build a game client of the classic engine family on macOS and Linux with the m2native platform layer (`Platform.h`: window, events,
clock, paths, settings, sockets, worker thread). Every step has four parts: what it does, where in your source it goes, how
(a call into the layer), and a check.

## Current status

- **No client reference patch exists.** The server side has a reference adaptation (`reference/2.2.16/`). For the client
  there is no public C++ client source for any version this project can base a patch on; the public client update of the
  2.2.16 line contains executables and packs only. Nothing in this guide was applied to a foreign client source. The steps
  come from the M2MP client, where the same integration points were made by hand, and are written so that you can repeat
  them in another source. Treat every "Check" as unproven for your tree until you have run it.
- **What is in `client-native/`:** the platform layer (`platform/`), the Windows compatibility headers (`wincompat/`),
  the render layer with the Direct3D 9 bridge and the uber-shader (`render/`), the sound engine (`audio/`) and the tree
  runtime for converted SpeedTree files (`trees/`). All of it is code of this project under the MIT licence.
- **What you bring:** your client source, and for trees your own copy of the SpeedTreeRT 1.x SDK (`SpeedTreeRT.h`, and
  on Windows `SpeedTreeRT.lib` and `SpeedTreeRT.dll`). Granny and SpeedTree are proprietary; nothing of them is in this
  repository. Models use OpenGr2ndma instead of Granny (step EC9).
- **Free libraries** (SDL3, miniaudio, Ogg Opus, stb, libsodium, OpenGr2ndma, FreeType, HarfBuzz) come from
  `tools/fetch_deps.py`, which pins each version and SHA-256 in `third_party/deps.tsv`.
- Windows is covered by the Win32 backend of the layer; macOS and Linux use the SDL3 backend.

## Prerequisites

| Need | Detail |
|---|---|
| Graphics | Direct3D 9. Clients on Direct3D 8 are not supported: there is no bridge for them. |
| Scripts | Python 2.7 embedded in the client. Clients on Python 2.2 are not supported. |
| Language | C++17 or later for the layer (C++20 in the M2MP client); SDL3 for the SDL3 backend; `stb_image.h` on the include path of the platform target (CMake: `M2N_STB_INCLUDE_DIR`). The layer and the headers are in `client-native/` (`platform/`, `wincompat/`); its `CMakeLists.txt` builds the targets `m2native::platform` and `m2native::wincompat` and documents its inputs. |
| Windows types | On macOS and Linux the client's `windows.h` and DirectX includes are answered by the compatibility headers in `client-native/wincompat/include`, placed first on the include path of every target that needs them (CMake: link `m2native::wincompat`). Its `d3dx9.h` declares only the few D3DX names outside the maths (filters, buffer and mesh interfaces, `D3DXGetFVFVertexSize`, `D3DXLoadSurfaceFromSurface`); the maths types (`D3DXVECTOR3`, `D3DXMATRIX`, ...) come from your own maths header, which defines `__D3DX9MATH_H__` and is included first or reachable as `<d3dx9math.h>`. No DirectX SDK header is needed outside Windows. |
| Free libraries | `python3 tools/fetch_deps.py --dest deps`, then pass `M2N_MINIAUDIO_DIR=deps/miniaudio`, `M2N_XIPH_DIR=deps/xiph`, `M2N_STB_INCLUDE_DIR=deps/stb`; build SDL3 from `deps/SDL3-3.2.30` (as a static library: `-DSDL_SHARED=OFF -DSDL_STATIC=ON`, as `tests/build_client.sh` does, so the client needs no SDL3 next to it) or use a system SDL3 3.2. |
| Tools | CMake 3.25 or later, Python 3.12 or later. On Windows: Visual Studio 2026 (version 18, tested) with the C++ workload; run CMake with the Ninja generator from an "x64 Native Tools" prompt (or after `vcvars64.bat`), or use the Visual Studio generator, and pass `--config Release` to `cmake --build`. |

On Windows use `py -3` or `python` in place of `python3` in the commands below; the `python3` of the Microsoft Store is
only a stub.

## Step 0: try the layer alone, survey the tree

**What.** See the layer work on this machine before it meets your client, and find the places the later steps touch.

**Where.** `examples/platform-demo/` of this project, then your client source folder.

**How.** Build and run the demo as its README describes: one window with its events on the console, clock, folders,
settings, a worker thread and a TCP echo through `Platform::Net`, all from `m2native::platform` linked the way your
client will link it. Then scan your source:

    python3 tools/scan_source.py <client source folder> --write-known client-known.tsv

Each hit is printed as `file:line: [category] text  in function` (categories `windows`, `directx`, `include`, `bsd` and
`packed`). The `windows`, `directx` and `include` hits show where steps EC1 to EC10 land. A Direct3D 8 header
(`d3d8.h`) in the list means the client is out of scope. `client-known.tsv` keeps the places found now (file, category,
match and count, no source text); while you work through the steps,
`python3 tools/scan_source.py <client source folder> --known client-known.tsv` lists only places that are new, for
example from a merge, and ends with status 1 when there are any. No DirectX SDK header is needed as input.

**Check.** `ctest --test-dir build/platform-demo` ends with `platform-demo ok`; the scan's last line lists the counts per
category.

## Step EC1: file list

**What.** Build the client from your file list, with the layer's files instead of your window, input and IME files.

**Where.** The client's build files: the project files of the engine libraries (window and application code, input, IME,
timer, thread loaders, font, sound) and of the executable.

**How.** One CMake target per engine library, sources taken from your lists. Add the layer as a target next to them and
link it into the library that holds the application class and into the executable. Remove from the list the files whose
classes the layer replaces: window class, input class (DirectInput), IME class, the Windows thread helpers. Keep the class
names the rest of the code uses; the replacement files carry the same names and member functions. Sound, font and animation
libraries that call Windows-only back ends are swapped for cross-platform ones the same way, through the list.

**Check.** `cmake --build` of the engine libraries compiles; remaining errors are Windows types or Windows API calls, which
steps EC2 to EC5 cover. The error list shrinks with every step.

## Step EC2: entry and main loop

**What.** The program starts through `main` on macOS and Linux and runs the message loop through the layer.

**Where.** The file with `WinMain` (search for `WinMain`), the application class's message loop (search for
`MessageProcess` or `PeekMessage`), and the code that creates the window (search for `CreateWindow`).

**How.** Wrap the old entry so that `main` fills the arguments `WinMain` expects. Create the window with
`Platform::Window::Create(desc, sink)`, where `sink` is an `Platform::EventSink` whose `OnPlatformEvent` is your old
window procedure. Replace the loop by `while (Platform::HasPendingEvents()) Platform::PumpEvent();` once per frame.
`Platform::RequestQuit()` ends the loop. Window sizing and focus calls (`SetSize`, `SetClientSize`, `Show`, `CaptureMouse`,
`ReleaseMouse`, `WarpMouse`) have the same meaning as the Win32 calls they replace.

**Check.** A small program with the window, the loop and a draw call that clears the screen opens a window and closes on
the close button. If the layer ships its demo, run that first.

## Step EC3: events to Python

**What.** The layer delivers events; your code forwards them to the Python UI exactly as the old window procedure did.

**Where.** The window procedure (search for `WindowProcedure` or `WM_KEYDOWN`).

**How.** One `switch` on `Platform::EventType`: `KeyDown` and `KeyUp` carry the virtual-key code in `key` and the
DirectInput code in `scancode` (your key table for the UI uses the latter); `MouseButtonDown`, `MouseButtonUp` and
`MouseWheel` carry client coordinates; `TextInput`, `TextEditing` and `TextEditingCandidates` carry UTF-8 text for the IME
class; `CloseRequested`, `Activated`, `Deactivated` and `Resized` map to the old messages of the same meaning. Set
`e.handled` or return the result as `docs/api/platform.md` and `Platform.h` describe.

**Check.** Typing in the login field, clicking buttons and scrolling a list work; the title screen reacts to the mouse.

## Step EC4: clock, paths, settings

**What.** Replace `timeGetTime`, `GetModuleFileName`, the registry and `GetTickCount`.

**Where.** The timer (search for `timeGetTime`), the code that builds file paths from the executable folder
(`GetModuleFileName`), the settings code (`RegOpenKey`, `RegQueryValue`) and the log writer.

**How.** `Platform::Clock::Milliseconds()` for `timeGetTime` (it wraps the same way) and `Nanoseconds()` for finer
measurement. `Platform::Paths::BasePath()` is the executable's folder with a trailing slash; `PrefPath()` is the per-user
folder for settings and logs. `Platform::Settings` (`Load`, `Save`, `Get`, `GetInt`, `Set`, `SetInt`) is a file in the
per-user folder in place of the registry. Convert path separators once, at the file layer.

**Check.** The client finds its pack files next to the executable and writes its log to the per-user folder; a changed
setting is still there after a restart.

## Step EC5: sockets

**What.** One socket layer without Winsock.

**Where.** The network stream class (search for `closesocket`, `ioctlsocket`, `WSAGetLastError`, `WSAStartup`).

**How.** `Platform::Net` offers `Startup`, `Cleanup`, `OpenTcp` (non-blocking), `ConnectStart`, `ConnectSucceeded`, `Send`,
`Recv`, `Close`, `Wait` and `LastErrorWouldBlock`, and `Ipv4Address` for the address of a dotted IPv4 text and a port.
Replace each Winsock call with the one of the same meaning; the packet code above them does not change.
`examples/platform-demo/main.cpp` (`Echo`) shows a complete non-blocking connect, send and receive.

**Check.** The client connects to the server, shows the login screen and reaches the character selection.

## Step EC6: graphics device

**What.** Create the Direct3D 9 device through the bridge on macOS and Linux; keep the system Direct3D on Windows.

**Where.** The function that creates the device (search for `Direct3DCreate9` and `CreateDevice`; the class is usually
`CGraphicDevice`).

**How.** Build with `M2N_RENDER=ON` and link `m2native::d3d9bridge` into the library that holds the device class. In the
function that calls `Direct3DCreate9Ex`, take the interface from the bridge instead, behind a build option of your own (the
M2MP client uses `M2_RENDER_SDLGPU`):

    #ifdef M2_RENDER_SDLGPU
        hr = m2d3d9::Create(&d3d);              // render/D3D9Bridge/D3D9Bridge.h
    #else
        hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d3d);
    #endif

`CreateDeviceEx` on that interface opens the GPU device on the layer's window: Metal on macOS, Vulkan on Linux,
Direct3D 12 on Windows. Fixed-function state is translated into constants of one uber-shader; compile the shader pack
once with `client-native/render/shaders/build_shaders.py --out <client folder>/shaders` (formats in `render/shaders/README.md`).
Optional calls to the bridge: `m2d3d9::BeginWorld`/`EndWorld` around the 3D scene (resolution scaling and sharpening)
and the sun-shadow functions declared in the same header. Vertex and pixel shaders of the client itself, cube and volume
textures are not covered; the bridge logs each unsupported call once.

**Check.** The login screen draws with the shader pack next to the executable; without it the log names the missing
pack. On Windows the original device stays available for comparison (the M2MP client reads `M2MP_RENDER=dx9`).

## Step EC7: Python start

**What.** Start the embedded Python 2.7 with the interpreter built statically for your platform.

**Where.** The launcher class (search for `Py_Initialize` or `Py_NoSiteFlag`) and the helper functions that read tuple
arguments (search for `PyArg_ParseTuple` and `PyTuple_GetLong`).

**How.** Link the static `python2.7` library and add its include folder (`pyconfig.h` of the target). Point
`PYTHONHOME` or the module search path at the folder with the standard library files. Keep `Py_NoSiteFlag` if your client
did. On 64-bit systems `long` is 8 bytes on Linux and macOS but 4 on Windows; take integers from tuples through functions
of fixed meaning (see step W2).

On macOS and Linux, `python3 tools/fetch_deps.py --dest deps --only Python` fetches the unchanged python.org release
2.7.17 and `client-native/python27/build_python27.sh deps/python27/Python-2.7.17 <out>` builds it: `<out>/lib/libpython2.7.a`,
`<out>/include`, the standard library in `<out>/lib/python2.7` and the system libraries to link in
`<out>/lib/link-libs.txt`; ship `<out>/LICENSE-Python-2.7.txt` with the program. The zlib headers must be installed
(Debian and Ubuntu `zlib1g-dev`, Fedora `zlib-devel`). The built-in modules are those of the Windows build; the script ends with a self test that
imports each of them. Three copied headers are changed for engines written against the Windows headers (`BYTE` as a
type, no `snprintf` macro, `mod_ty` in `symtable.h`). On macOS the library targets `MACOSX_DEPLOYMENT_TARGET`
(default 13.0). On Windows use the release's own `PCbuild` projects.

**Check.** The client's first script runs and `import` of the client's own modules succeeds; the login screen is the proof.

## Step EC8: sound

**What.** Replace the Miles sound library with the sound engine of `audio/` (miniaudio with Ogg Vorbis, Ogg Opus, WAV,
MP3 and FLAC).

**Where.** The sound manager of the engine (search for `AIL_`, `mss.h` and the class `CSoundManager`), its data class
and the project of the Miles library.

**How.** Build with `M2N_AUDIO=ON` and link `m2native::audio`. Keep the public functions of your sound manager and
replace their bodies with calls to `m2audio::Engine` (`audio/AudioEngine.h`): one engine object, buses for music,
effects, voice and interface, `Play` with `PlayParams` for 2D and 3D sounds, `SetListener` for the camera. `Init` takes
a reader callback that loads a file from your packs; the engine never opens files itself. Remove `mss.h`, the
Miles import library and the DLL from the project.

**Check.** Music of the login screen plays; an effect in the world gets quieter with distance; changing the volume
sliders changes the right bus.

## Step EC9: models and animations (.gr2)

**What.** Load `.gr2` files with OpenGr2ndma, an open runtime of the Granny 2.11 C API subset the client uses, instead of
the proprietary Granny DLL.

**Where.** Every include of `granny.h` in the model library (in the classic engine `EterGrnLib`) and the
`#pragma comment(lib, "granny2...")` lines of the executable.

**How.** Fetch OpenGr2ndma with `tools/fetch_deps.py` (it applies `third_party/patches/OpenGr2ndma.patch`: B-spline
curves and all curve formats of Granny 2.11, track binding by exact name, wrapped loops, MSVC fixes). Add it with
`add_subdirectory(<deps>/OpenGr2ndma)` and link `OpenGr2ndma::opengr2ndma`. Put one header in front of the model library
that includes OpenGr2ndma's `include/granny.h` and replace the includes of `granny.h` with it; the function names stay
the same, so the model code does not change. Remove the Granny import libraries from the executable.

**Check.** Characters, monsters and buildings appear with their animations; a walking character's feet do not slide.
`gr2info --check <folder>` (an OpenGr2ndma tool) loads every `.gr2` file of your packs without an error.

## Step EC10: trees

**What.** Draw SpeedTree trees on systems without `SpeedTreeRT.dll` from pre-converted `.m2tree` files.

**Where.** The tree library (in the classic engine `SpeedTreeLib`): the forest class that loads `.spt` files and the
wrapper that updates leaf cards.

**How.** This needs your own `SpeedTreeRT.h` (SpeedTreeRT 1.x SDK); without it leave `M2N_TREES` off and the client
draws no trees.

1. Convert once on Windows x64: build `trees/tools` with `-DM2N_SPEEDTREE_DIR=<folder with SpeedTreeRT.h,
   SpeedTreeRT.lib, SpeedTreeRT.dll>` and run `m2tree_convert` on your `.spt` files. Pack each `.m2tree` next to its
   `.spt`.
2. Build with `M2N_TREES=ON -DM2N_SPEEDTREE_INCLUDE_DIR=<folder of SpeedTreeRT.h>` and link `m2native::speedtree_lite`
   into the tree library instead of `SpeedTreeRT.lib`. It defines `M2_SPEEDTREE_LITE`.
3. In the forest class, under `M2_SPEEDTREE_LITE`, load `<name>.m2tree` from the packs where the `.spt` was loaded; the
   wrapper and the forest call the same `CSpeedTreeRT` functions as before.

**Check.** Trees stand where they stand on Windows, with the same crowns; leaf cards turn with the camera. Leaf wind is
not animated by SpeedTreeRT Lite itself.

## Step W2: 64-bit handles (x64 clients)

**What.** Python modules that pass window or texture pointers to scripts as integers lose the upper half when the value is
stored in a 32-bit `long`.

**Where.** Python module functions in the UI, graphics and application modules: search for `Py_BuildValue("l"`,
`PyTuple_GetLong` and `(long)` casts on pointers.

**How.** Introduce one handle type (`intptr_t`) and two helpers: one that builds a Python integer from a pointer and one
that reads it back. Replace each call site. Do not widen anything that is not a pointer.

**Check.** `grep -rn 'Py_BuildValue("l"' <client folder>` (Windows: `findstr /s /n /c:"Py_BuildValue(\"l\"" <client folder>\*.cpp`) finds no pointer any more. In the running client, open and close
several windows and dialogs in a row; a crash at once on x64 means one site was missed.

## Step: build

**How.** Configure with CMake and build the executable, then run it with the packs next to it.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build -j8

On Windows, `CMAKE_BUILD_TYPE` is ignored by the Visual Studio generators; use `cmake --build build --config Release --parallel 8`.
With Ninja, open an "x64 Native Tools" prompt first and add `-G Ninja`.

The offline tests of `client-native/` (`ctest`) on Windows: the platform-only build registers none (its tests need POSIX);
configure with `-DM2N_RENDER=ON -DM2N_RENDER_SDL3GPU=OFF` to get the `ff_translator` test.

**Check.** The window opens, the server list appears, login works against your server from the server guide.

## Problems and what to do

| Message | Cause | Remedy |
|---|---|---|
| `windows.h` or `d3d9.h` not found | Compatibility include folder missing | Link `m2native::wincompat`, or put `client-native/wincompat/include` first on the include path of every target. |
| `d3dx9math.h` not found | A file includes `<d3dx9.h>` before your maths header | Include the maths header first, or put a `d3dx9math.h` that includes it on the include path (in a folder of its own, so `<math.h>` never resolves to it on case-insensitive file systems). |
| Undefined `Platform::...` | The layer is not linked into that target | Link it into the library with the application class and the executable. |
| Text fields show wrong letters | Code page or IME path still assumed | Take UTF-8 from `TextInput` and convert once, in the IME class. |
| Crash on x64 in a script call | A pointer went through a 32-bit integer | Step W2. |
| Black screen, log names a missing shader pack | `shaders/` not next to the executable | Run `client-native/render/shaders/build_shaders.py` (step EC6). |
| `M2N_TREES needs M2N_SPEEDTREE_INCLUDE_DIR` | Trees switched on without your SDK header | Point it at your `SpeedTreeRT.h`, or leave `M2N_TREES` off. |
| `M2N_AUDIO needs M2N_MINIAUDIO_DIR and M2N_XIPH_DIR` | Free libraries not fetched | `tools/fetch_deps.py --dest deps`. |
