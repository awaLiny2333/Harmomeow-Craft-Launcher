# tools/ — 自编资产构建工具（总索引）

> **非构建例外**：[`devecocli/`](devecocli/README.md) 是设备测试辅助（不产出随包件）：
> `gameview.py` 按 `devecocli` 的窗口/display 抓取游戏内容、叠加显示坐标网格、检测候选按钮（非 OCR）；
> 8 个宿主回归套件（`glv4/*` 6 个 + `vulkan/vp-guard-test/` + `gl4es/tests/test_max_level.c`）及运行命令见下方**「测试与验证入口」**。

本目录把 Meowcraft **所有自编/魔改随包件**的构建与打包固化下来，每个子目录自成一体、**路径全参数化**
（不假设调用者布局），可脱离本工程复用。可复现目标是**同环境逐字节可复现**
（同源码 + 同工具链/路径/环境指纹；跨机/换 SDK/换路径不保证），见各 README 的校验和。

> 约定：**javac 必须由人跑**（沙箱内 shell 无可用 JVM）；native(C/C++/CMake/交叉编译) 与 python 打包 agent 可跑。
> 所有临时/调研产物进 `stuffs/`（勿用 `~/deveco/`）。

## 1. 外部源码仓（`ref/`，工作区级，不入 app 仓库）

