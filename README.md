<p align="center">
  <img src="AppScope/resources/base/media/foreground.png" width="120" alt="Harmomeow Craft Launcher">
</p>

<h1 align="center">Harmomeow Craft Launcher</h1>

<p align="center">
  <b>Harmo</b>nyOS + <b>meow</b> — a launcher that runs <b>Minecraft: Java Edition</b> natively on HarmonyOS PCs.<br/>
  <b>Built and run entirely on a HarmonyOS PC.</b>
</p>

<p align="center"><em>HarmonyOS 2in1 (PC) · ArkTS + self-written C/C++ bridge · Minecraft 1.6.x – 26.4</em></p>

<p align="center"><b>English</b> | <a href="README.zh.md">中文</a></p>

---

Harmomeow Craft Launcher targets **HarmonyOS PCs**. It does not rely on an Android compatibility layer and does not modify Minecraft; instead it uses **ArkTS + a self-written native bridge** to connect Minecraft's window / input / rendering / audio to HarmonyOS native capabilities (OHNativeWindow / EGL / input ring / OHAudio). Everything is **transparent and controllable**.

---

# Part 1 · User Guide

## Supported game versions

**Minecraft: Java Edition 1.6.x – 26.4**
(Verified on real hardware: 1.6.1 / 1.6.4 / 1.7.10 / 1.8.9 / 1.12.2 / 1.16.5 / 1.21.10 / 26.1.2 / 26.2 / 26.3 / 26.4 are all playable; 26.4 verified with Fabric Loader 0.20.1 and with NeoForge 26.4.0.34-beta without extra mods (2-in-1); 26.3/26.4 Vulkan also verified on phone)

| Version range | Rendering path | Status |
|---|---|---|
| 1.6.x – 1.12.2 | self-built LWJGL2 + gl4es (GLES) | ✅ |
| 1.13 – 1.16.x | LWJGL 3.4.3 + gl4es (GLES) | ✅ |
| 1.17 – 1.21.x | LWJGL 3.4.3 + system desktop GL (Zink) | ✅ |
| ≥ 1.22 (26.x) | LWJGL 3.4.3 (Vulkan selectable from 26.2, default on ≥ 26.3) | ✅ |
| ≥ 26.3 | self-built SDL3 + `ohos` driver (Vulkan default; GL fallback on 2-in-1/tablet) | ✅ |

## Features

**Game directories**
- Add multiple `.minecraft` directories with custom nicknames; switch between them freely.

**Version management**
- **Download / install vanilla versions online** (BMCLAPI / official mirror switching; release/snapshot/other filtering).
- Per-version **"version isolation"** toggle: saves / options / logs live inside the version folder, isolated from other versions (same model as HMCL / PCL — so `.minecraft` folders are mutually compatible!).
- Per-version **rendering backend** selection (Recommended by version / OpenGLv4 (modern / desktop) / GL4ES (low-version / compatibility) / Vulkan (26.2+ / experimental)); **Recommended defaults to Vulkan on MC ≥ 26.3 (both phones and 2-in-1s)** — GL4ES is for low versions / compatibility.

**Mod loaders**
- **Install Fabric**: next to a vanilla version, pick **Fabric** and a loader version (the list is fetched live from FabricMC metadata — any game version Fabric publishes loaders for). Fabric metadata / libraries come from FabricMC with the **BMCLAPI mirror supported**, and the **mod-loader download source is independent of the game download source**.
- **Install Forge / NeoForge**: next to a vanilla version, install **Forge (MC 1.7 – 1.20.1)** or **NeoForge (MC 1.20.2+)**; each has its own loader version list and a download source independent of the game download source.
- Instances are written in the **HMCL patch-style single-instance layout** (top-level flatten + `patches[]`), so `.minecraft` folders stay **interoperable with HMCL** — HMCL can read instances installed here, and this launcher can launch HMCL-installed Fabric instances.
- Both profile shapes (`inheritsFrom` and HMCL `patches`) are read; each version card shows the detected type: **Vanilla / Forge / NeoForge / Fabric / Legacy Fabric / Unknown**.

**Accounts**
- **Offline accounts**: multiple accounts; UUID and other info shown instantly.
- **Microsoft (premium) sign-in**: OAuth2 **device-code flow** (sign in / auto-refresh / manual refresh / sign out); you must supply your own valid Microsoft Azure client id (AppID).

