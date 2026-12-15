<p align="center">
  <img src="AppScope/resources/base/media/foreground.png" width="120" alt="Harmomeow Craft Launcher">
</p>

<h1 align="center">Harmomeow Craft Launcher</h1>

<p align="center">
  <b>Harmo</b>nyOS + <b>meow</b> —— 在鸿蒙 PC 上原生运行 <b>Minecraft: Java Edition</b> 的启动器。<br/>
  <b>全流程在鸿蒙 PC 上编译并运行</b>
</p>

<p align="center"><em>HarmonyOS 2in1（PC） · ArkTS + 自研 C/C++ 桥 · Minecraft 1.6.x – 26.4</em></p>

<p align="center"><b>中文</b> | <a href="README.md">English</a></p>

---

Harmomeow Craft Launcher 面向**鸿蒙（HarmonyOS）PC**：不依赖 Android 兼容层、不修改 Minecraft，而是用 **ArkTS + 自研 native 桥**把 Minecraft 的窗口 / 输入 / 渲染 / 音频接到鸿蒙原生能力（OHNativeWindow / EGL / 输入环 / OHAudio）上。全程**透明可控**。

---

# 第一部分 · 用户手册

## 支持的游戏版本

**Minecraft: Java Edition 1.6.x – 26.4**
（实机验证：1.6.1 / 1.6.4 / 1.7.10 / 1.8.9 / 1.12.2 / 1.16.5 / 1.21.10 / 26.1.2 / 26.2 / 26.3 / 26.4 均可玩；26.4 已验证 Fabric Loader 0.20.1，以及未加额外 mod 的 NeoForge 26.4.0.34-beta（2in1）；26.3 / 26.4 的 Vulkan 亦已在手机实测）

| 版本段 | 渲染路径 | 状态 |
|---|---|---|
| 1.6.x – 1.12.2 | 自编 LWJGL2 + gl4es（GLES） | ✅ |
| 1.13 – 1.16.x | LWJGL 3.4.3 + gl4es（GLES） | ✅ |
| 1.17 – 1.21.x | LWJGL 3.4.3 + 系统桌面 GL（Zink） | ✅ |
| ≥ 1.22（26.x） | LWJGL 3.4.3（26.2 起可选 Vulkan，≥ 26.3 默认） | ✅ |
| ≥ 26.3 | 自编 SDL3 + `ohos` 驱动（Vulkan 默认；2in1/tablet 可回退 GL） | ✅ |

## 功能

**游戏目录**
- 添加多个 `.minecraft` 目录并支持设置昵称；可以自由选择。

**版本管理**
- **在线下载 / 安装原版**任意版本（BMCLAPI／官方源切换、正式版/快照/其他过滤）。
- **逐版本「版本隔离」**开关：存档 / 选项 / 日志落版本目录，与其它版本互不干扰（与 HMCL / PCL 同构，所以 `.minecraft` 目录互相兼容！）。
- 逐版本**渲染后端**选择（根据版本推荐 / OpenGLv4（现代 / 桌面级） / GL4ES（低版本 / 兼容） / Vulkan（26.2+ / 实验））；**推荐在 MC ≥ 26.3 上默认使用 Vulkan（手机与 2in1 一致）**，GL4ES 仅作低版本 / 兼容。

**Mod loader（模组加载器）**
- **安装 Fabric**：在原版版本旁选 **Fabric** 并挑 loader 版本（列表实时取自 FabricMC 元数据 —— Fabric 官方提供 loader 的游戏版本都能装）。Fabric 元数据 / 库取自 FabricMC、**支持 BMCLAPI 镜像**；且 **mod loader 下载源与游戏下载源相互独立**。
- **安装 Forge / NeoForge**：在原版版本旁安装 **Forge（MC 1.7 – 1.20.1）** 或 **NeoForge（MC 1.20.2+）**；各自有独立的 loader 版本列表与独立于游戏源的下载源。
- 实例写盘为 **HMCL 补丁式单实例布局**（顶层扁平化 + `patches[]`），因此 `.minecraft` 目录与 **HMCL 互通** —— HMCL 能读本启动器装的实例，本启动器也能启动 HMCL 装的 Fabric 实例。
- 两种清单形态（`inheritsFrom` 与 HMCL `patches`）都能读取；版本卡片会显示识别出的类型：**原版 / Forge / NeoForge / Fabric / Legacy Fabric / 未知**。

