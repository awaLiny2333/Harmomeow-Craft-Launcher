# tools/sdl — self-built OHOS SDL3 (`libSDL3.so`) with a native `ohos` driver

Builds our SDL fork (**tag `release-3.4.22`**) into a `libSDL3.so` whose video
subsystem has a real, first-class **`ohos`** driver (external `OHNativeWindow` +
desktop GL via our EGL recipe) plus mouse hooks, and an `ohos` input pump. This
is the platform binding for **Minecraft 26.3**, which dropped GLFW for SDL3.

The driver bridges SDL to the window/EGL/input layer that Meowcraft's ArkTS +
`libmeowcraftbridge.so` already owns (shared state block `meow_environ`).

## 0. Sources (where to pull what)

The wrapper expects an SDL worktree at **`ref/SDL-3.4.22`** (workspace level,
never inside the app repo). It is **not kept in the tree** — it is a `git
worktree` derived from `ref/SDL`, regenerable in one command (and the wrapper
patches it in place, so remove it with `git worktree remove --force` when you do
not need it). Create it once:

```sh
# from the workspace root (holds ref/ and stuffs/)
git clone https://github.com/libsdl-org/SDL.git ref/SDL
git -C ref/SDL worktree prune    # if the tree was ever deleted by hand ("missing but already registered"), clear it first
git -C ref/SDL worktree add --detach "$PWD/ref/SDL-3.4.22" release-3.4.22   # 必须绝对路径：-C 会先 chdir，相对路径会在 ref/SDL 里再建一层
```

**Why `release-3.4.22`?** LWJGL 3.4.3's official `libSDL3.so` was built from
`release-3.4.14` (read from the natives jar marker
`org.lwjgl:lwjgl-sdl:3.4.3:natives-linux` → `libSDL3.so.git` =
`147a8ee32dbf9ac02f3794964490687b6bbda1bc` = tag `release-3.4.14`). We moved
our 3.4.x pin to the latest 3.4 patch release. The ABI surface stays
compatible with the 3.4.14 Java binding: `sizeof(SDL_Event)` is 128 on
3.4.14/3.4.22 (checked), the exported `SDL_*` surface stays 1270 symbols, and
3.4.22 only adds fields at the ends of pen-event structs. Our OHOS driver adds
no-op `SetWindowBordered`/`SetWindowResizable`/`SetWindowAlwaysOnTop` hooks so
3.4.16+'s new "unsupported when hook is NULL" behavior keeps the 3.4.14
return/flag semantics for MC. `org.lwjgl.sdl` →
`Platform.mapLibraryNameBundled("SDL3")` → `libSDL3.so`, so we still do not use
the official SDL binary.

> Our build does not use the official `libSDL3.so` — it supplies an `ohos`
> backend, which upstream SDL3 does not have.

## 1. What the driver does

`src/video/ohos/` (kept here; the patcher copies it into the SDL tree):

