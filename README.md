<p align="center">
  <img src="AppScope/resources/base/media/foreground.png" width="120" alt="Harmomeow Craft Launcher">
</p>

<h1 align="center">Harmomeow Craft Launcher</h1>

<p align="center">
  <b>Harmo</b>nyOS + <b>meow</b> — a launcher that runs <b>Minecraft: Java Edition</b> natively on HarmonyOS PCs.<br/>
  <b>Built and run entirely on a HarmonyOS PC.</b>
</p>

<p align="center"><em>HarmonyOS 2in1 (PC) · ArkTS + self-written C/C++ bridge · Minecraft 1.6.x – 26.4.x</em></p>

<p align="center"><b>English</b> | <a href="README.zh.md">中文</a></p>

---

Harmomeow Craft Launcher targets **HarmonyOS PCs**. It does not rely on an Android compatibility layer and does not modify Minecraft; instead it uses **ArkTS + a self-written native bridge** to connect Minecraft's window / input / rendering / audio to HarmonyOS native capabilities (OHNativeWindow / EGL / input ring / OHAudio). Everything is **transparent and controllable**.

---

# Part 1 · User Guide

## Supported game versions

**Minecraft: Java Edition 1.6.x – 26.4.x** (currently up to 26.4.1; support matrix below)

| Version range | Rendering path | Status |
|---|---|---|
| ≥ 26.3 (incl. 26.4.x) | self-built SDL3 + `ohos` driver (Vulkan by default; OpenGL as fallback) | ✅ |
| 26.2 | LWJGL 3.4.3 + system desktop GL (Zink); devices without desktop GL auto-select Vulkan (GL4ES not supported) | ✅ |
| 1.17 – 26.1 | LWJGL 3.4.3 + system desktop GL (Zink) / gl4es core (devices without desktop GL) | ✅ |
| 1.13 – 1.16.x | LWJGL 3.4.3 + gl4es (GLES); on 2-in-1/tablet auto, 1.15.x/1.16.x use system desktop GL (OpenGLv4 compat + `MEOW_GL_QUADS=1`) | ✅ |
| 1.6.x – 1.12.2 | self-built LWJGL2 + gl4es (GLES) | ✅ |

## Features

**Game directories**
- Add multiple `.minecraft` directories with custom nicknames; switch between them freely.

**Version management**
- **Download / install vanilla versions online** (BMCLAPI / official mirror switching; release/snapshot/other filtering).
- Per-version **"version isolation"** toggle: saves / options / logs live inside the version folder, isolated from other versions (same model as HMCL / PCL — so `.minecraft` folders are mutually compatible!).
- Per-version **rendering backend** selection (Recommended by version / OpenGLv4 (modern / desktop) / GL4ES (low-version / compatibility) / Vulkan (26.2+ / experimental)); **Recommended defaults to Vulkan on MC ≥ 26.3** — GL4ES covers 1.17–26.1 (core backend); 26.2+ is not supported (26.2 crashes at startup with GL4ES).

**Mod loaders**
- **Install Fabric**: list of versions is fetched live from FabricMC metadata — any game version Fabric publishes loaders for. Fabric metadata / libraries come from FabricMC with the **BMCLAPI mirror supported**, and the **mod-loader download source is independent of the game download source**.
- **Install Forge / NeoForge**: support **Forge (MC 1.7 – 1.20.1)** & **NeoForge (MC 1.20.2+)**; each has its own loader version list and a download source independent of the game download source.
- Instances are written in the **HMCL patch-style single-instance layout** (top-level flatten + `patches[]`), so `.minecraft` folders stay **interoperable with HMCL** — HMCL can read instances installed here, and this launcher can launch HMCL-installed Fabric instances.
- Both profile shapes (`inheritsFrom` and HMCL `patches`) are read; each version card shows the detected type: **Vanilla / Forge / NeoForge / Fabric / Legacy Fabric / Unknown**.

**Accounts**
- **Offline accounts**: multiple accounts; UUID and other info shown instantly.
- **Microsoft (premium) sign-in**: OAuth2 **device-code flow** (sign in / auto-refresh / manual refresh / sign out); you must supply your own valid Microsoft Azure client id (AppID).