**账户**
- **离线账户**：多账户、UUID 等信息即时展示。
- **微软正版登录**：OAuth2 **设备码流程**（登录 / 自动续期 / 手动刷新 / 退出登录）；需要自己准备有效的微软 Azure client id（AppID）。

**游戏**
- 独立游戏窗口 & 独立进程，允许在游戏打开后关闭启动器。
- **全屏**（F11 / 视频设置）。
- **显示缩放**：渲染分辨率 = 窗口 / N（N = 1x/1.5x/2x/3x/4x），低分渲染 + 上采样，降低高 DPI 屏的渲染压力（拯救一下麒麟 & 马良 GPU (￣ω￣;)）。
- **改进透明显示（OIT）**：MC 26.4 Fabric + Vulkan 已短测通过；MC 26.3 的 OIT 暂按实验项（曾出现一次未复现的 GPU device loss）。
- 内置 JRE 一键解压；将某些 OpenSL ES 淘汰掉，走鸿蒙 **OHAudio**（低延迟）。

**高级选项**：鼠标采样率 overlay、CPU 线程数、最大内存、滚轮速度、显示缩放、微软 client_id 等等。

## 已知限制

- **刷新率档位**：帧率上限 = 系统显示档位（"动态"=60 / "高"=90），应用侧**无法**强制 90。
- **鼠标抓取采样 = 显示帧率**：grab（鼠标锁定）时鼠标采样与 UI 帧率同步；非 grab 走原生约 500Hz 绝对坐标直通（跟手一些）。
- **物理键盘 F 键**：F 行为可能会有一些问题，我们已经尽力优化 🤪。
- **MC ≥ 26.2 的原生 Vulkan 后端**：KirinX90 的 Vulkan 驱动确实少报了几个 MC 需要的扩展；我们让它走自研 loader shim（`libmeowvulkan.so`），因此原生 Vulkan 后端可用（26.3 / 26.4 已在 2in1 与手机实测；26.4 Fabric 58 mod 约 32 分钟长跑）。
- **Iris + MC 26.4 原生 Vulkan**：受本机 GPU 缺少 `vertexPipelineStoresAndAtomics` 限制；2in1 会回退 GL，手机在 MC ≥ 26.3 没有可用的 GL 回退。
- **MC 26.4 验证范围**：Fabric Loader 0.20.1 与未加额外 mod 的 NeoForge 26.4.0.34-beta 已验证；原版 26.4 及 26.4 加 mod 的 NeoForge 尚未单独验证。26.4 的 OIT 已在 Fabric 上短测通过。
- **Vulkan 后端仍标为实验档，MC ≥ 26.2 可选**：2026-12-16 起在 **MC ≥ 26.3（手机与 2in1 一致）** 上成为推荐（自动）默认档，2in1/tablet 可回退 GL；手机在 MC ≥ 26.3 没有可用的 GL 回退，原生 Vulkan 初始化失败时目前暂不回退。GL4ES 仅供低版本 / 兼容，在 MC ≥ 26.3 的 SDL3 路径下不可用。
- **1.16.5 首屏无文字** 这个真的不知道为什么了，非常诡异。
- 平台 `libGLv4` 为 **Mesa Zink**（GL-on-Vulkan），偶发 20–70ms 尖刺，非应用层可解。
- 更老（1.4.x / 1.5.x）未验证，**不在**支持窗口。
- **我们安装并支持 Fabric、Forge（MC 1.7 – 1.20.1）与 NeoForge（MC 1.20.2+）**。这些范围之外的其它启动器装的实例（**其它版本的 Forge / NeoForge、Quilt / …**）会显示为「未知」，不保证能启动。
- **独立 OptiFine 不在支持范围** —— 我们只支持 OptiFine **与 Forge / LiteLoader 共存**的情形；无 Forge / LiteLoader 的独立 OptiFine 实例不受支持。
- **手机上不能在应用内安装 Forge ≥ 1.13 与 NeoForge 1.20.2+** —— 安装期需要一个独立进程里的工具 JVM，而 `phone` 不提供该能力；外部装好的实例可以正常启动。
- **Forge 1.17 – 1.17.1 使用随包的 Java 26** —— 该段 HMCL 建议 ≤ 17，而我们没有 JRE 17 档，故这段若在真机上出问题属已知偏差。