**Game**
- Separate game window & separate process; you can close the launcher while the game keeps running.
- **Fullscreen** (F11 / video settings).
- **Display scaling**: render resolution = window / N (N = 1x/1.5x/2x/3x/4x); low-res rendering + upscale, to relieve the load on high-DPI screens (a little mercy for the Kirin & Maleoon GPU (￣ω￣;)).
- **Improved transparency (OIT)**: verified on MC 26.4 Fabric + Vulkan; MC 26.3 OIT is experimental (one unreproduced GPU device loss).
- Built-in JRE with one-click extraction; drops some legacy OpenSL ES in favor of HarmonyOS **OHAudio** (low latency).

**Advanced options**: mouse sampling-rate overlay, CPU thread count, max heap, scroll speed, display scaling, Microsoft client_id, etc.

## Known limitations

- **Refresh-rate tier**: the FPS ceiling equals the system display tier ("Dynamic" = 60 / "High" = 90); the app cannot force 90.
- **Mouse grab sampling = display frame rate**: while grabbing (cursor locked) the mouse sampling is tied to the UI frame rate; when not grabbing, native ~500 Hz absolute coordinates pass through (a bit more responsive).
- **Physical F-keys**: the F row may behave oddly; we've done our best 🤪.
- **Native Vulkan backend on MC ≥ 26.2**: the stock KirinX90 Vulkan driver under-reports several extensions MC requires; we route it through our own loader shim (`libmeowvulkan.so`), so the native Vulkan backend is usable (verified on 26.3 and 26.4, on both 2-in-1 and phone; 26.4 Fabric was tested with 58 mods for ~32 minutes).
- **Iris + MC 26.4 native Vulkan**: blocked by this GPU's missing `vertexPipelineStoresAndAtomics`; the 2-in-1 falls back to GL, while phones have no usable GL fallback on MC ≥ 26.3.
- **MC 26.4 verification scope**: Fabric Loader 0.20.1 and NeoForge 26.4.0.34-beta without extra mods are verified; vanilla 26.4 and NeoForge 26.4 with extra mods are not yet separately verified. 26.4 OIT was verified in a short Fabric run.
- **The Vulkan backend is still marked experimental and is selectable on MC ≥ 26.2**: since 2026-12-16 it is the default auto choice on **MC ≥ 26.3 (phone and 2-in-1)**, with GL fallback on 2-in-1/tablet; phones have no usable GL fallback on MC ≥ 26.3, so a native-Vulkan initialization failure leaves no fallback for now. GL4ES is for low versions / compatibility only and is not usable on MC ≥ 26.3 (SDL3).
- **1.16.5 first screen has no text** — honestly no idea why, very bizarre.
- The platform `libGLv4` is **Mesa Zink** (GL-on-Vulkan); occasional 20–70 ms spikes, not solvable at the app layer.
- Older versions (1.4.x / 1.5.x) are unverified and **outside** the support window.
- **We install and support Fabric, Forge (MC 1.7 – 1.20.1) and NeoForge (MC 1.20.2+).** Instances from other launchers outside these ranges (**other Forge / NeoForge versions, Quilt / …**) are shown as “Unknown”, with no promise that they launch.
- **Standalone OptiFine is out of scope** — we support OptiFine only **alongside Forge / LiteLoader**; a standalone OptiFine install (no Forge / LiteLoader) is not supported.
- **On phones, in-app install of Forge ≥ 1.13 and NeoForge 1.20.2+ is unavailable** — installing them needs a tool JVM in a separate process, which `phone` cannot provide; instances installed elsewhere still launch fine.
- **Forge 1.17 – 1.17.1 runs on the bundled Java 26** — HMCL recommends ≤ 17 for this range and we ship no JRE 17 tier, so any trouble in this range on a real device is a known deviation.

## Getting & installing

> **Not on any app store** yet. Build it yourself (see Part 2).

> **Requirements**: HarmonyOS **2-in-1 (PC)** or **phone**, API ≥ 23 (real device API 26 / 7.0.0). 26.3/26.4 native Vulkan has been verified on phone; see “Known limitations” for phone-specific install restrictions. You need an installed copy of Minecraft Java Edition or use **online download**; for **Microsoft sign-in** you must supply your own Azure client_id (see the developer part).

---

# Part 2 · Developer Guide

## Positioning

**An impulsive, experimental launcher that compiles and runs Minecraft: Java Edition on a commercially-available HarmonyOS PC (?! spur-of-the-moment !?)** — connecting Minecraft's GLFW / SDL window, input, GL and OpenAL audio to HarmonyOS native capabilities (OHNativeWindow / EGL / SPSC input ring / OHAudio), with a fully **transparent and controllable** chain.