| 仓 | 上游 | 用到的 tag | 获取 |
|---|---|---|---|
| `ref/lwjgl3` | https://github.com/LWJGL/lwjgl3.git | `3.4.3` | `git clone https://github.com/LWJGL/lwjgl3.git ref/lwjgl3`（含全部 tag；3.4.3 另建 worktree，见 tools/lwjgl） |
| `ref/lwjgl` | https://github.com/LWJGL/lwjgl.git | commit `2df01dd7`（`lwjgl2.9.3-19-g2df01dd7`） | `git clone https://github.com/LWJGL/lwjgl.git ref/lwjgl`（**LWJGL2**，服务 MC **1.6.x–1.12.2**，见 `tools/lwjgl2/`） |
| `ref/gl4es` | https://github.com/ptitSeb/gl4es.git | `v1.1.7`（`v1.1.6-91-g81547d98`） | `git clone https://github.com/ptitSeb/gl4es.git ref/gl4es`（见 `tools/gl4es/`） |
| `ref/openal-soft` | https://github.com/kcat/openal-soft.git | `1.24.3` | `git clone https://github.com/kcat/openal-soft.git ref/openal-soft` |
| `ref/freetype` | https://gitlab.freedesktop.org/freetype/freetype | `VER-2-15-0` | 见 `tools/freetype/` |
| `ref/oshi` | https://github.com/oshi/oshi | 多版本 | 见 `tools/oshi/` |
| `ref/SDL` + `ref/SDL-3.4.22` | https://github.com/libsdl-org/SDL.git | `release-3.4.22` | `git clone … ref/SDL` → `git -C ref/SDL worktree add --detach "$WS/ref/SDL-3.4.22" release-3.4.22`（`$WS` = 工作区根；**必须绝对路径**，见 §4「worktree 路径基准」） |
| `ref/jdk26u` | https://github.com/openjdk/jdk26u.git | `jdk-26.0.2.1-ga` | **JDK 26 更新仓**（26.0.x 不在主线 `openjdk/jdk`！）——随包 JRE 自编件的精确源，见 `tools/jre26/` |
| `ref/jna` | https://github.com/java-native-access/jna.git | `5.15.0`（commit `fad4d1dc4e791f8083d6a3afa28a3ea8bdcbe0ee`） | `tools/jna/rebuild_for_meowcraft.sh` **自动 clone**（JNA 5.15.0 源码 + 自带 libffi 3.4.4） |
| `ref/{shaderc,glslang,SPIRV-Tools,SPIRV-Headers,spirv-cross}` | google/shaderc、KhronosGroup/* | 按官方 LWJGL natives 的 `.git` 标记钉修订 | `tools/shaderc/rebuild_for_meowcraft.sh` **自动 clone**（见 `tools/shaderc/README.md`） |

**其它外部输入**（按需下载，见各 README）：libffi 源码 tarball（`https://github.com/libffi/libffi/releases/download/v3.8.3/libffi-3.8.3.tar.gz`）、
LWJGL/jspecify 走 Maven Central（脚本自动下载 + `.sha1` 校验）、OHOS SDK（`$HOME/.harmonybrew/opt/ohos-sdk/native`，可用 `$OHOS_SDK_NATIVE` 覆盖）。

**JRE 收编输入**（见 `tools/jre26/`）：官方 OpenJDK **26.0.2.1**（aarch64 Linux，**glibc**，来自 `https://jdk.java.net/archive/`）
tar（`openjdk-26.0.2.1_linux-aarch64_bin.tar.gz`，sha256 `b96b265a4a1a36c02454148891aa58ca63303cbc2d1b7979c33b4fe99e09117b`）
+ OpenJDK 源码 **`https://github.com/openjdk/jdk26u`**（**更新仓**）的 **`jdk-26.0.2.1-ga`** tag（供自编 `libjli`+`libjvm`；
commit `d55edf1cba61…`，**与官方件 `release` 的 `SOURCE=git:d55edf1cba61` 精确对齐**）
+ 用户提供的 **openEuler 24.03 aarch64 容器**（编 `libjvm`；设备不能执行编译产物）。
+ **Java 类补丁走 `--patch-module`**（不换 `jmod`/不动模块哈希）：随包 JRE 数据含 `lib/patch/jdk.zipfs/**`
  （`jdk.zipfs` 的 `ZipFileSystem.sync()` best-effort-chmod 类补丁，解手机用户存储 FUSE 拒 chmod 致 Fabric remap 崩），
  由容器脚本 `tools/jre26/linux_build_zipfs_patch.sh` 编出、`rebuild_for_meowcraft.sh --zipfs-patch <dir>` 投放到 `home/lib/patch/jdk.zipfs/`，
  启动器加 `--patch-module jdk.zipfs=<JRE数据>/lib/patch/jdk.zipfs`。见 `tools/jre26/README.md` §6。**零黑箱。**

**第二套 JRE（legacy 段）输入**（见 `tools/jre8/`）：Eclipse Adoptium **Temurin 8u504-b01**（aarch64 Linux，**glibc**，JDK 全量）
tar（`OpenJDK8U-jdk_aarch64_linux_hotspot_8u504b01.tar.gz`，sha256 `57b7ed8af9d48542bb49ff7894448040b17bea0a48b41677d11ecaec6129768d`）
+ 源码 **`https://github.com/openjdk/jdk8u`** @ `jdk8u504-b01`（commit `4efe3643`）→ `ref/jdk8u`
（服务 **Forge ≤1.12.2 LaunchWrapper（强制 Java 8）+ 1.13–1.16.x ModLauncher/Mixin（偏好 Java 8）**；为什么必须 ≤13 见该 README §0）。

## 2. 工具清单

| 工具 | 产出 | 说明 |
|---|---|---|
| `lwjgl/` | `lwjgl-3.4.3.jar`、`liblwjgl_343{,_opengl,_stb}.so`、`liblwjgl_vma.so`、`libffi.a`、`meowcraft_extras.tar.gz` | LWJGL 现代**单代 3.4.3**（含 3.4.x 兼容 shim；旧 3.3.3 已于 2026-09-14 退役）；含净室 overlay、GLCapabilities 生成器、libffi 交叉编、`install_natives.sh`（扁平目录治理）、多件打包 |
| `lwjgl2/` | `liblwjgl.so` | 自编 **LWJGL2** OHOS native（aarch64 裸名 `liblwjgl.so`，不带后缀）；**MC 1.6.x–1.12.2** 的 legacy 平台绑定（JNI_VERSION=19 跨 2.9.x 稳定）；只编 native，不重编 MC 的 `lwjgl-2.9.x.jar` |
| `gl4es/` | `libgl4es.so` | 自编 **gl4es v1.1.7** OHOS 移植（桌面 GL → 原生 GLES 翻译层）；**MC ≤1.16 固定管线**（含 1.6.x–1.12.2，经 LWJGL2 `extgl` 取址）与 **1.17–26.1 的 GL3 core 后端**（26.2+ 不支持） |
| `openal/` | `libopenal.so` | OpenAL Soft **1.24.3** OHOS 移植（OHAudio 默认后端 + 导出 `ALC_SOFT_system_events`） |
| `freetype/` | `libfreetype.so` | FreeType 2.15.0 OHOS 交叉编（安全升级） |
| `jre26/` | 随包 JRE 集（`libs/*.so` + `java.home` 数据） | **魔改官方 OpenJDK 26.0.2.1(glibc) 跑 OHOS(musl)，零黑箱**：官方 26 lib **原地改 `.dynstr`** + `libc6.so` 兼容层 + **自编 `libjli`** + **自编 `libjvm`**（openEuler 容器编，两件均带 OHOS 分体 patch，源 = 更新仓 `jdk26u` @ `jdk-26.0.2.1-ga`）；数据经 jlink 瘦身；另含 `lib/patch/jdk.zipfs`（best-effort chmod 类补丁，`--patch-module` 投放，见该 README §6）。见 `tools/jre26/README.md` |
| `jre25/` | —（历史配方） | **25 时代**的随包 JRE 配方/溯源（已发布版本）；随包 JRE 已升级到 26，**勿用于当前随包**。见 `tools/jre25/README.md` |
| `jre8/` | **第二套** JRE 集（legacy：Forge ≤1.12.2 + 1.13–1.16.x） | **魔改官方 Temurin 8u504(glibc) 跑 OHOS(musl)**：官方 8 lib 原地改 `.dynstr` + `libc6.so` 兼容层（+5 个 JDK8 专有符号）+ **自编 `libjli`**（launcher 在 `jdk/src/{share,solaris}/bin`，需 `ergo.c`+`-DLIBARCHNAME`）+ **自编 `libjvm`**（容器编，除 `java.home`/`dll_dir` 外还 pin NPTL——musl 的 `confstr` 会让上游误判 LinuxThreads）。**不做 rt.jar 裁剪**：官方 `rt.jar` 条目全 STORED，照搬的数据 tar 仅 30.8 MiB（比 26 那套 39.3 MiB 还小）。已入包（`meowjrelegacy` HSP，25 so + 数据 tar）；见 `tools/jre8/README.md` |
| `sdl/` | `libSDL3.so` | 自编 OHOS **SDL3**（fork tag `release-3.4.22`）+ 自研 **`ohos` 驱动**（窗口/EGL/输入/grab/**Vulkan WSI**）；**MC ≥26.3** 的平台绑定 |
| `shaderc/` | `libshaderc.so`、`libspirv-cross.so` | 自编（glslang/SPIRV-Tools 静态并入；按官方 natives `.git` 钉修订）；**MC ≥26.3 `renderpearl`** 用；26.4 起强制导出 SPIRV-Tools C API 全量 68 个 `spv*`（SPV 着色器校验） |
| `jna/` | `libjnidispatch.so` | **JNA 5.15.0 native**（ABI 7.0.2；自带 libffi 3.4.4；JNI 头由 Python 生成，不依赖 JVM）。MC 26.4 启动期硬加载 JNA。当前随包件 = 2026-12-15 本配方产物（`b8f4c4e8…`，145,024 B）；首次 26.4 验证用的是 2026-09-09 PoC，2026-12-15 换装后 26.4 启动/窗口交互已实测通过 |
| `oshi/` | `oshi-core-<v>-meow.jar` ×10 + `oshi-common-7.7.2-meow.jar` | CPU 拓扑合成补丁；**现代 `oshi-core` 9 项 + OSHI 7.7.2 FFM `oshi-common` 1 项 + legacy `oshi-core-1.1`（MC 1.16.x）** |
| ~~`meow-launcher/`~~ | ~~`launcher.jar`~~ | **已删除 2026-10-01**（净室 `meow.launcher`/`MeowClassLoader` 退役：老 Forge 只走 Java 8 档、主类一律直启） |
| ~~`relocate_gson.py`~~ | ~~`gson-for-launcher.jar`~~ | **已删除 2026-10-01**（只服务 launcher.jar 的 gson shade，随其退役） |
| ~~`slim_jre_data.py`~~ | ~~`meow_jre*.tar.gz`~~ | **已删除 2026-09-18**（旧 JRE 时代工具，代码卫生清理时随废弃项移除）。现用 `tools/jre26/linux_slim_jre.sh`（jlink 裁 modules）+ `tools/jre26/pack_jre_data.py`（确定性打包） |
| `oshi/pack_jar.py` | — | **确定性** jar 打包器（lwjgl/oshi 共用） |
| `oshi/pack_overlay_jar.py` | — | 把编译出的 class overlay 到上游 jar（保留 manifest/module-info/services；OSHI 7.x FFM） |
| `lwjgl/build_lwjgl_core_aligned_alloc_fix.sh` | `liblwjgl_343.so`（F2 对齐修复） | 单件重编 core：把 `posix_memalign` 前的 `alignment` clamp 到 `>= sizeof(void*)`（OHOS musl 对 `alignment < 8` 返 EINVAL）。详见下方「单件脚本」 |
| `lwjgl/build_lwjgl_vma.sh` | `liblwjgl_vma.so`（`--release` 默认 / `--diagnostic`） | 参数化自编 VMA：release = 随包纯净件（逐字节一致）；diagnostic = 带 `[vma]` 诊断串、**不随包**。详见下方「单件脚本」 |

> **JNA native（2026-12-15 换装）**：`tools/jna/` 已收编 JNA 5.15.0 + 自带 libffi 3.4.4 的构建链路
> （native ABI 7.0.2），配方两次干净重建一致：sha256 `b8f4c4e8…`，145,024 B。**该产物已替换随包件**
> （`libs/meowlwjgls/libs/arm64-v8a/libjnidispatch.so`、`natives.manifest`，并已重做两个 JRE HSP）；
> 2026-09-09 的 PoC（`7f7ce2ea…`，170,264 B）是 26.4 首次启动验证所用的版本。换装后的 26.4 已于
> 2026-12-15 启动到标题界面并通过窗口/鼠标交互实测。机制/证据见 [`tools/jna/README.md`](jna/README.md)。

**单件重编 / 诊断脚本（native；均可独立跑通，`ref/` 只读）**：

- **`lwjgl/build_lwjgl_core_aligned_alloc_fix.sh`（F2 对齐 clamp）**
  - **用途**：重编 LWJGL core，在生成的 `__aligned_alloc` 里把 `alignment` clamp 到 `>= sizeof(void*)`（修 OHOS musl `posix_memalign` 对小对齐返 EINVAL——VMA 用 `alignof(RegionInfo)==2` 申请 32 MiB 块页表 ⇒ `memset(NULL,…)` SIGSEGV）。
  - **何时需要**：换 LWJGL core 源码/tag 重编、或怀疑该修复丢失时。
  - **与随包产物**：产出即随包 `liblwjgl_343.so`（`e0e321b2…`）；本机旧件备份在 `stuffs/research/vulkan/fixes/liblwjgl_343.so.pre-f2`（`16298280…`）。
  - **如何自证**（base 脚本环境无关：`--src`/`--sdk-native`/`--work`/`--libffi-a` 全由参数传入）：默认只编不装，跑完除断言导出集与随包**集合一致**外，还会把 `<work>/out/liblwjgl.so` 与随包 `libs/meowlwjgls/libs/arm64-v8a/liblwjgl_343.so` 做**逐字节 `cmp`**（输出 `IDENTICAL` 才算通过；链接器把绝对输出路径写进二进制，故 `--work` 必须是构建随包件时的那个路径，本机 = `stuffs/research/lwjgl_f2_align`）；加 `--install` 才落盘 + 更新 `natives.manifest`（`--install` 的备份落在 `<work>/liblwjgl_343.so.pre-f2`）。
- **`lwjgl/build_lwjgl_vma.sh`（VMA 参数化：`--release` 默认 / `--diagnostic`）**
  - **用途**：自编 `liblwjgl_vma.so`（MC 的所有 Vulkan 分配都走 VMA；LibVma 无 override key ⇒ 缺件是硬失败 "Failed to create VMA allocator"）。VMA 只从 Java 拿 Vulkan 函数指针 ⇒ 无 Vulkan `DT_NEEDED`，libc++ 静态链入（`DT_NEEDED` 仅 `libc.so`）。
  - **何时需要**：VMA 模块重编/升级。`--diagnostic` 仅用于排查函数表 NULL / `memset` 野指针，**不随包**。
  - **与随包产物**：**release 模式与随包 `liblwjgl_vma.so` 逐字节一致**（`479a619f…`）；随包的是 release，随包件**不含任何 `[vma]` 串**。release 的可复现性同其它 native：链接器把绝对输出路径写进二进制，故只有用构建该随包件时的那个 `--work`（本机 = `stuffs/research/vulkan/vma_build`）才逐字节一致。
  - **如何自证**（base 脚本环境无关：`--src`/`--sdk-native` 必填、`--work` 默认 `${TMPDIR:-/tmp}/vma_build`）：`sh tools/lwjgl/build_lwjgl_vma.sh --src <lwjgl3> --sdk-native <sdk/native> --work <work> && cmp <work>/out/liblwjgl_vma.so Harmomeow-Craft-Launcher/libs/meowlwjgls/libs/arm64-v8a/liblwjgl_vma.so && echo IDENTICAL`（本机 `--src ref/lwjgl3`、`--work stuffs/research/vulkan/vma_build`）；`--diagnostic` 产物必须 **sha 不同**且 `strings … | grep '\[vma\]'` 命中。

## 测试与验证入口（宿主回归 / 设备辅助）

本目录的测试均为**手工触发的宿主回归**：仓库内**无 CI、无 `ohosTest`**/设备测试工程。宿主回归不替代实机验收；设备侧 UI / 日志 / 行为测试须取得拥有者授权。**共 8 个宿主套件**（在 `Harmomeow-Craft-Launcher/` 根执行；需 `clang` + 宿主 C 运行库——多数套件支持 `CC` 覆盖，但 `glsl-opt` 的 `run.sh` 硬编码 `clang`（`quads` 的 `run.sh` 支持 `CC`，Windows 另有 `run.ps1`）；各套件覆盖细节见各自 README）：