## 获取与安装

> 目前**未上架应用商店**。可自行构建（见第二部分）。

> **设备要求**：HarmonyOS **2-in-1（PC）或手机**，API ≥ 23（实机 API 26 / 7.0.0）。26.3/26.4 原生 Vulkan 已在手机验证；手机上的安装限制见上方「已知限制」。需要本机已安装的 Minecraft Java 版或**在线下载**；使用**微软登录**时需自备 Azure client_id（见开发侧）。

---

# 第二部分 · 开发者手册

## 定位

**突发奇想并试验性的、在市售版鸿蒙 PC 上编译并运行的 Minecraft Java 版启动器（？！一拍脑袋！？）**——把 Minecraft 的 GLFW / SDL 窗口、输入、GL、OpenAL 音频接到鸿蒙原生能力（OHNativeWindow / EGL / SPSC 输入环 / OHAudio）上，且**全链透明可控**。

## 架构总览

```
ArkTS (entry HAP)                       :game 进程（独立 UIAbility / 进程）
 ├ 目录 / 版本 / 账户 / 下载 / 设置 UI
 └ GameWindow ─ XComponent(surface)
        │  setGameSurface / launchJvm
        ▼
 libmeowjrebridge.so (meowcraftlib)     NAPI：launchJvm / surface / send_* / 光标锁
        │  dlopen(RTLD_GLOBAL)
        ▼
 libmeowcraftbridge.so                  净室桥：EGL/GLCapabilities + SPSC 输入环 + 窗口/resize/grab
        ▲
        │  dlsym / 输入环 / meow_environ 共享块
 liblwjgl*.so / libSDL3.so              平台绑定（GLFW 语义 / SDL3 ohos 驱动）
        ▼
 JVM（内置 JRE）→ 版本 mainClass（vanilla / Fabric / Forge / NeoForge）→ Minecraft
```

- **Java 侧**：官方 LWJGL 模块 + 自研**净室 overlay**（GLFW / CallbackBridge / GLCapabilities / RendererInit）。
- **native 侧**：净室 `libmeowcraftbridge.so`（提供全部 `glfw*` 语义）、`libmeowjrebridge.so`（NAPI / `JLI_Launch`）、`libmeowassets.so`（JRE 解压）。
- **启动链路**：ArkTS 负责 classpath staging（平铺 `<dir>/*` 或真 maven 树）、组装 argv 与 game 参数，再由 `JLI_Launch` **直启版本 `mainClass`**。

## 平台与工具链

- **目标平台**：HarmonyOS 2-in-1，`targetSdkVersion = 6.1.0(23)`，`deviceTypes = ["2in1","tablet","phone"]`；实机 **MateBook Fold（Kirin X90）**。
- **构建工具链**：**DevEco Studio / DevEco Code** 及其命令行 **`devecocli`**。本项目**绝大多数产物都由它构建**——HAP / HSP / HAR、带 native 的 CMake/NDK 交叉编译、签名、部署、设备管理与静态检查。应用构建（`hvigor`/`devecocli`）使用 DevEco 内置的 `hmos-clt` SDK；`tools/` 下的手工 native 重编使用 Homebrew OHOS SDK（`$HOME/.harmonybrew/opt/ohos-sdk`，可用 `OHOS_SDK_NATIVE` 覆盖 native 目录）。

## 本机环境（开发机 = 运行机）

- **设备**：HUAWEI MateBook Fold（2-in-1 PC，ARM aarch64，CPU **Kirin X90**）
- **系统**：**HarmonyOS 7.0.0.105 (SP12C00E100R12P5logpatch09)**
- **IDE / 工具链**：**DevEco Code 0.3.4**（及命令行 `devecocli`）
- **SDK**：`targetSdkVersion / compatibleSdkVersion = 6.1.0(23)`，`modelVersion 6.1.0`；手工/tools 源码构建 SDK：Homebrew `$HOME/.harmonybrew/opt/ohos-sdk`；应用构建：hvigor 的 `hmos-clt` SDK
- **作业方式**：开发全程使用 **DeepSeek V4 Flash + DeepSeek V4.1 Flash**（AI 辅助）
- **备注**：在 HarmonyOS 7.0.0.105 上，hiShell 内的 DevEco Code **尚不能正常使用 JVM** → 所有 `javac` 由人在有 JDK 的 shell 中手动执行。