| File | Role |
|---|---|
| `SDL_ohosvideo.c/.h` | `VideoInit`/`VideoQuit`, `CreateDevice`, `OHOS_bootstrap` (registered **before** `DUMMY`), one display, bridge accessors, `OHOS_InitMouse()` call |
| `SDL_ohoswindow.c/.h` | `struct SDL_WindowData`, external-window creation, **single shared EGL surface** (recreated on real size change), buffer-geometry pinning, per-window initial RESIZED announcement, `OHOS_SyncSurfaceSize()` (resize) |
| `SDL_ohosevents.c/.h` | **input pump** (`OHOS_PumpEvents`): drains the bridge ring → SDL events; `WaitEventTimeout` |
| `SDL_ohosgl.c/.h` | EGL context/surface/swap, **pre-render EGL surface rebuild hook** (`SetSwapInterval`, `SwapWindow` fallback), + **GL entry-point resolution via `dlopen`+`dlsym`** (pointer identity with LWJGL) |
| `SDL_ohosvulkan.c/.h` | **Vulkan support**: the `Vulkan_LoadLibrary`/`UnloadLibrary`/`GetInstanceExtensions`/`CreateSurface`/`DestroySurface` entries SDL core needs (without them `SDL_Vulkan_LoadLibrary` fails with *“No dynamic Vulkan support in current SDL video driver (ohos)”*). See §6. |
| `SDL_ohosmouse.c/.h` | **`SDL_Mouse` hooks**: relative mode → `env->grabbing`; `WarpMouse` is an unconditional no-op (OHOS cannot move the user's pointer) |
| `SDL_ohosclipboard.c/.h` | **Clipboard write** (`SetClipboardText`) via the platform pasteboard NDK (`libpasteboard.so`/`libudmf.so`, resolved with `dlopen` so `DT_NEEDED` stays clean). Read/paste is deliberately absent: it needs `ohos.permission.READ_PASTEBOARD`. |
| `../misc/ohos/SDL_sysurl.c` | **URL opener** (`SDL_SYS_OpenURL`) — writes the URL to `$HOME/meow-open-url.txt`; the ArkTS side picks it up and does `startAbility`. Copied to `src/misc/ohos/` (not `src/video/ohos/`), see §3. |
| `ohos_meow_environ.h` | vendored, trimmed copy of the bridge ABI struct (ring + cursor slots) |

Key behaviours (all reasoned from Minecraft 26.3 + on-device findings):

- **External window.** ArkTS creates the XComponent surface; the bridge publishes
  the `OHNativeWindow*` in `meow_environ` (advertised via `MEOWCRAFT_ENVIRON`). The
  driver reads it (env var, or the create-time property
  `SDL_PROP_WINDOW_CREATE_OHOS_NATIVE_WINDOW_POINTER`), sets `SDL_WINDOW_EXTERNAL`,
  and never owns/destroys it.
- **Shared EGL surface.** All SDL windows (MC opens a probe window, the real one,
  and a throwaway test window) share **one** surface bound to the one native
  window; a window's `DestroyWindow` does **not** tear the surface down. Because
  EGL pins the default framebuffer size at `eglCreateWindowSurface`, the shared
  surface is destroyed and recreated when the real client size changes (see
  `OHOS_RebuildSharedEGLSurface`).
- **Buffer geometry.** `SET_BUFFER_GEOMETRY` is pinned to the real client size
  before surface creation and on resize (otherwise the surface disagrees with the
  XComponent).
- **Resize.** `OHOS_SyncSurfaceSize()` (each pump) follows the bridge size; on a
  real change it sends `SDL_EVENT_WINDOW_RESIZED` **before** updating `window->w`
  (SDL drops the event when the size equals `window->w`) + `PIXEL_SIZE_CHANGED`.
- **Startup size.** Each SDL window gets one forced `SDL_EVENT_WINDOW_RESIZED`
  carrying the real bridge size on its first pump, because the window was already
  created at that size and MC's logical `Window` (launch defaults / stale
  `options.txt` overrides) would otherwise never receive an event. This is the
  all-SDL-versions fix for the startup mouse-offset regression.
- **GL-thread EGL rebuild.** MC calls `GlSurface.configure()` after a pixel-size
  change; its `SDL_GL_SetSwapInterval` call is the pre-render hook that rebuilds
  the shared surface under the live context (`glFinish` first when
  `GALLIUM_THREAD` is on). `SDL_GL_SwapWindow` retries after present for apps that
  do not call `SetSwapInterval`.
- **GL proc-address identity.** MC's `renderpearl.GlBackend.loadLibrary` asserts
  `GL.getFunctionProvider().getFunctionAddress("glGetError") == SDL_GL_GetProcAddress("glGetError")`,
  so `SDL_GL_GetProcAddress` is served by `dlsym` on the exact GL library path MC
  passes to `SDL_GL_LoadLibrary` (not `eglGetProcAddress`).
- **26.4 OpenGLv4 guard routing.** MC 26.3 passes the LWJGL provider's
  `SharedLibrary.getPath()` (our `libmeowglguard.so`) to `SDL_GL_LoadLibrary`;
  MC 26.4 passes `null` (`SDL_GL_LoadLibrary(ByteBuffer)`). For every
  `MEOWCRAFT_RENDERER=openglv4` call, `OHOS_GL_LoadLibrary` now prepares/reuses
  `libmeowglguard.so` **before** `SDL_EGL_LoadLibrary`, verifies
  `meow_glguard_armed()` (forces `GALLIUM_THREAD=0` if not armed), and
  `OHOS_GL_GetProcAddress` calls its `glXGetProcAddress` first; EGL/context
  creation still uses the system GL path. Empty path with a non-`openglv4`
  renderer (e.g. explicit GL4ES on 26.4) only prints a warning; it does not
  change behaviour.
- **Input.** The deck: ArkTS → `critical_send_*` → SPSC ring in `meow_environ` →
  `OHOS_PumpEvents` drains it → `SDL_SendKeyboardKey/MouseMotion/MouseButton/MouseWheel/KeyboardText`
  (GLFW→SDL scancode/button tables). Text: `CHAR_MODS`/`CHAR` pair collapsed to
  one `TEXT_INPUT`; the UTF-8 string is NUL-terminated.