| 套件 | 命令 | 覆盖 / 备注 |
|---|---|---|
| [`glv4/shader-rewrite-test/`](glv4/shader-rewrite-test/README.md) | `sh tools/glv4/shader-rewrite-test/run.sh` | GLv4 shader 改写（650 checks） |
| [`glv4/quads-test/`](glv4/quads-test/README.md) | `sh tools/glv4/quads-test/run.sh`（Windows 另有 `run.ps1`） | QUADS 兼容 + perf 桩（4 平台宏 + `-DMEOW_PERF_HOOKS`） |
| [`glv4/snorm-rt-test/`](glv4/snorm-rt-test/README.md) | `sh tools/glv4/snorm-rt-test/run.sh` | SNORM RT 策略（35 checks） |
| [`glv4/snorm-guard-test/`](glv4/snorm-guard-test/README.md) | `sh tools/glv4/snorm-guard-test/run.sh` | SNORM guard 集成（35 checks） |
| [`glv4/glsl-opt-test/`](glv4/glsl-opt-test/README.md) | `sh tools/glv4/glsl-opt-test/run.sh`（可加 `--sanitize`；Windows 另有 `run.ps1`） | 零权重 mix 早退分析（182 checks） |
| [`glv4/perf-test/`](glv4/perf-test/README.md) | `sh tools/glv4/perf-test/run.sh`（可加 `--sanitize`） | 清屏 / 延迟清屏状态机（6141 checks/构建；默认 O2 + UBSan 两轮） |
| [`vulkan/vp-guard-test/`](vulkan/vp-guard-test/README.md) | `sh tools/vulkan/vp-guard-test/run.sh` | Vulkan VP 守卫（119 checks；脚本自带 plain + ASan/UBSan，任意 cwd 可跑） |
| [`gl4es/tests/test_max_level.c`](gl4es/tests/test_max_level.c) | **无 runner**；按文件头编译运行（见下） | `GL_TEXTURE_MAX_LEVEL` 判定辅助（43 checks） |