## Architecture overview

```
ArkTS (entry HAP)                       :game process (separate UIAbility / process)
 ├ directory / version / account / download / settings UI
 └ GameWindow ─ XComponent(surface)
        │  setGameSurface / launchJvm
        ▼
 libmeowjrebridge.so (meowcraftlib)     NAPI: launchJvm / surface / send_* / cursor lock
        │  dlopen(RTLD_GLOBAL)
        ▼
 libmeowcraftbridge.so                  clean-room bridge: EGL/GLCapabilities + SPSC input ring + window/resize/grab
        ▲
        │  dlsym / input ring / meow_environ shared block
 liblwjgl*.so / libSDL3.so              platform bindings (GLFW semantics / SDL3 ohos driver)
        ▼
 JVM (bundled JRE) → version mainClass (vanilla / Fabric / Forge / NeoForge) → Minecraft
```

- **Java side**: official LWJGL modules + our own **clean-room overlay** (GLFW / CallbackBridge / GLCapabilities / RendererInit).
- **Native side**: clean-room `libmeowcraftbridge.so` (provides all `glfw*` semantics), `libmeowjrebridge.so` (NAPI / `JLI_Launch`), `libmeowassets.so` (JRE extraction).
- **Launch chain**: ArkTS stages the classpath (flat `<dir>/*` or a real maven tree), builds the argv and game arguments, then `JLI_Launch`es the JVM directly on the version's `mainClass`.

## Platform & toolchain

- **Target platform**: HarmonyOS 2-in-1, `targetSdkVersion = 6.1.0(23)`, `deviceTypes = ["2in1","tablet","phone"]`; real device **MateBook Fold (Kirin X90)**.
- **Build toolchain**: **DevEco Studio / DevEco Code** and its CLI **`devecocli`**. **The vast majority of this project's artifacts are built by it** — HAP / HSP / HAR, CMake/NDK cross-compilation of the natives, signing, deployment, device management and static analysis. The app build (`hvigor`/`devecocli`) uses the DevEco-bundled `hmos-clt` SDK; manual native rebuilds under `tools/` use the Homebrew OHOS SDK at `$HOME/.harmonybrew/opt/ohos-sdk` (`OHOS_SDK_NATIVE` overrides the native dir).

## This machine's environment (dev machine = target device)

- **Device**: HUAWEI MateBook Fold (2-in-1 PC, ARM aarch64, CPU **Kirin X90**)
- **OS**: **HarmonyOS 7.0.0.105 (SP12C00E100R12P5logpatch09)**
- **IDE / toolchain**: **DevEco Code 0.3.4** (and the CLI `devecocli`)
- **SDK**: `targetSdkVersion / compatibleSdkVersion = 6.1.0(23)`, `modelVersion 6.1.0`; manual/tools SDK: Homebrew `$HOME/.harmonybrew/opt/ohos-sdk`; app build: hvigor's `hmos-clt` SDK
- **How it was made**: developed entirely with **DeepSeek V4 Flash + DeepSeek V4.1 Flash** (AI-assisted)
- Note: on HarmonyOS 7.0.0.105, DevEco Code inside the hiShell **cannot run a JVM correctly yet** → every `javac` step is run manually by a human in a JDK-equipped shell.

## Dependencies