- **Mouse grab.** `SDL_Mouse.SetRelativeMouseMode` → `env->grabbing` (ArkTS then
  `LockCursor`s + hides the pointer); while grabbing the pump differences the
  bridge virtual cursor (`env->cursorX/Y`) and sends **relative** motion.
- **Game-initiated pointer moves are a no-op (2026-09-23).** OHOS gives an
  application no API to move the user's pointer, so a game warp is
  unimplementable and must not be faked. `OHOS_WarpMouse` (SDL core, incl. the
  exit-grab recentre and MC's own warps), the bridge `meowGrabReset` (ArkTS grab
  re-centre) and `glfwSetCursorPos` all **do nothing**: they do not write the
  cursor slot and do not send motion. Pretending to move made MC believe the
  pointer sat at the warp
  target (the surface centre) while the real pointer stayed where the user left
  it, so UI hover jumped to the centre and a following click lifted the view
  (the touch path exposes it because a tap is teleport+click with no MOVE to
  mask the wrong position).
  **The cursor slot is now written by user input only** —
  `critical_send_cursor_pos` (menu pointer positioning, touch tap, NAPI
  `sendCursorPos`) plus genuine `meowGrabDelta` / `meow_touch_grab_delta` — so
  the non-grab absolute branch and the exit-grab sync always report the user's
  real pointer. `meowGrabReset` still re-aligns the bridge's grab-delta
  integration base to the current slot (read-only), so the first `meowGrabDelta`
  after entering grab is not lost.
- **Exit-grab pointer sync.** On the `grabbing` **1→0** edge the pump forces
  exactly one **absolute** motion report (`SDL_SendMouseMotion(relative=false)`)
  even when the virtual cursor did not move since `cLast`, so MC's menu
  pointer/hover lands immediately and the button under it lights up without a
  physical move. This covers the case the change-gated absolute branch would
  otherwise skip; the entry edge (**0→1**) deliberately does **not** report — MC
  is then in relative mode with the pointer hidden and an absolute write there
  could shift the grab baseline. The report is emitted after SDL core's exit
  recentre `SDL_PerformWarpMouseInWindow` (which clears `has_position` and
  flushes pending motion), so it is actually queued to MC instead of being
  dropped as a no-change sample. It is logged as `MOTION src=exitgrab`.
  When a pump that owes this report has no event window (`OHOS_EventWindow()`
  returns NULL, e.g. the transient after focus was lost), `cLast` is left
  unchanged so the report is retried on a later pump instead of being recorded
  as sent and lost — otherwise the sync would silently degrade to a HEAD hover
  that needs a physical move to refresh.
- **Size.** Mirrored from the bridge (`width`/`height` at `0x271dc`/`0x271e0`).
- **Window property hooks.** `SetWindowBordered`/`SetWindowResizable`/
  `SetWindowAlwaysOnTop` are no-ops: the external window's properties belong to
  ArkTS, while the hooks preserve the return/flag semantics that 3.4.14 gave
  MC (3.4.16+ returns `SDL_Unsupported` when a driver omits them). MC 26.3/26.4
  call `SDL_SetWindowBordered` during startup.

## 2. Build

```sh
# from the workspace root: requires ref/SDL-3.4.22 (see §0)
sh Harmomeow-Craft-Launcher/tools/sdl/rebuild_for_meowcraft.sh
```

The wrapper patches `ref/SDL-3.4.22` in place, builds into
`stuffs/research/sdl/build-ohos`, logs to `stuffs/research/sdl/build-ohos.log`,
and drops the artifact in `stuffs/research/sdl/out/libSDL3.so`.

Generic, path-agnostic script (any OHOS project can reuse it; the **source tree
must already be checked out**):

```sh
sh Harmomeow-Craft-Launcher/tools/sdl/build_sdl_meow.sh \
  --src <SDL3 源码树> --sdk-native <OHOS SDK>/native --out <输出目录> \
  [--build <构建目录>] [--api 23] [--arch arm64-v8a] [--patcher <补丁>]
```

SDK path defaults to `$OHOS_SDK_NATIVE`, else
`$HOME/.harmonybrew/opt/ohos-sdk/native`.

### The configure command (what the script runs)

```sh
cmake -G Ninja -S ref/SDL-3.4.22 -B stuffs/research/sdl/build-ohos \
  -DCMAKE_TOOLCHAIN_FILE=Harmomeow-Craft-Launcher/tools/sdl/sdl_ohos.toolchain.cmake \
  -DOHOS_SDK_NATIVE=$OHOS_SDK_NATIVE -DOHOS_ARCH=arm64-v8a \
  -DOHOS_STL=c++_shared -DOHOS_PLATFORM_LEVEL=23 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
  -DSDL_INSTALL=OFF -DSDL_UNIX_CONSOLE_BUILD=ON \
  -DSDL_AUDIO=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_SENSOR=OFF \
  -DSDL_POWER=OFF -DSDL_HIDAPI=OFF -DSDL_CAMERA=OFF -DSDL_DIALOG=OFF \
  -DSDL_LOCALE=OFF -DSDL_TRAY=OFF
```