`gl4es/tests/test_max_level.c` **没有 runner 脚本**（无 `run.sh`）；任何 C99 编译器/宿主均可，文件头示例为本机 OHOS SDK clang：

```sh
SDK="${OHOS_SDK_NATIVE:-$HOME/.harmonybrew/opt/ohos-sdk/native}"
"$SDK/llvm/bin/clang" --target=aarch64-linux-ohos --sysroot="$SDK/sysroot" \
  -I tools/gl4es/deltas/glcore/src/gl \
  tools/gl4es/tests/test_max_level.c -o /tmp/test_max_level
/tmp/test_max_level
```

设备侧测试辅助：`tools/devecocli/`（`gameview.py`：窗口 / 布局 / 截图 / 输入 / 日志等）见其 README；宿主回归通过数随代码演进以各 README 为准；失败判据 = 退出码非 0 或输出非预期。

## 3. 从零复现顺序（关键产物）

外部 SDK/仓就位后（§1）：

```sh
SDK="${OHOS_SDK_NATIVE:-$HOME/.harmonybrew/opt/ohos-sdk/native}"   # native SDK dir
WS="$(pwd)"                                                 # workspace root (Meowcraft/)
# A. LWJGL 单代 3.4.3（javac 那步由人跑；见 tools/lwjgl/README.md）
sh tools/lwjgl/build_libffi.sh --src stuffs/research/libffi/libffi-3.8.3 \
    --sdk-native $SDK --out stuffs/research/libffi/out-ohos            # ① libffi 3.8.3（3.4.x natives 用）
git -C ref/lwjgl3 worktree add --detach "$WS/ref/lwjgl3-3.4.3" 3.4.3          # ② 3.4.3 源码树（$WS = 工作区根；绝对路径见 §4）
sh tools/lwjgl/build_lwjgl_jar.sh --version 3.4.3 --work "$WS/stuffs/research/lwjgl_build-3.4.3-v7" \
    --overlay tools/lwjgl/deltas/overlay --overlay tools/lwjgl/deltas/overlay-3.4.3   # ③ 3.4.3 jar（人跑 javac）；≥3.4.x 自动补 sdl/vma/spvc/shaderc 模块（MC 26.3）
    #   当前随包 jar 即 `lwjgl_build-3.4.3-v7/out/lwjgl.jar` 产物（见 tools/lwjgl/README.md §3）；`lwjgl_build-3.4.3-v6/`（`970dbec8…`）与 `lwjgl_build-3.4.3/` 为历史构建
sh tools/lwjgl/rebuild_for_meowcraft.sh 3.4.3                                # ④ 3.4.3 natives → liblwjgl_343{,_opengl,_stb}.so（自动带 libffi）
# （natives 由 install_natives.sh 统一命名 + 维护 libs/meowlwjgls/libs/natives.manifest；勿手工拷/改名）

# A0. 单件重编 / 诊断脚本（可选；详见 §2 末「单件脚本」）。三者 base 脚本路径全参数化，下为本机（$WS = 工作区根）用法：
sh tools/lwjgl/build_lwjgl_core_aligned_alloc_fix.sh --src "$WS/ref/lwjgl3" --sdk-native "$SDK" \
    --work "$WS/stuffs/research/lwjgl_f2_align" --libffi-a "$WS/stuffs/research/libffi/out-ohos/libffi.a"  # F2 对齐修复（默认只编；--install 才随包 + 更新 manifest）
sh tools/lwjgl/build_lwjgl_vma.sh --src "$WS/ref/lwjgl3" --sdk-native "$SDK" \
    --work "$WS/stuffs/research/vulkan/vma_build"             # VMA release（应与随包 liblwjgl_vma.so 逐字节一致）
#   sh tools/lwjgl/build_lwjgl_vma.sh --src "$WS/ref/lwjgl3" --sdk-native "$SDK" --diagnostic   # 诊断版（带 [vma] 串；勿随包）

python3 tools/lwjgl/pack_extras.py --base-tar entry/.../rawfile/meowcraft_extras.tar.gz \
    --drop-prefix launcher.jar --drop-prefix gson-for-launcher.jar --drop-prefix asm9 \
    --jar lwjgl-3.4.3.jar=… \
    --jar asm9/asm-9.9.1.jar=… --jar asm9/asm-analysis-9.9.1.jar=… --jar asm9/asm-commons-9.9.1.jar=… \
    --jar asm9/asm-tree-9.9.1.jar=… --jar asm9/asm-util-9.9.1.jar=… \
    --out entry/.../rawfile/meowcraft_extras.tar.gz   # ⑤ 组包（含随包 ASM 9.9.1 ×5，落 `asm9/` 子目录；不再含 launcher/gson）

# A2. legacy 随包件（MC 1.6.x–1.16.x）
#   LWJGL2 native：**MC 1.6.x–1.12.2 由 tools/lwjgl2/ 的 liblwjgl.so 支持**（见 tools/lwjgl2/README.md）
git -C ref/lwjgl apply tools/lwjgl2/patches/0001-generator-filer-bypass.patch   # ① 一次性本地补丁
sh tools/lwjgl2/generate_sources.sh --src ref/lwjgl                              # ② 生成源码（人跑 javac）
sh tools/lwjgl2/build_lwjgl2_meow.sh --src ref/lwjgl --sdk-native $SDK \
    --out stuffs/research/lwjgl2/out --with-display                                         # ③ 编 liblwjgl.so（stage 2）
sh tools/lwjgl/install_natives.sh --native liblwjgl.so=stuffs/research/lwjgl2/out/liblwjgl.so  # ④ 随包（tag common）
#   gl4es：≤1.16 FPE + 1.17–26.1 GL3 core 的 GL→GLES 翻译层（1.6.x–1.12.2 经 LWJGL2 extgl；见 tools/gl4es/README.md）
sh tools/gl4es/rebuild_for_meowcraft.sh                                        # libgl4es.so
sh tools/lwjgl/install_natives.sh --native libgl4es.so=stuffs/research/gl4es/out/libgl4es.so

# B. 其它随包件
sh tools/openal/rebuild_for_meowcraft.sh 1.24.3          # libopenal.so（默认 tag）
sh tools/sdl/rebuild_for_meowcraft.sh                    # libSDL3.so（fork release-3.4.22；需先建 ref/SDL-3.4.22，见 §1）
sh tools/shaderc/rebuild_for_meowcraft.sh                # libshaderc.so + libspirv-cross.so（自动 clone ref/ 五仓并钉修订；libshaderc 强制导出 68 个 spv*）
#   随包（均 gen-agnostic，manifest tag `common`）：
sh tools/lwjgl/install_natives.sh --sdl stuffs/research/sdl/out/libSDL3.so
sh tools/lwjgl/install_natives.sh --native libshaderc.so=stuffs/research/shaderc/out/libshaderc.so
sh tools/lwjgl/install_natives.sh --native libspirv-cross.so=stuffs/research/shaderc/out/libspirv-cross.so
#   JNA native（MC 26.4 启动期硬加载；配方见 tools/jna）：
sh tools/jna/rebuild_for_meowcraft.sh
sh tools/lwjgl/install_natives.sh --native libjnidispatch.so=stuffs/research/jna/out/libjnidispatch.so
#   当前随包件 = 2026-12-15 配方产物（sha b8f4c4e8…）；旧 2026-09-09 PoC 仅用于
#   26.4 首次验证；换装后的 26.4 启动已于 2026-12-15 实测通过。
sh tools/oshi/build_oshi_meow.sh …                       # ≤6.x oshi-core 现代 ×9（+ legacy 1.1，见 tools/oshi/README.md）
sh tools/oshi/rebuild_common_for_meowcraft.sh 7.7.2      # OSHI 7.x FFM（26.4 的 oshi-common）
# JRE 集（魔改官方 glibc 件跑 OHOS，零黑箱；完整步骤见 tools/jre26/README.md 的「复现」）
#   0) 输入：解官方 tar 到 stuffs/research/jdk26/_inspect；clone **更新仓** openjdk/jdk26u → ref/jdk26u，
#      再 worktree jdk26u-src @ `jdk-26.0.2.1-ga`（26.0.x 不在主线 openjdk/jdk）
#   1) 容器(openEuler/aarch64)：装环境 + 编 libjvm(glibc) +（仅换官方输入时）jlink 瘦 modules + 编 jdk.zipfs 补丁类
sh tools/jre26/linux_bootstrap.sh              # 容器内：装工具链 + boot JDK
sh tools/jre26/linux_build_jvm.sh              # 容器内：out-linux/libjvm.so（glibc，可复现；默认源 ref/jdk26u）
sh tools/jre26/linux_slim_jre.sh               # 容器内：out-linux/modules.slim（仅换官方输入时需要）
sh tools/jre26/linux_build_zipfs_patch.sh      # 容器内：out-linux/zipfs-patch/（36 个 jdk.zipfs 类，best-effort chmod）
#   2) 宿主：组装（魔改 26 官方件 + 自编 libc6/libjli + 魔改 libjvm + 数据瘦身 + zipfs 类补丁）
sh tools/jre26/rebuild_for_meowcraft.sh \
    --official-jdk stuffs/research/jdk26/_inspect/jdk-26.0.2.1 \
    --jdk-src      stuffs/research/jdk26/jdk26u-src \
    --libjvm       stuffs/research/jdk26/out-linux/libjvm.so \
    --modules-slim stuffs/research/jdk26/out-linux/modules.slim \
    --zipfs-patch  stuffs/research/jdk26/out-linux/zipfs-patch \
    --out          stuffs/research/jdk26/out

# C. 部署（改 libs 后必须先清模块 build；见下）
rm -rf libs/{meowlwjgls,meowjre,meowjrelegacy,meowcraftlib}/build entry/build
devecocli build --modules entry meowjre meowjrelegacy      # 注意：不带 --modules 只出 HAP，不出 HSP
devecocli run --module entry meowjre meowjrelegacy --device <serial>
```