**Game**
- Separate game window & separate process; you can close the launcher while the game keeps running.
- **Fullscreen** (F11 / video settings).
- **Display scaling**: render resolution = window / N (N = 1x/1.5x/2x/3x/4x); low-res rendering + upscale, to relieve the load on high-DPI screens (a little mercy for the Kirin & Maleoon GPU (￣ω￣;)).
- Built-in JRE with one-click extraction; drops some legacy OpenSL ES in favor of HarmonyOS **OHAudio** (low latency).

**Advanced options**:
- mouse sampling-rate overlay, CPU thread count, max heap, scroll speed, display scaling, Microsoft client_id, etc.

## Known limitations

- **Older versions (≤ 1.5.x)** are unverified and **outside** the support window.
- **Refresh-rate tier**: the FPS ceiling equals the system display tier ("Dynamic" = 60 / "High" = 90); the app cannot force 90.
- **Mouse grab sampling = display frame rate**: while grabbing (cursor locked) the mouse sampling is tied to the UI frame rate; when not grabbing, native ~500 Hz absolute coordinates pass through (a bit more responsive).
- **Physical F-keys**: the F row may behave oddly; we've done our best 🤪.
- **Vulkan backend on MC ≥ 26.2**: the stock KirinX90 Vulkan driver under-reports several extensions MC requires; we route it through our own loader shim (`libmeowvulkan.so`), so the native Vulkan backend is basically usable.
- **Vulkan backend is the default auto choice on MC ≥ 26.3**, with desktop-GL fallback on 2-in-1 / tablet; devices without desktop GL have had no usable GL fallback since 26.2 (GL4ES is unavailable on 26.2; the ≥ 26.3 SDL3 path cannot use GL4ES), so a native-Vulkan initialization failure leaves no fallback for now.
- **Iris + MC 26.4 native Vulkan (F106)**: the SPIR-V guard in the shim virtualizes this GPU's missing `vertexPipelineStoresAndAtomics`. Default BSL shader packs run on Vulkan; a pack or option that actually writes storage or issues atomics from vertex / tessellation / geometry stages is rejected — Iris precompile/pipeline fails (`-8`), MC reports a render error, saves the world and leaves the window frozen (close it manually; no automatic fallback). ComplementaryReimagined is disabled by Iris on Vulkan (`RGBA8_SNORM` render target unsupported); Bliss loses the device during a timeline wait (F69 wait; pack/driver issue, root cause undetermined); `MEOW_VK_VP_GUARD=0` restores the old GL/Zink fallback. On MC 26.3, Iris 1.11.6 + a valid shaderpack on Vulkan crashes during RenderSystem init — keep 26.3 on OpenGLv4. MC 26.2 + Vulkan without Iris works.
- **GL4ES** covers 1.17–26.1 (low-version / compatibility path); it is not supported on 26.2+ (26.2 startup crash; 26.3+ uses SDL3).
- **Mesa Zink** — The HarmonyOS `libGLv4` is GL-on-Vulkan; occasional 20–70 ms spikes, not solvable at the app layer.
- **We install and support Fabric, Forge (1.7 – 1.20.1) and NeoForge (1.20.2+).** Instances from other launchers outside these ranges (**other Forge / NeoForge versions, Quilt / …**) are shown as “Unknown”, with no promise that they launch.
- **On phones, in-app install of some Forge / NeoForge loaders is unavailable** — installing them needs a tool JVM in a separate process, which `phone` cannot provide; instances installed elsewhere still launch fine.
- **TV (`tv`) is declared as a device type but not validated end-to-end** — folder selection / persistent directory authorization and the separate-process installer carrier (the same documented in-app Forge ≥ 1.13 / NeoForge limit as phones) need device validation. The app attempts folder selection and authorization directly and degrades via `try/catch` rather than pre-checking syscaps. There is no touch screen; input handling on TV is out of scope for now.
- **Standalone OptiFine is out of scope** — we support OptiFine only **alongside Forge / LiteLoader**; a standalone OptiFine install (no Forge / LiteLoader) is not supported.

## Getting & installing

> **Not on any app store** yet. Build it yourself (see Part 2).

---

# Part 2 · Developer Guide

## Positioning

**An impulsive, experimental launcher that compiles and runs Minecraft: Java Edition on a commercially-available HarmonyOS PC (?! spur-of-the-moment !?)** — connecting Minecraft's GLFW / SDL window, input, GL and OpenAL audio to HarmonyOS native capabilities (OHNativeWindow / EGL / SPSC input ring / OHAudio), with a fully **transparent and controllable** chain.