`tools/sdl/sdl_ohos.toolchain.cmake` wraps the OHOS SDK toolchain and
**re-labels the target as Linux** so SDL takes its unix backend paths (the SDK
toolchain sets `CMAKE_SYSTEM_NAME=OHOS`, which CMake does not treat as `UNIX`);
the actual compiler stays `aarch64-linux-ohos`. `SDL_UNIX_CONSOLE_BUILD=ON`
skips the X11/Wayland requirement.

## 3. Patcher

`patch_sdl_ohos.py <SDL3-src>` is idempotent (check-then-insert) and fails
loudly if an anchor is missing. It applies:

1. `src/thread/pthread/SDL_systhread.c`: guard `pthread_setcanceltype()` with
   `#if defined(PTHREAD_CANCEL_ASYNCHRONOUS) && !defined(__OHOS__)` (OHOS's
   *dynamic* libc does not export it → link error otherwise).
2. Copies `src/video/ohos/*` into the SDL tree.
3. `CMakeLists.txt`: `if(OHOS)` block in the unix branch — sets
   `SDL_VIDEO_DRIVER_OHOS`, globs the sources, sets `HAVE_SDL_VIDEO`, enables
   `SDL_VIDEO_OPENGL`/`_ES2`/`_EGL`, and links `native_window`
   (`OH_NativeWindow_NativeWindowHandleOpt` for buffer geometry).
4. `include/build_config/SDL_build_config.h.cmake`: emits `SDL_VIDEO_DRIVER_OHOS`.
5. `src/video/SDL_sysvideo.h`: `extern VideoBootStrap OHOS_bootstrap;`.
6. `src/video/SDL_video.c`: adds `&OHOS_bootstrap` to `bootstrap[]` (before `DUMMY`).
7. `src/video/SDL_egl.c`: OHOS branch — `libEGL.so` + desktop `libGLv4.so` (+ `libGLESv2.so`).
8. `src/video/khronos/EGL/eglplatform.h`: `#elif defined(__OHOS__)` with
   `typedef struct OHNativeWindow *EGLNativeWindowType;` + `#include <native_window/external_window.h>`.
9. `src/misc/ohos/SDL_sysurl.c`: copied in, and `src/misc/unix/SDL_sysurl.c` gets
   `#if !defined(__OHOS__)` around its body — otherwise two `SDL_SYS_OpenURL` definitions
   would be compiled (the unix one opens URLs by forking `xdg-open`, which OHOS lacks).
   The OHOS CMake block globs `src/misc/ohos/*` accordingly.

**Reverting a patcher change does not revert it.** The patcher is check-then-insert
(add-only), so a tree that was already patched keeps the edit and the next run merely
reports "already present" — that is how a removed `hilog_ndk.z` link kept failing the
`DT_NEEDED` check until the tree was reset. To undo, reset and let the patcher re-apply:

```sh
git -C ref/SDL-3.4.22 checkout -- .     # worktree back to pristine release-3.4.22
```

## 4. Verified builds

> **Current artifact (2026-12-28):** sha256 `892db1b6a3272d32ea407f1e4678517a6f1555a524a971ff4624d2a39ff3be1f`, 2,049,920 B,
> built from SDL `release-3.4.22` + the current OHOS driver; identical to the 2026-12-24
> build except the always-on per-event motion diagnostics were removed (behavior unchanged).
> **2× clean rebuild + `cmp` byte-identical.** Installed as `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so`.
> See §4f.
>
> **Previous artifact (2026-12-24):** sha256 `bd11ae31b0618b31c27653bf1766c3a25f32dda33f4b1d56f368a9d204470c28`, 2,054,016 B,
> built from SDL `release-3.4.22` + the current OHOS driver (including the 3.4.22
> `SetWindowBordered`/`SetWindowResizable`/`SetWindowAlwaysOnTop` compatibility
> hooks). Installed as `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so`; user device
> confirmed on 26.4.1/26.4 OpenGLv4, 26.3 OpenGLv4 and 26.4.1 Vulkan. See §4e.
>
> **Previous artifact (2026-12-16):** sha256 `0a06065a5afb7ee82be3c4917b0fe1d58ef69176d836a23d56a828a903642dfa`, 2,045,824 B,
> with the 2026-12-15 per-window startup RESIZED announcement / shared-EGL-surface resize
> rebuild plus the 2026-12-16 EGL rebuild failure-recovery path (see §4d). Installed into both
> JRE HSPs; user reports no visible issue after this artifact (2026-12-16, no hilog exported; failure injection not run).
> §4c and the 2026-09-23 table are kept as the previous artifacts' records and history.