**第二套 JRE（legacy）—— `tools/jre8/`**（完整说明见其 README；为什么必须 Java 8 见 `§0`）：

```sh
#   0) 输入：Temurin 8u504 tar → stuffs/research/jdk8/；源码 openjdk/jdk8u @ jdk8u504-b01 → ref/jdk8u
#   1) 容器(openEuler/aarch64)：装环境 + 解 boot JDK(Temurin 8) + 编 libjvm（含 OHOS 分体 patch 与 NPTL pin）
sh tools/jre8/linux_bootstrap.sh               # 容器内：装工具链 + boot JDK
sh tools/jre8/linux_build_jvm.sh               # 容器内：stuffs/research/jdk8/out-linux/libjvm.so
#   2) 宿主：组装（shim + 自编 libjli + 官方件改 dynstr + 容器 libjvm + jre/ 数据）；宿主侧可自证
sh tools/jre8/rebuild_for_meowcraft.sh \
    --official-jdk stuffs/research/jdk8/_inspect/jdk8u504-b01 \
    --jdk-src      ref/jdk8u \
    --libjvm       stuffs/research/jdk8/out-linux/libjvm.so \
    --out          stuffs/research/jdk8/out
python3 tools/jre8/pack_jre_data.py --home stuffs/research/jdk8/out/home \
    --out entry/src/main/resources/rawfile/meow_jre_legacy.tar.gz
#   3) 随包：铺进 libs/meowjrelegacy/libs/arm64-v8a/（模块名版本中性）→ 清模块 build → build --modules entry meowjre meowjrelegacy
```