## 依赖

| 组件 | 版本 | 许可 | 随包 | 说明 |
|---|---|---|---|---|
| OpenJDK / JRE | 26.0.2.1（官方 glibc 件；二进制魔改 + 自编 `libjli`/`libjvm`） | GPL-2.0 + Classpath-Exception | ✅ | 运行时；**全自持（零黑箱）**——见 `tools/jre26/` |
| OpenJDK / JRE（legacy） | 8u504-b01（Eclipse Adoptium Temurin 8，glibc；二进制魔改 + 自编 `libjli`/`libjvm`） | GPL-2.0 + Classpath-Exception | ✅ | **随包第二套 JRE（Java 8）**，服务 legacy 段（Forge ≤ 1.16）；**全自持（零黑箱）**——见 `tools/jre8/` |
| LWJGL | 3.4.3 / 2.9.3 | BSD-3 | ✅ | **现代单代（3.4.3，含 3.4.x 兼容 shim）+ legacy LWJGL2**，按 MC 版本选代 |
| OpenAL Soft | 1.24.3 | LGPL-2.0+ | ✅ | OHAudio 后端 |
| FreeType | 2.13.3 | FTL | ✅ | 字体渲染 |
| SDL3 | `release-3.4.14`（fork） | Zlib | ✅ | MC ≥ 26.3 平台绑定 |
| shaderc / SPIRV-Cross | 按 LWJGL 3.4.3 钉版 | Apache-2.0 | ✅ | MC ≥ 26.3 `renderpearl` |
| gl4es | v1.1.7 | MIT | ✅ | ≤ 1.16 / legacy 固定管线翻译层 |
| libffi | 3.8.0 / 3.4.4 | MIT | （链接进 lwjgl / JNA native） | LWJGL ≥ 3.4 依赖；JNA 5.15.0 自带 3.4.4 |
| JNA native | 5.15.0（native ABI 7.0.2） | Apache-2.0 | ✅ | 仅 `libjnidispatch.so`；JNA jar 由游戏的 libraries 提供——MC 26.4 启动时硬加载 JNA |
| oshi | 5.7–6.9 + 7.7.2 FFM + 1.1 | MIT | ✅ | CPU 信息补丁（7.7.2 FFM 覆盖 `oshi-common`） |
| ASM | 9.9.1（`org.ow2.asm` ×5） | BSD-3 | ✅ | 启动期 ASM 覆盖：让「声明的 ASM 读不懂随包 JRE 类文件」的 Forge 世代也能启动（见 [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) §7） |
| gson | 2.13.1 | Apache-2.0 | — | MC / Fabric / Forge 清单声明的依赖；**不再随包** |

> 完整第三方声明： [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)；许可全文： [`entry/src/main/resources/rawfile/licenses/`](entry/src/main/resources/rawfile/licenses/)；源码要约： [`SOURCE-OFFER.md`](SOURCE-OFFER.md)。

## 构建指南

**App 本体**：用 **DevEco** 打开本工程 → `devecocli build`（或 IDE Build）。**签名材料不入库**——请在 DevEco「Project Structure → Signing Configs → 自动签名」本地生成。

**自编随包件（`tools/`）**：所有自编 / 魔改的第三方件都固化在 [`tools/`](tools/)，**路径全参数化、可脱离本工程复用、以 100% 可复现为目标**：