**Previous artifact — 2026-09-23 (3× clean rebuild, historical)**

| Item | Result |
|---|---|
| Configure | `--   Video drivers: dummy offscreen ohos` |
| Compile/link | ✅ `[229/231] Linking C shared library libSDL3.so.0.4.14` |
| `DT_NEEDED` | `libnative_window.so`, `libc.so` (EGL/GL are `dlopen`ed at runtime) |
| Exports | 1270 `SDL_*` dynamic symbols |
| Driver present | `SDL OpenHarmony (OHOS) video driver`; `OHOS_bootstrap` in `libSDL3.so` |
| Artifact | `stuffs/research/sdl/out/libSDL3.so` (→ installed as `libSDL3.so`, manifest tag `common`) |
| sha256 | `5fe4d5d44517d8f4bd1a37c5cef76518a977b7ca4e2f97b13bb81791c8d01e59` (2,054,656 bytes; 2026-09-23 **minimal-set cleanup**: game-initiated pointer moves are a no-op everywhere (`OHOS_WarpMouse` / bridge `meowGrabReset` / `glfwSetCursorPos`), the pump forces exactly one absolute report on the exit-grab (`grabbing` 1→0) edge, and the interim input probe machinery was cleaned up. **2026-09-23 follow-up (review fixes)**: the exit-grab absolute report now keeps `cLast` unchanged when the pump has no event window, so the sync is retried instead of being swallowed (`win==NULL` no longer degrades to a HEAD hover); and the `WARP ignored` proof line is capped at a hard one-per-second independent of the target (the old same-target dedup alone had no bound). Supersedes the `5f8b551f…` and `b7fcf15d…` artifacts) |
| Verification (2026-09-23) | **3× clean rebuild + `cmp` byte-identical** to each other and to the shipped `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so` (`5fe4d5d4…`, 2,054,656 bytes). Scope: same tag `release-3.4.14` / same SDK (api 23, clang 15.0.4) / same absolute `--src` `ref/SDL-3.4.14` + `--out` `stuffs/research/sdl/out`. Method: reset the worktree to pristine + `rm -rf` the build dir before each round, then `cmp` (not just sha256). See §4b. |

> Reproducibility: like all our native builds, the digest corresponds to the
> recorded `--src`/`--out` paths; rebuilds at other paths are functionally
> identical but hash differently.

## 4b. Reproducibility (2026-09-23 artifact, historical)

**Verification method / 校验方式 (2026-09-23): 3× clean rebuild, `cmp` byte-identical.** Each round
reset `ref/SDL-3.4.14` to pristine `release-3.4.14` (`git checkout -- .`, plus removing
the patcher's untracked `src/video/ohos/` and `src/misc/ohos/`, so the patcher is
exercised), then `rm -rf` the build dir, then ran `rebuild_for_meowcraft.sh`. All three
artifacts are **byte-identical to each other and to the shipped
`libs/meowlwjgls/libs/arm64-v8a/libSDL3.so`** (`cmp`, not just sha256):
`libSDL3.so` sha256 `5fe4d5d44517d8f4bd1a37c5cef76518a977b7ca4e2f97b13bb81791c8d01e59`, 2,054,656 bytes.
Scope: same tag (`release-3.4.14`), same SDK (api 23, clang 15.0.4) and the same absolute
`--src` (`ref/SDL-3.4.14`) / `--out` (`stuffs/research/sdl/out`) paths. Same-path caveat
as all our natives: the linker embeds the output path in `.dynstr`, so rebuilds at other
paths are functionally identical but hash differently.

`rebuild_for_meowcraft.sh` itself only `rm -rf`s the build dir (via `build_sdl_meow.sh`)
and re-runs the idempotent patcher in place — it does **not** re-create the worktree; the
pristine reset above is done by hand for the clean-rebuild check.

Earlier rounds (Vulkan, window-focus, clipboard/URL, and the 2026-09-23 motion-diagnostics
build `bd5b42df…`) were each verified byte-identical; the 2026-09-23 probe era produced
`b7fcf15d…`, the minimal-set cleanup `5f8b551f…` and the review-fix round this
`5fe4d5d4…` — those were iteration rounds, one rebuild each. This final round re-verified
the shipped `5fe4d5d4…` with the full 3×/`cmp` procedure above.