## 4. 通用坑（改 libs / 打包 / 部署）

- **hvigor 不追踪 `libs/<abi>/` 增删**：加了/删了 `.so` 后必须清模块 build 再 `build --modules entry meowjre meowjrelegacy`，
  否则 HSP 不重打（设备报 `… not found`）。见记忆 `meowcraft_hvigor_libs_delete_stale`。
- **natives 必须随包**：平台只对随包 native 打 fs-verity；运行时写入数据区的文件 `dlopen` 一律 EINVAL。
  故多版本 natives 同放一个随包目录、**世代号紧跟基名**区分（见 `tools/lwjgl/README.md`）。
- **确定性**：`pack_jar.py`（固定时间戳 + 排序）、`pack_extras.py`（gzip mtime=0 + 排序）→ 逐字节可复现。2026-12-28 清理后重打的 `lwjgl-3.4.3.jar` 同 `--work` 2× 构建 `cmp` 一致，extras 2× 打包一致。
- **jar 的 MANIFEST 必须自洽（2026-09-16 事故）**：凡**剥掉 `META-INF/**`** 的打包（我们全部打包器都这么做），
  **必须同时去掉 MANIFEST 的 `Multi-Release: true`** —— 否则产出「声称多版本 jar 却没有 `META-INF/versions/**`」
  的坏件；bootstraplauncher 1.1.2（NeoForge 1.20.2 用）会因此在 `SecureJar.from` 里 `Files.walk` 该目录抛异常、启动即崩。
  已在两处根治：`tools/lwjgl/build_lwjgl_jar.sh`、**共用打包器 `tools/oshi/pack_jar.py`（统一守卫 + 告警）**。
- **extras tar 组包配方（可复现，逐字节已验证）**：基座 tar 只需含上一版 tar 的成员（`pack_extras.py` 会先丢弃同名 `lwjgl*`），然后
  `python3 tools/lwjgl/pack_extras.py --base-tar <base.tar.gz> --jar lwjgl-3.4.3.jar=<built> --require lwjgl-3.4.3.jar --out <final>`
  → 覆盖 `entry/.../rawfile/meowcraft_extras.tar.gz` 并**升 `EXTRAS_VERSION`**。
  **2026-10-01**：`launcher.jar` / `gson-for-launcher.jar` 已从 tar 摘除（同时 `--drop-prefix launcher.jar --drop-prefix gson-for-launcher.jar`），
  当前成员 = `lwjgl-3.4.3.jar`（平铺）+ `asm9/*.jar`（子目录）；最新 tar = **12,402,534 B**，sha256 `00c16356…`，`EXTRAS_VERSION = 20261228-overlay-cleanup`。