| 工具 | 产物 |
|---|---|
| [`tools/lwjgl/`](tools/lwjgl/) | LWJGL 现代单代 jar（3.4.3）+ 4 native（含 `liblwjgl_vma.so`）+ `libffi` + extras 组包 |
| [`tools/lwjgl2/`](tools/lwjgl2/) | legacy LWJGL2 `liblwjgl.so`（MC 1.6–1.12） |
| [`tools/jre26/`](tools/jre26/) | 随包 JRE 26 集（`libs/*.so` + `java.home` 数据镜像） |
| [`tools/jre8/`](tools/jre8/) | **第二套**随包 JRE（legacy，Java 8），服务 Forge ≤ 1.16 |
| [`tools/jre25/`](tools/jre25/) | —（历史配方：JRE 25 时代；随包 JRE 已升级到 26，**勿用于当前随包**） |
| [`tools/openal/`](tools/openal/) [`tools/freetype/`](tools/freetype/) [`tools/gl4es/`](tools/gl4es/) [`tools/sdl/`](tools/sdl/) [`tools/shaderc/`](tools/shaderc/) [`tools/jna/`](tools/jna/) [`tools/oshi/`](tools/oshi/) | OpenAL / FreeType / gl4es / SDL3 / shaderc / JNA / oshi |

- **JNA native**：当前随包 `libjnidispatch.so` 已是 2026-12-15 由 [`tools/jna/`](tools/jna/) 重建的版本（JNA 5.15.0 + 自带 libffi 3.4.4；sha256 `b8f4c4e8…`，145,024 B）。此前的 2026-09-09 JNA PoC 已通过 26.4 启动验证；新 native 已在 2in1 与手机通过 26.4 启动/正常退出验证（2026-12-16）。手机需按部署规范同时装齐 `meowjre` / `meowjrelegacy` 两个 HSP 与 entry HAP。
- 总索引：[`tools/README.md`](tools/README.md)
- 约定：**`javac` 必须由人在有 JDK 的 shell 执行**（hiShell 中的 DevEco Code 在 HarmonyOS 7.0.0.105 上尚不能正常使用 JVM）；native（CMake / 交叉编译）与 python 打包可脚本化。
- **可复现性**：同 tag + 同 SDK + 同**绝对**构建路径 → **逐字节可复现**（多数产物已 3× 干净重建 + `cmp` 验证）。

## 生产环境

- **运行环境**：HarmonyOS 2-in-1（PC）或手机，API ≥ 23；手机已实测 26.3/26.4 原生 Vulkan，加载器安装限制见上。
- **部署顺序（3 个包）**：用 `devecocli build --modules entry meowjre meowjrelegacy` 构建；先装两个 JRE HSP（`meowjre`、`meowjrelegacy`），再装 `entry` HAP。`meowcraftlib` / `meowlwjgls` 是 HAR，编译期并入 HSP，不单独上机。不要只装 HAP：26.4 下可能留下旧 JRE HSP / 旧 JNA native，出现 `Loading JNA` 失败。**改 native 后需清模块 build 再重建 HSP**。同版本重装先 HSP 后 HAP；`versionCode` 递增时先 HAP 后 HSP。

## 许可证

本项目**原创代码采用 MIT**（见 [`LICENSE`](LICENSE)）；随包第三方件保留各自许可（详见 [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)）。

## 非官方声明

非官方性质与商标声明见 [`TRADEMARKS.md`](TRADEMARKS.md)。Minecraft 是 Mojang / Microsoft 的商标；本项目**不分发游戏本体**。

## 致谢

设计与实现过程中，我们参考学习了以下**启动器项目**的成果（**仅研究其行为与设计**，帮助对齐目录模型、安装流程、账户与版本隔离等约定；其中一些我们自己也长期作为用户在 Windows / 鸿蒙上使用）：

- **HMCL**（Hello Minecraft! Launcher）—— 目录模型 / 原版安装 / 账户与版本隔离
- **PojavLauncher** —— 在非桌面平台运行 Minecraft 的平台桥接思路
- **Amethyst**（Pojav 系）—— LWJGLX / 平台适配参考
- **HomoLauncher** —— 鸿蒙平台启动器参考
- **PCL（Plain Craft Launcher，Windows）** —— 我们很欣赏其**设计美学与交互**，也长期作为用户使用

正是这些在互联网上**无私分享**的项目——无论**开源**与否——为无数玩家带来了快乐，也让每一位愿意踏入这个领域、动手研究的开发者**拥有一个坚实的起点**。

也感谢 Minecraft 社区，以及上述项目的作者与贡献者。

> 说明：**PCL 为闭源软件**；HMCL / Pojav / Amethyst / HomoLauncher 多为 GPL 系许可。本项目**未包含它们的任何代码**（实现为**净室自研**）——此致谢仅为**研究与设计致敬**，不构成对其代码的使用或衍生。