Contract checked on the artifact: 1270 `SDL_*` dynamic symbols, `DT_NEEDED` = `libnative_window.so libc.so`
only (EGL/GL/Vulkan/hilog are resolved at run time), `ohos` driver present.

## 4c. Previous artifact (2026-12-15) — startup window-size / EGL resize fix

- **Changes.** `SDL_ohoswindow.c/.h`: force one real-size `SDL_EVENT_WINDOW_RESIZED` per SDL
  window on its first pump (`initial_resize_announced`); track the shared EGL surface's
  creation size and recreate it on a real window-size change (`OHOS_RebuildSharedEGLSurface`).
  `SDL_ohosgl.c`: call that rebuild from the pre-render `GL_SetSwapInterval` hook (after MC's
  `GlSurface.configure`), with `glFinish` under `GALLIUM_THREAD` and a `SwapWindow` fallback.
  `build_sdl_meow.sh`: the post-strip driver-string check uses Python bytes instead of
  `grep -a` (the HarmonyOS PC's toybox grep false-failed on ELF NUL bytes).
- **Build/static check.** Clean configure/link; video drivers `dummy offscreen ohos`;
  1270 `SDL_*` exports; `DT_NEEDED` libnative_window.so/libc.so; driver string and the new
  diagnostic strings present in the stripped artifact. A repeat build (build directory
  recreated from the same patched tree/paths) reproduced the exact same sha256.
- **Artifact.** `stuffs/research/sdl/out/libSDL3.so`, sha256
  `9d6f5759f55d5a2291e9e3b8c28d76323a2632589907c6dd2ee1fd46a39ac72d`, 2,041,728 B;
  installed as `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so` and in both signed JRE HSPs
  (hvigor re-strips the packaged copy to 3d6b8a65…, 2,035,080 B — expected, see header).
- **Device verification (user, 2026-12-15).** 26.4 Fabric and 26.3 Fabric (OpenGL):
  startup mouse mapping correct without resizing; shrink/grow/continuous-drag fills the
  window with no black band; mouse mapping stays correct; F11 fullscreen enter/exit no
  regression. Mechanism/root-cause archive:
  `tools/sdl/README.md` §4c–§4e and `README.zh.md` support matrix.

## 4d. Previous artifact (2026-12-16) — EGL rebuild failure recovery

- **Changes.** `OHOS_RebuildSharedEGLSurface` now releases/restores through `SDL_GL_MakeCurrent`
  so SDL TLS follows the actual EGL current state. If new-surface creation or context restore
  fails, it recreates the previous-size surface and re-binds the context, leaving the resize
  pending for retry; if rollback also fails, the pump (`OHOS_SyncSurfaceSize`) retries
  `SDL_GL_MakeCurrent` on the same thread as GL. `OHOS_GL_MakeCurrent` no longer claims success
  for a windowed context with no window surface; `OHOS_GL_CreateContext` now fails cleanly if a
  window surface cannot be created (no TLS claiming a current context); `OHOS_GL_SetSwapInterval` refuses to call
  `eglSwapInterval` when no context is current; `OHOS_GL_SwapWindow` retries a pending resize
  after a failed present. Failure logs are rate-limited to once per second.
- **Build/static check.** Clean CMake/Ninja build; 1270 `SDL_*` exports; `DT_NEEDED` unchanged
  (`libnative_window.so`, `libc.so`); the changed C files compile cleanly in the full build.
  Build log: `stuffs/research/sdl/build-ohos.log`.
- **Artifact.** `stuffs/research/sdl/out/libSDL3.so`, sha256
  `0a06065a5afb7ee82be3c4917b0fe1d58ef69176d836a23d56a828a903642dfa`, 2,045,824 B; installed as
  `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so`; both JRE HSPs carry stripped copies `755481b7…`
  / 2,037,352 B. The three packages were installed on the 2-in-1 on 2026-12-16.
- **Device verification.** User reports no visible issue after this replacement (2026-12-16,
  no hilog exported; failure-path injection not run). Success still logs
  `ohos: shared EGL surface rebuilt old -> new`. 26.4 NeoForge and 1.20.6 Fabric runs on the
  new packages exited normally in their latest.log.
- **Former residual (closed; no pending fix).** The earlier concern that SDL's glthread drain
  on the 26.3 explicit-GL path might fail to resolve `glFinish` is not a defect: `libGLv4.so`
  exports `glFinish` directly and both 26.3 and 26.4 OpenGLv4 paths resolve it; no fix is
  pending.

## 4e. Current artifact (2026-12-24) — SDL 3.4.22 upgrade + 26.4 OpenGLv4 guard routing

- **Source pin / compatibility.** `release-3.4.22` (was `release-3.4.14`); the 3.4.x
  patch line has no OpenHarmony-specific fixes, and `SDL_Event` stays 128 bytes /
  the `SDL_*` export set stays 1270 symbols. Added no-op window-property hooks for
  the 3.4.16+ "driver hook required" behavior (see §1). **26.4 OpenGLv4:** when
  `SDL_GL_LoadLibrary` receives an empty path, GL proc resolution now goes through
  `libmeowglguard.so` (26.3 already passed its path); the guard's glthread upload
  sync is therefore active on the MC 26.4/26.4.1 OpenGLv4 path too. EGL/context
  creation remains the system GL path.
- **Build/static check.** Patcher applied to a pristine 3.4.22 tree; configure/link
  clean; video drivers `dummy offscreen ohos`; `DT_NEEDED` = `libnative_window.so
  libc.so`; 1270 `SDL_*` exports; driver string present. **2× clean rebuild + `cmp`
  byte-identical** (each round reset `ref/SDL-3.4.22` to pristine + removed untracked
  `src/video/ohos/`, `src/misc/ohos/`, then `rm -rf` the build dir), at the same
  absolute `--src` / `--out` paths; logs and `cmp` evidence are in
  `stuffs/research/sdl-26.4-glguard/rebuild-review-fix/` (run1/run2 logs, `cmp.txt`,
  `sha256.txt`).
- **Artifact.** `stuffs/research/sdl/out/libSDL3.so`, sha256
  `bd11ae31b0618b31c27653bf1766c3a25f32dda33f4b1d56f368a9d204470c28`, 2,054,016 B;
  installed via `tools/lwjgl/install_natives.sh --sdl` into
  `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so` (manifest digest updated); both JRE
  HSPs and the entry HAP were rebuilt and installed (stripped HSP copy
  `c8a3cb38…`, 2,045,624 B). Build log: `stuffs/research/sdl/build-ohos.log`.
- **Device verification.** User confirmed the current review-fix artifact on
  26.4.1/26.4 OpenGLv4 (with `GALLIUM_THREAD=1`), 26.3 OpenGLv4 and 26.4.1 Vulkan;
  logs contain `MeowSDL: OHOS_GL_LoadLibrary path=(null) renderer=openglv4`,
  `MeowSDL: GL procs routed through libmeowglguard.so` and
  `guard: first texture-upload sync executed (flush)`. 26.4.1 explicit GL4ES only
  prints the warning and is unchanged (playable but loses some textures).

## 4f. Current artifact (2026-12-28) — remove motion diagnostics

- **Changes.** The `ohos` input pump no longer emits the always-on per-event
  `MeowSDL: BUTTON / MOTION / WARP ignored / GRABMODE` trace lines, and the
  `OHOS_Trace*` helpers are removed from `SDL_ohosevents.{c,h}` and
  `SDL_ohosmouse.c`. Input behavior is unchanged (grab mode, the exit-grab
  absolute report and the no-op warp all work as before).
- **Build/static check.** Patcher applied to the 3.4.22 tree; clean CMake/Ninja
  build; 1270 `SDL_*` exports; `DT_NEEDED` unchanged (`libnative_window.so`,
  `libc.so`); `ohos` driver present; none of the removed trace strings remain.
  **2× clean rebuild + `cmp` byte-identical** (each round removed the build dir,
  same absolute `--src`/`--out` paths); logs in
  `stuffs/research/sdl/build-ohos.log` and `/tmp/meow-sdl-build*.log`.
- **Artifact.** `stuffs/research/sdl/out/libSDL3.so`, sha256
  `892db1b6a3272d32ea407f1e4678517a6f1555a524a971ff4624d2a39ff3be1f`, 2,049,920 B;
  installed via `tools/lwjgl/install_natives.sh --sdl` into
  `libs/meowlwjgls/libs/arm64-v8a/libSDL3.so` (manifest digest updated).
- **Device verification.** Owner-authorized smoke passed on 26.4.1 OpenGLv4 and
  Vulkan (incl. BSL), 1.16.5 GLv4+BSL and 1.7.10 GL4ES: world entry, input and
  clean close; the removed trace lines no longer appear in the device log.

## 5. Install into the app
```sh
sh Harmomeow-Craft-Launcher/tools/lwjgl/install_natives.sh --sdl stuffs/research/sdl/out/libSDL3.so
# → libs/meowlwjgls/libs/arm64-v8a/libSDL3.so (natives.manifest tag "common")
```
Then clean the module build and redeploy (`hvigor` does not track `libs/` add/remove):

```sh
rm -rf libs/{meowlwjgls,meowjre,meowjrelegacy,meowcraftlib}/build entry/build
devecocli build --modules entry meowjre meowjrelegacy
# 部署顺序：同版本先装两个 HSP，再装 entry HAP
```

## 6. Limitations / not provided

- **IME composition (preedit)**: only committed text (`TEXT_INPUT`) is delivered;
  `TEXT_EDITING` is not synthesized (Chinese input works via ArkUI's committed
  text; MC's own preedit overlay is not fed).
- **Fullscreen**: implemented — `OHOS_SetWindowFullscreen` forwards to the ArkTS
  `maximize()`/`recover()` chain (same chain the GLFW path used) via the bridge's
  plain-C `meowSetFullscreenRequest`; SDL core tracks `SDL_WINDOW_FULLSCREEN` and
  posts the ENTER/LEAVE events, and the real pixel size arrives via
  `OHOS_SyncSurfaceSize` (`device_caps |= VIDEO_DEVICE_CAPS_SENDS_FULLSCREEN_DIMENSIONS`).
  Exclusive mode degrades to borderless (display-mode list is empty).
- **Clipboard**: **write implemented** (2026-09-21) — MC 26.3 copies through
  `SDLClipboard.SDL_SetClipboardText` → `SDL_ohosclipboard.c` (the platform pasteboard NDK).
  Reading/pasting is not implemented on purpose (it needs `ohos.permission.READ_PASTEBOARD`,
  and the no-dialog alternative, the paste control, only exists in ArkTS UI).
- **Opening links**: **implemented** (2026-09-21) — MC >= 26.3 calls `SDLMisc.SDL_OpenURL`,
  which `src/misc/ohos/SDL_sysurl.c` turns into a request file that the ArkTS side picks up
  **MC <= 26.2 is not supported**: there MC
  bypasses every library and runs `xdg-open` itself through `Runtime.exec`, and OHOS exposes
  no native "open a link / start another app" API.
- **messagebox / tray**: not implemented by this driver.
- **Vulkan**: implemented (2026-09-19). `SDL_Vulkan_LoadLibrary` takes the caller's
  library path, else `SDL_HINT_VULKAN_LIBRARY` (which `SDL_GetHint` reads from the
  environment, so `SDL_VULKAN_LIBRARY=libmeowvulkan.so` switches loader with no
  rebuild), else the system loader. Instance extensions are reported as
  `{VK_KHR_surface, VK_OHOS_surface}` and the surface is created from the external
  OHNativeWindow the bridge publishes. Two things to know before touching it:
  (a) SDL 3.4.22's bundled Khronos headers still predate the OHOS surface extension, so the
  WSI symbols are declared locally in `SDL_ohosvulkan.c` (values match the upstream
  HarmonyOS port and the bridge); (b) the driver deliberately does **not** reproduce the
  bridge's pre-surface window policy (producer geometry pinning + file-driven
  usage/format): the bridge and ArkTS already set both when the surface id is published,
  and the surface plus swapchain come up correctly without it (measured 2026-09-19), so
  the driver stays free of a `libmeowcraftbridge.so` dependency. That policy now lives in
  the bridge as a file-local static used only by the GLFW path.
  `SDL_Vulkan_GetPresentationSupport` is deliberately not
  implemented: SDL then reports "always supported", the same simplification the GLFW
  bridge makes. Evidence: `stuffs/research/sdl/reports/vulkan-mc263.md`.
- **This driver's own logging goes to stderr** (with a best-effort hilog copy): the
  application silences `SDL_Log*` — nothing from SDL core or this driver reaches hilog or
  a log file, even at `WARN` — while stderr provably arrives in the exported log, and
  linking hilog would add a `DT_NEEDED` entry that `build_sdl_meow.sh` deliberately
  rejects. Look for `[jre_stderr] MeowSDL: …`.
- **Motion diagnostics.** The per-event `MeowSDL: BUTTON/MOTION/WARP/GRABMODE` trace
  lines that pinned down the menu→game warp jump (since located in MC's own
  `MouseHandler.accumulatedDX/DY` and accepted) were removed together with the
  bridge-side `meow_trace_*` helpers after that investigation closed.
- Window `Show/Hide/Raise/Focusable/Minimize` are not implemented (external
  window owned by ArkTS).

## 7. Related

- Design/plan: this README (§1–§2) and source comments under `src/video/ohos/`.
- Research reports: `stuffs/research/sdl/reports/*.md` (incl. `vulkan-mc263.md`).
- Upstream reference for OHOS (read-only; only on `main`, entering no 3.4.x release):
  `stuffs/research/sdl/upstream-openharmony/`.
- The jar side (adding the `org.lwjgl.sdl` module): `tools/lwjgl/README.md`.