- **随包 ASM 9.9.1（5 件，`asm9/` 子目录；v45 2026-09-30）**：`asm9/<artifact>-9.9.1.jar` 从 Maven Central 官方取
  （`https://repo1.maven.org/maven2/org/ow2/asm/<artifact>/9.9.1/<artifact>-9.9.1.jar`，**逐件下 `.sha1` 校验**），
  经 `pack_extras.py --jar asm9/<name>=<path> --drop-prefix asm9` 组进 tar（**必须子目录**：平铺形态的 `-cp "<dir>/*"` 通配**不递归**，
  落平铺面会混进 vanilla/Fabric/legacy 的 classpath）。用途：启动期为「ModLauncher ≥10 且声明的 ASM 读不懂当前 JRE 类文件」的实例
  （如 Forge 1.19.4 声明 9.7.1、JDK 26 类文件 major 70）把 ASM 指向这 5 件（判据/改写见 `MinecraftLauncher.needsAsmOverride` / `rewriteAsmList`）。
- **JRE 可复现**：`libc6.so`/`libjli.so`、官方 26 件魔改、数据 tar（`tools/jre26/pack_jre_data.py`，含 `lib/patch/jdk.zipfs`）均**逐字节**；自编 `libjvm` 同 OS/工具链/源/**同路径** + `SOURCE_DATE_EPOCH=1784133400`（`jdk-26.0.2.1-ga` 提交）**2× cmp 一致**（`d28164cd…`；`linux_verify_jvm_repro.sh` 默认 2，`MEOW_REPRO_N` 可调高。见 `tools/jre26/README.md` §可复现性）。
- **★ `git -C <repo> …` 里的路径基准是 `<repo>`，不是你的 cwd（2026-09-19 事故）**：`git -C ref/SDL worktree add --detach ref/SDL-3.4.14 …`
  会在 `ref/SDL/` **里面**建出 `ref/SDL/ref/SDL-3.4.14`（文档里多处曾这么写，已改）。⇒ **建/删 worktree 一律用绝对路径**（或相对该 repo 的 `../…`）；
  删错建的树也用绝对路径 + `worktree prune`，并顺手清掉留下的**空父目录**。自证：`git -C <repo> worktree list`。
- **SDL3 当前件（2026-12-28）**：`libSDL3.so` 源 pin 为 SDL `release-3.4.22`（ABI 保持与 LWJGL 3.4.3 官方 3.4.14 件兼容），含 3.4.22 的 `SetWindowBordered`/`SetWindowResizable`/`SetWindowAlwaysOnTop` 兼容钩子、26.4 OpenGLv4 的 GL proc 走 guard 路由（`SDL_GL_LoadLibrary(NULL)` 时仍经 `libmeowglguard.so`）；本件移除了常开输入追踪（`MeowSDL` BUTTON/MOTION/WARP/GRABMODE，行为不变）；sha256 `892db1b6…`，2,049,920 B；**2× 干净重建 `cmp` 一致**；完整 CMake/Ninja 构建通过。上一件 `bd11ae31…`（2026-12-24，2,054,016 B）已由用户确认 26.4.1/26.4 OpenGLv4、26.3 OpenGLv4、26.4.1 Vulkan；显式 GL4ES 仅告警。详见 [`tools/sdl/README.md`](sdl/README.md) §4f；`0a06065a…`（2026-12-16）为更早件，`5fe4d5d4…` 三连验证属 2026-09-23 历史件。
- **安全批次当前件（2026-12-24）**：`libfreetype.so` 升到 FreeType 2.15.0（`2bf3b634…`，741,872 B；原版源码、zlib only；修复 TTF `Ins_SHZ` 路径）；`liblwjgl_343.so` 以 libffi 3.8.3 重链（`e0e321b2…`，467,152 B；`libffi.a` = `af2e61cf…`，120,022 B）；`libopenal.so` 仍 1.24.3 但修复 OpenSL dynload IID 符号（`a404ed86…`，1,201,920 B，加载 `SL_IID_OH_BUFFERQUEUE`）。三件均 **2× clean rebuild + `cmp` 一致**，已装入两个 JRE HSP 并重载 entry HAP；当前 26.4.1/26.4/26.3 常规启动已由用户确认；含 TTF 资源包字体、JNA/LWJGL 回调、26.x 音频与 OpenSL 回退未单列验收。FreeType/OpenAL 1.25.2 暂不升级（后者被 Clang 15/libc++15 工具链阻塞）。
- **native 可复现（同环境口径）**：同 tag + 同 SDK + **同 `--src`/`--out` 绝对路径** → 逐字节一致（链接器把输出路径写进 `.dynstr`；换路径同功能、哈希不同）。完整历史与验证记录见各工具 README：
  - **有当前件验证**：`libSDL3.so` `892db1b6…`、`libgl4es.so` `46a921f5…`、`libjnidispatch.so` `b8f4c4e8…`、`libfreetype.so` `2bf3b634…`、`libopenal.so` `a404ed86…`、`liblwjgl_343.so` F2 `e0e321b2…` 均 **2× 干净重建 + `cmp`**；`libshaderc.so` `38f301ba…` 与 `libspirv-cross.so` `93ad9907…` **3×**（`libspirv-cross` 需 `SOURCE_DATE_EPOCH`，`tools/shaderc/build_shaderc_meow.sh` 已内置）；`liblwjgl_vma.so` release `479a619f…`（默认 `WORK=stuffs/research/vulkan/vma_build`）与随包件 `cmp` 一致，诊断版 `64cba35f…` 不随包。
  - **未做当前件 3× / 不可称“可复现”**：`liblwjgl.so` 当前件 `be9e894b…`（323,352 B；2026-12-27 legacy 初始客户区尺寸修复后重编）**未重跑 3× 可复现校验**；旧件 `73ac4aa8…`（323,336 B，2026-09-29）、`b6f9106c…`（323,368 B）、`df886466…`（322,600 B，2026-09-11 3×）均为历史，勿当当前件。
  - **历史件（勿当当前）**：`libSDL3.so` `bd11ae31…`（2026-12-24）/ `0a06065a…`（2026-12-16）/ `5fe4d5d4…`（2026-09-23 3×）；`libgl4es.so` r16 `f96d54a5…`、`5c01567d…`、`ea15f779…`、`1cbcdd3d…`（glbool2）等；详见 `tools/{sdl,gl4es,jna,lwjgl2}/README.md`。
- **构建期断言（缺件在发包时拦下，运行期不加防护）**：`pack_extras.py --require <member>`（断言 tar 成员齐，如 `lwjgl-3.4.3.jar`）；
  `install_natives.sh --verify`（断言 `natives.manifest` 每项在盘且 sha 匹配）。缺件属"我们发包可掌控"→ 只在构建期拦，不在运行时查（省开销）。
- **javac**：任何需要编译 Java 源码的 `.jar` 步骤沙箱内不可跑，须人在有 JDK 的 shell 执行（纯 Python 重打/覆盖 jar 如 `pack_jar.py` / `pack_overlay_jar.py` 不受此限）。

## 5. 权威文档

- **工具内详解**：`tools/lwjgl/README.md` §1（**overlay 机制**：为什么要覆盖 / 5 步流水线 / 两层判据 / 加代清单），§2–§4（3.4.3 构建 / 打包 / digests）。
- **JRE 收编**：`tools/jre26/README.md`（现役：输入/工序/可复现/digests/与 25 差异；源 = 更新仓 `jdk26u` @ `jdk-26.0.2.1-ga`）、`tools/jre8/README.md`（**第二套**：legacy Forge 段；触发链/输入溯源/M0 静态验证/与 26 的差异清单）、`tools/jre25/README.md`（历史）。
- **legacy（MC 1.6.x–1.16.x）**：`tools/lwjgl2/README.md`（LWJGL2 `liblwjgl.so`：生成/编译/随包/踩坑/可复现）、`tools/gl4es/README.md`（gl4es `libgl4es.so`：NOEGL 宿主自持上下文）。
- **SDL3 / shaderc**：`tools/sdl/README.md`（拉取/补丁/驱动文件/digest）、`tools/shaderc/README.md`。
- **设计与流程**：见各工具 README、源码注释与提交历史。
- **适配/移植/溯源/校验和**：见各工具 README 与 `SOURCE-OFFER.md`。

## 6. 可安全删除的 scratch / 缓存（按配方重建）

以下目录**只用于重建**、不参与运行；需要时按配方重生成（已实测可删、可重建）：

| 路径 | 是什么 | 重建方式 |
|---|---|---|
| `stuffs/research/**` | 构建/调研临时产物（`lwjgl_build*` / `lwjgl_natives*` / `libffi` / `openal` / `gl4es` / `jdk25` / `jdk26` …） | 按 §3 顺序重跑对应脚本（各 README 有配方） |
| `stuffs/research/lwjgl2/out/` | LWJGL2 native 构建/复现产物（`build/`、`liblwjgl.so`） | `sh tools/lwjgl2/build_lwjgl2_meow.sh --src ref/lwjgl --sdk-native $SDK --out stuffs/research/lwjgl2/out --with-display` |
| `ref/lwjgl/{bin-meow,src/hdrs-meow,src/generated,src/native/generated}` | LWJGL2 生成物（补丁加入 `.gitignore`，可删可重建） | `sh tools/lwjgl2/generate_sources.sh --src ref/lwjgl`（需先 `git apply` 补丁） |
| `ref/openal-soft.build/` | OpenAL worktree（tag 1.24.3，已打补丁）+ build 目录 | `sh tools/openal/rebuild_for_meowcraft.sh 1.24.3`（自动建 worktree + 补丁 + 编译） |
| `ref/lwjgl3-3.4.3/` | LWJGL 3.4.3 tag 的 git worktree（纯 tag，无独特改动） | `git -C ref/lwjgl3 worktree add --detach "$WS/ref/lwjgl3-3.4.3" 3.4.3` |
| `ref/SDL-3.4.22/` | SDL fork 的 tag worktree（`release-3.4.22`；**patcher 会就地打补丁** ⇒ `git status` 非空属正常） | `git -C ref/SDL worktree add --detach "$WS/ref/SDL-3.4.22" release-3.4.22`；要回到"干净树"（撤销 patcher 改动）就 `worktree remove --force` 后重加，见 `tools/sdl/README.md` §3 末 |
| `ref/jna-cache/` | JNA jar 下载缓存（oshi 构建用） | oshi 构建时**自动重下**（见 `tools/oshi/README.md`） |

- 删 **worktree** 务必用 `git -C ref/<repo> worktree remove --force <path>`（或 `rm -rf` 后 `git -C ref/<repo> worktree prune`），否则留悬挂条目。
- `ref/` 只保留**源码 clone**（`lwjgl3` / `lwjgl` / `openal-soft` / `freetype` / `oshi` / `gl4es` / `jdk26u`）作为可重建输入；外部参照仓（`Amethyst-Android` / `HMCL` / `HomoLauncher` / `PojavLauncher_iOS`）**不入 app 仓库、不随包**，**保留供继续学习参考（用户决定：勿删）**。
- 2026-09-10：已删 `ref/openal-soft.build`(18M) + `ref/lwjgl3-3.4.3`(174M) + `ref/jna-cache`(15M)，共省 ~207M（按上表重建）。