## Toolchain

- **IDE / toolchain**: dsh web (from HarmonyBrew) and `devecocli`
- **SDK**: HarmonyBrew ohos-sdk & `hmos-clt` SDK bundled by DevEco Studio IDE
- **Build**: app builds in DevEco IDE uses its bundled SDK; manual native rebuilds under `tools/` use the HarmonyBrew OHOS SDK.

## Platform (dev machine == target device)

- **Device**: HUAWEI MateBook Fold (2-in-1 PC, ARM aarch64, CPU **Kirin X90**)
- **OS**: **HarmonyOS 7.0.0.136 (SP8C00E100R12P5log)**
- **Note**: DevEco Code / dsh web inside the hiShell **cannot run a JVM correctly yet** → every `javac` step is run manually by a human in a JDK-equipped shell.

## Dependencies

| Component | Version | License | Bundled | Notes |
|---|---|---|---|---|
| OpenJDK / JRE | 26.0.2.1 (official glibc; our binary patches + self-built `libjli`/`libjvm`) | GPL-2.0 + Classpath-Exception | ✅ | Runtime; **fully self-held (zero black box)** — see `tools/jre26/` |
| OpenJDK / JRE (legacy) | 8u504-b01 (Eclipse Adoptium Temurin 8, glibc; our binary patches + self-built `libjli`/`libjvm`) | GPL-2.0 + Classpath-Exception | ✅ | **second bundled JRE (Java 8)** for the legacy segment — Forge ≤ 1.12.2 (LaunchWrapper, forced Java 8) and Forge 1.13–1.16.x (ModLauncher/Mixin, prefers Java 8); **fully self-held (zero black box)** — see `tools/jre8/` |
| LWJGL | 3.4.3 / 2.9.3 | BSD-3 | ✅ | **one modern generation (3.4.3, with the 3.4.x compat shims) + legacy LWJGL2**, selected per MC version |
| OpenAL Soft | 1.24.3 | LGPL-2.0+ | ✅ | OHAudio backend |
| FreeType | 2.15.0 | FTL | ✅ | font rendering |
| SDL3 | `release-3.4.22` (fork) | Zlib | ✅ | platform binding for MC ≥ 26.3 |
| shaderc / SPIRV-Cross | pinned to LWJGL 3.4.3 | Apache-2.0 | ✅ | MC ≥ 26.3 `renderpearl` |
| gl4es | v1.1.7 | MIT | ✅ | fixed-pipeline (≤ 1.16 / legacy) + GL3 core backend (1.17–26.1) |
| libffi | 3.8.3 / 3.4.4 | MIT | (linked into lwjgl / JNA native) | LWJGL ≥ 3.4 dependency; JNA 5.15.0 bundles 3.4.4 |
| JNA native | 5.15.0 (native ABI 7.0.2) | Apache-2.0 | ✅ | `libjnidispatch.so` only; the JNA jar comes from the game — MC 26.4 hard-loads JNA at startup |
| oshi | 5.7–6.9 + 7.7.2 FFM + 1.1 | MIT | ✅ | CPU-info patch（7.7.2 FFM 覆盖 `oshi-common`） |
| ASM | 9.9.1 (`org.ow2.asm` ×5) | BSD-3 | ✅ | startup-time ASM override so a Forge generation whose *declared* ASM cannot read the bundled JRE's class files still launches (see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) §7) |
| gson | 2.13.1 | Apache-2.0 | — | dependency declared by the MC / Fabric / Forge manifests; **no longer shipped in the bundle** |

> Full third-party attributions: [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md); full license texts: [`entry/src/main/resources/rawfile/licenses/`](entry/src/main/resources/rawfile/licenses/); source offer: [`SOURCE-OFFER.md`](SOURCE-OFFER.md).

## Build guide

**The app itself**: open this project in **DevEco** → `devecocli build` (or IDE Build). **Signing material is not committed** — generate it locally via DevEco "Project Structure → Signing Configs → Automatically generate signature".

**Self-built bundled components (`tools/`)**: everything we build or patch ourselves is captured under [`tools/`](tools/), **fully path-parameterized and reusable independently of this project**; the reproducibility goal is **same-environment byte-identical output** (see the native-reproducibility section in [`tools/README.md`](tools/README.md)):