| Component | Version | License | Bundled | Notes |
|---|---|---|---|---|
| OpenJDK / JRE | 26.0.2.1 (official glibc; our binary patches + self-built `libjli`/`libjvm`) | GPL-2.0 + Classpath-Exception | ✅ | Runtime; **fully self-held (zero black box)** — see `tools/jre26/` |
| OpenJDK / JRE (legacy) | 8u504-b01 (Eclipse Adoptium Temurin 8, glibc; our binary patches + self-built `libjli`/`libjvm`) | GPL-2.0 + Classpath-Exception | ✅ | **second bundled JRE (Java 8)** for the legacy segment (Forge ≤ 1.16); **fully self-held (zero black box)** — see `tools/jre8/` |
| LWJGL | 3.4.3 / 2.9.3 | BSD-3 | ✅ | **one modern generation (3.4.3, with the 3.4.x compat shims) + legacy LWJGL2**, selected per MC version |
| OpenAL Soft | 1.24.3 | LGPL-2.0+ | ✅ | OHAudio backend |
| FreeType | 2.13.3 | FTL | ✅ | font rendering |
| SDL3 | `release-3.4.14` (fork) | Zlib | ✅ | platform binding for MC ≥ 26.3 |
| shaderc / SPIRV-Cross | pinned to LWJGL 3.4.3 | Apache-2.0 | ✅ | MC ≥ 26.3 `renderpearl` |
| gl4es | v1.1.7 | MIT | ✅ | fixed-pipeline translation layer for ≤ 1.16 / legacy |
| libffi | 3.8.0 / 3.4.4 | MIT | (linked into lwjgl / JNA native) | LWJGL ≥ 3.4 dependency; JNA 5.15.0 bundles 3.4.4 |
| JNA native | 5.15.0 (native ABI 7.0.2) | Apache-2.0 | ✅ | `libjnidispatch.so` only; the JNA jar comes from the game — MC 26.4 hard-loads JNA at startup |
| oshi | 5.7–6.9 + 7.7.2 FFM + 1.1 | MIT | ✅ | CPU-info patch（7.7.2 FFM 覆盖 `oshi-common`） |
| ASM | 9.9.1 (`org.ow2.asm` ×5) | BSD-3 | ✅ | startup-time ASM override so a Forge generation whose *declared* ASM cannot read the bundled JRE's class files still launches (see [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) §7) |
| gson | 2.13.1 | Apache-2.0 | — | dependency declared by the MC / Fabric / Forge manifests; **no longer shipped in the bundle** |

> Full third-party attributions: [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md); full license texts: [`entry/src/main/resources/rawfile/licenses/`](entry/src/main/resources/rawfile/licenses/); source offer: [`SOURCE-OFFER.md`](SOURCE-OFFER.md).

## Build guide

**The app itself**: open this project in **DevEco** → `devecocli build` (or IDE Build). **Signing material is not committed** — generate it locally via DevEco "Project Structure → Signing Configs → Automatically generate signature".

**Self-built bundled components (`tools/`)**: everything we build or patch ourselves is captured under [`tools/`](tools/), **fully path-parameterized, reusable independently of this project, and byte-reproducible**:

| Tool | Artifact |
|---|---|
| [`tools/lwjgl/`](tools/lwjgl/) | LWJGL single modern generation jar (3.4.3) + 4 natives (incl. `liblwjgl_vma.so`) + `libffi` + extras packing |
| [`tools/lwjgl2/`](tools/lwjgl2/) | legacy LWJGL2 `liblwjgl.so` (MC 1.6–1.12) |
| [`tools/jre26/`](tools/jre26/) | bundled JRE 26 set (`libs/*.so` + `java.home` data image) |
| [`tools/jre8/`](tools/jre8/) | **second** bundled JRE (legacy, Java 8) for Forge ≤ 1.16 |
| [`tools/jre25/`](tools/jre25/) | — (historical recipe: the JRE 25 era; the bundled JRE is now 26 — do not use for the current bundle) |
| [`tools/openal/`](tools/openal/) [`tools/freetype/`](tools/freetype/) [`tools/gl4es/`](tools/gl4es/) [`tools/sdl/`](tools/sdl/) [`tools/shaderc/`](tools/shaderc/) [`tools/jna/`](tools/jna/) [`tools/oshi/`](tools/oshi/) | OpenAL / FreeType / gl4es / SDL3 / shaderc / JNA / oshi |

- **JNA native**: the shipped `libjnidispatch.so` is now the 2026-12-15 rebuild from [`tools/jna/`](tools/jna/) (JNA 5.15.0 + bundled libffi 3.4.4; sha256 `b8f4c4e8…`, 145,024 B). The earlier 2026-09-09 JNA PoC passed the initial 26.4 launch test; the rebuilt native has passed 26.4 launch and normal-exit checks on both 2-in-1 and phone (2026-12-16). On phone, the current `meowjre` / `meowjrelegacy` HSPs must be installed together with the HAP.
- Index: [`tools/README.md`](tools/README.md)
- Convention: **`javac` must be run by a human in a JDK-equipped shell** (DevEco Code in the hiShell cannot use a JVM on HarmonyOS 7.0.0.105 yet); native (CMake / cross-compilation) and python packaging are scriptable.
- **Reproducibility**: same tag + same SDK + same **absolute** build path → **byte-identical** (most artifacts verified with 3× clean rebuilds + `cmp`).

## Production

- **Runtime environment**: HarmonyOS 2-in-1 (PC) or phone, API ≥ 23; phone 26.3/26.4 native Vulkan verified, with the loader-install limits noted above.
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