| Tool | Artifact |
|---|---|
| [`tools/lwjgl/`](tools/lwjgl/) | LWJGL single modern generation jar (3.4.3) + 4 natives (incl. `liblwjgl_vma.so`) + `libffi` + extras packing |
| [`tools/lwjgl2/`](tools/lwjgl2/) | legacy LWJGL2 `liblwjgl.so` (MC 1.6–1.12) |
| [`tools/jre26/`](tools/jre26/) | bundled JRE 26 set (`libs/*.so` + `java.home` data image) |
| [`tools/jre8/`](tools/jre8/) | **second** bundled JRE (legacy, Java 8) for Forge ≤ 1.12.2 and Forge 1.13–1.16.x |
| [`tools/jre25/`](tools/jre25/) | — (historical recipe: the JRE 25 era; the bundled JRE is now 26 — do not use for the current bundle) |
| [`tools/openal/`](tools/openal/) [`tools/freetype/`](tools/freetype/) [`tools/gl4es/`](tools/gl4es/) [`tools/sdl/`](tools/sdl/) [`tools/shaderc/`](tools/shaderc/) [`tools/jna/`](tools/jna/) [`tools/oshi/`](tools/oshi/) | OpenAL / FreeType / gl4es / SDL3 / shaderc / JNA / oshi |

> Non-build test helpers (not shipped): see **“测试与验证入口”** in [`tools/README.md`](tools/README.md) for the 7 host regression suites, commands and boundaries; device-side UI tests use [`tools/devecocli/`](tools/devecocli/) (`gameview.py`). Device tests require owner authorization.

- Index: [`tools/README.md`](tools/README.md)
- Convention: **`javac` must be run by a human in a JDK-equipped shell** (DevEco Code in the hiShell cannot use a JVM on HarmonyOS 7.0.0.136 yet); native (CMake / cross-compilation) and python packaging are scriptable.
- **Reproducibility**: default = **same environment** (same source + toolchain/path/environment fingerprint; see the native-reproducibility section in [`tools/README.md`](tools/README.md)) → **byte-identical**. Same tag/SDK/path alone is not enough; cross-machine or changed SDK/path is not promised.
- **Deploy order (3 packages)**: build with `devecocli build --modules entry meowjre meowjrelegacy`; install the two JRE HSPs (`meowjre`, `meowjrelegacy`) first, then the `entry` HAP. `meowcraftlib` / `meowlwjgls` are HARs compiled into the HSPs and are not installed separately. Do not install only the HAP: on 26.4 that can leave the old JRE HSP without the current JNA native and fail with `Loading JNA`. After changing natives, clean the module build and rebuild the HSPs. For a same-version reinstall install HSPs then HAP; when increasing `versionCode` install HAP then HSPs.

## License

The **original code of this project is MIT** (see [`LICENSE`](LICENSE)); bundled third-party components keep their own licenses (see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)).

## Non-affiliation

See [`TRADEMARKS.md`](TRADEMARKS.md) for trademark / non-affiliation notices. Minecraft is a trademark of Mojang / Microsoft; this project **does not distribute the game itself**.

## Acknowledgements

During design and implementation we studied the behavior and design of several **launcher projects** (to align on the directory model, install flow, accounts and version isolation; some of which we also use as our own daily drivers on Windows / HarmonyOS):

- **HMCL** (Hello Minecraft! Launcher) — directory model / vanilla install / accounts & version isolation
- **PojavLauncher** — the idea of a platform bridge for running Minecraft off-desktop platforms
- **Amethyst** (Pojav family) — LWJGLX / platform-adaptation reference
- **HomoLauncher** — a HarmonyOS launcher reference
- **PCL (Plain Craft Launcher, Windows)** — we admire its **design aesthetics and interaction**, and use it as our daily driver on Windows

These projects — shared selflessly on the internet, whether **open-source or not** — have brought joy to countless players and given every developer who ventures into this field **a solid starting point**.

Thanks as well to the Minecraft community and to the authors/contributors of these projects.

> Note: **PCL is closed-source**; HMCL / Pojav / Amethyst / HomoLauncher are mostly GPL-family. **This project includes none of their code** (a clean-room implementation) — this acknowledgement is a research & design tribute only, and does not constitute use of, or derivation from, their code.
