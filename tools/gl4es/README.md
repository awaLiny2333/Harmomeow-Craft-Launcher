# tools/gl4es/ — 自编 OHOS gl4es（≤1.16/legacy FPE + 1.17–26.1 GL3 core）

> **当前 GL4ES 支持范围**：≤1.16/legacy 走 FPE；**1.17–26.1 走 GL3 core**（26.1 / 26.1.2 用户实机可玩）；**26.2 不支持**（用户实测启动期 Render 线程 SIGSEGV，未进入世界）；26.2 走桌面 GL / 可选 Vulkan，≥26.3 自动档默认 Vulkan。详见 `notes/00-current/已知限制与待解.md` §C19、`notes/00-current/现状基线.md` §5 第 26 条。

上游：**ptitSeb/gl4es**（MIT）。用途：给 **MC ≤1.16**（用固定管线 GL；`RendererPolicy` 对所有 `<1.17` 生效）提供
"桌面 GL 1.x/2.x → 原生 OpenGL ES" 的固定管线翻译层，绕开系统 `libGLv4.so`（Mesa Zink）
compat 路径的渲染错乱。详见 `notes/20-design/render/gl4es/legacy渲染-方案.md`。

> 同一 `libgl4es.so` 也是 **MC 1.6.x–1.12.2**（`tools/lwjgl2/` 的 LWJGL2 legacy 路径）的 GL 提供者：
> LWJGL2 native 的 `extgl` 经 `MEOW_LWJGL2_GL`（默认 `libgl4es.so`）取址，见 `tools/lwjgl2/README.md` §3。

> 版本：`ref/gl4es` = v1.1.7（`v1.1.6-91-g81547d98`）。**不带 `--delta` 的上游配方**只走 FPE、shader 转换内建
> （不依赖 glslang/SPIRV-Cross）；**当前随包产物 = 带 `--delta deltas/glcore` 的构建**，它另含 **GL3 core 后端**
> （GL 3.2/3.3 → 原生 GLES 3.2）。core 路径的着色器翻译在**运行期 `dlopen`** 与 `libgl4es.so` **同目录**的
> `libshaderc.so` + `libspirv-cross.so`（随包在 `meowjre` HSP 的 `libs/arm64/`，两者都已登记进
> `natives.manifest`；自编配方见 `tools/shaderc/`）⇒ `libgl4es.so` 自身 `DT_NEEDED` 仍仅 `libc.so`。
> 需要新增"ES 非法用法"规则时的落点与清单见 `notes/20-design/render/gl4es/GL33到GLES32后端-方案.md` §3（入口映射）/ §6（错误修面）。
> 不使用已归档的 `ref/NG-GL4ES` fork（它是黑盒 `libng_gl4es.so` 的出处）。

## 产物

`libgl4es.so`（由 gl4es 的 `libGL.so.1` 改名而来，因 **hvigor 只打包顶层 `*.so`**）：
- ELF arm64，`DT_NEEDED` 仅 `libc.so`，`SONAME=libGL.so.1`，`.note.ohos.ident`，stripped。
- 导出桌面裸名 `gl*`（含固定管线真实现：`glMatrixMode`/`glEnableClientState`/`glFogfv`/`glBegin`…）。
- `glGetString(GL_VERSION)`：FPE 路径报 `2.1 gl4es wrapper 1.1.7`；**GL3 core 后端报 `3.3 Meowcraft (GLES 3.2 backend)`**（当前随包产物走 core）。

## 构建（从零复现）

```sh
sh tools/gl4es/rebuild_for_meowcraft.sh        # 用 ref/gl4es，产物落 stuffs/research/gl4es/out/
# fork delta（本仓自有改动）：把 ref/gl4es 拷到副本、叠加 deltas/<name>、再从副本构建（不改 ref/）
sh tools/gl4es/rebuild_for_meowcraft.sh --delta tools/gl4es/deltas/glcore
# 通用：sh tools/gl4es/build_gl4es_meow.sh --src <gl4es> --sdk-native <sdk/native> --out <dir>
```

关键编译项（`build_gl4es_meow.sh` 内置）：
```
NOX11=1   NOEGL=1   DEFAULT_ES=2   NO_INIT_CONSTRUCTOR=1
GBM=OFF   EGL_WRAPPER=OFF   GLX_STUBS=OFF   STATICLIB=OFF
```
- **`NOEGL=1`**：gl4es 不管 EGL/窗口 —— **宿主自建 GLES context + surface 并 make current**。
- **`NO_INIT_CONSTRUCTOR=1`**：不在库构造器里自动 init；宿主在 context current 后显式调 `initialize_gl4es()`。

> **★ 坑**：OHOS 工具链把 `CMAKE_SYSTEM_NAME` 设成 `OHOS`，而 gl4es 的 `src/CMakeLists.txt` 只在
> `MATCHES "Linux"` 时才编 `glx/*`（提供 `glXGetProcAddress`）→ 必须用本目录的
> `gl4es_ohos.toolchain.cmake`（OHOS→Linux 伪装）重标；否则静默丢符号。

## 装进工程

```sh
sh tools/lwjgl/install_natives.sh --native libgl4es.so=stuffs/research/gl4es/out/libgl4es.so
# 落 libs/meowlwjgls/libs/arm64-v8a/libgl4es.so + natives.manifest（tag common）
```

## 运行期模型（宿主自持上下文）

1. 宿主用 **GLES** 建 `EGLDisplay/Config/Context(ES)/WindowSurface` 并 `eglMakeCurrent`。
2. `dlopen("libgl4es.so")` → `initialize_gl4es()`（**必须 context 已 current**）。
3. 之后用 LWJGL 驱动：`-Dorg.lwjgl.opengl.libname=<...>/libgl4es.so`；交换缓冲由宿主 `eglSwapBuffers`。
4. env：桥（gl4es 模式）设置 `LIBGL_ES=2 LIBGL_GL=21 LIBGL_NORMALIZE=1 LIBGL_NOINTOVLHACK=1 LIBGL_NOERROR=0 LIBGL_NOBANNER=1 LIBGL_SILENTSTUB=1`，并在探测到可加载的原生 GLES 后设 `LIBGL_GLES`。

## 复现/校验

- 构建期断言（`build_gl4es_meow.sh`）：导出含固定管线入口（`glMatrixMode/glEnableClientState/glFogfv/glBegin/glGetString/glViewport`）**与运行期 dlsym 目标**（`glXGetProcAddress/initialize_gl4es/set_getmainfbsize/set_getprocaddress`）；`DT_NEEDED` 仅 `libc.so` 等白名单。
- ⚠️ **不带 `--delta` 的上游配方不可逐字节复现**：`ref/gl4es/src/gl/build_info.c` 把 `__DATE__`/`__TIME__` 编进二进制，且本机 clang **不认** `SOURCE_DATE_EPOCH`（实测无效；`-D__DATE__="…"` 因 `CMAKE_C_FLAGS` 按空格切分亦不可行）⇒ 每次构建只差日期/时间串。另：**裸配方按上游 CMake 行为把产物写进 `<src>/lib/`**（即 `ref/gl4es/lib/libGL.so.1`，该目录 gitignore）⇒ **"从不改 `ref/`" 只对带 `--delta` 的配方成立**。
- **带 `--delta` 的配方逐字节可复现（⚠️ 前提：同命令、同 `--src`/`--out`/`--build` 路径 —— 跨路径不可，见文末实测边界）**：`deltas/glcore` 覆盖 `build_info.c`（去掉时间戳）并加入 **GL3 核心后端**；另加 `-DCMAKE_SKIP_RPATH=ON`（否则产物会带一条指向**临时副本目录**的 `RUNPATH` —— 开发路径泄漏）。**历史基准（雾改动前）= r16**（当前随包件见文末 mcrenderer 节）：digest `f96d54a573772bdd1330c1ccdfe51b324188bcd54f89034758fbf05303769d04`，**1,255,704 B**（r13/r14/r15 中间基准 `24cd5f33…`/`3e152749…`/`0c2075e7…`，同为 1,255,704 B；r11/r12 = `aac4a628…`/`7babd51c…`；上一稳定基准 r10 = `2c2b6f09…`，1,251,608 B；再早 r9 = `2fbf08bc…`，1,251,608 B；r6/r7/r8 = `6c9065bb…`/`7f0fa55a…`/`637c033d…`，均 1,247,512 B）——**digest 随 delta 变化而变，换装时同步更新**（随包件 `libs/meowlwjgls/libs/natives.manifest` 同步）。⚠️ 本配方**逐字节可复现但与"注释放多少行"有关**（RelWithDebInfo ⇒ 行号/调试信息进产物）⇒ 改注释也会换 digest，须一并重装。
- **构建 tag 记录（★2026-09-29 更正：实际有**三个** tag）**：tag 由**三处头文件各定义一处**（构建脚本都不写 tag）—— ① `deltas/glcore/src/gl/meowcore/meowcore.h` 的 **`MC_BUILD_TAG`**（gl4es init 日志打印）= `2026-09-27-r16 (multidraw: core base-vertex loop; ext diag)`（**雾改动前基准**）；② `deltas/glcore/src/gl/fog.c` 的 **`MEOW_GL4ES_BUILD_TAG`**（首次 `glFogfv` 的 `[meow-gl4es] build=…` **自证行用的是它**）= **`2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2-mcrenderer`**（**当前随包件自证值**，在 glbool2 基础上仅做 FPE `GL_RENDERER` 品牌化〔`Meowcraft GL4ES using <renderer>`〕；上一版 `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2`〔`glGetBooleanv` 能力修复 + `GLboolean` 归一化 + 规范路径重打〕、`2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool`〔独立审查前的首版修复，已被取代〕、`2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2`〔PR #10 收尾 r2，Linux 重建 + MAX_LEVEL 通用门控〕、`2026-12-24-depth24-r2-sodium-ebo2-maxlevel`〔PR #10 首版，Windows 个人路径构建，已被 r2 取代〕、`2026-12-23-depth24-r2-sodium-ebo2`〔PR #9/#10 合并前随包件〕、`2026-12-23-depth24-r2-sodium-ebo`〔原评审件，记录 digest 有误，已被取代〕、`2026-12-23-depth24-r2-sodium`、`2026-12-23-depth24-r2`〔v50 r2〕、`2026-12-23-depth24`〔v50 初版 r1〕、`2026-10-21-fog-identity-state`〔v49「恒等雾归一化」〕、更早 `2026-10-21-fog-noop`〔PR #2 的生成器侧规避，已被取代〕、`2026-10-01-ctxlistid2`、`2026-10-01-ctxlistid`）；③ `deltas/glcore/src/gl/meowctx.c` 的 **`MEOW_CTX_BUILD_TAG`**（首次 `meow_gl4es_bind` 的 `[meow-ctx] build=… tls=1 registry=on` **自证行用的是它**）= **`2026-09-30-ctxiso-tls3`**（**当前装机件自证值**；上一版为 `2026-09-29-ctxiso-tls2`，被本次"M-2 可观测化 warn（共享语义不变）"改动取代，见下节「每 EGL 上下文隔离 glstate」）。历史 `MC_BUILD_TAG` 值：r15 = `multidraw: EXT first, probe+loop fallback`、r14 = `multidraw: prefer core base-vertex loop`、r13 = `2026-09-26-r13 (honor glBindFragDataLocation too)`、r11 = `multidraw emulation + noop diag`、r12 = `honor glBindAttribLocation + multidraw`；更早 r6 = `ES-legal tex images`、r7 = `depth32 + core caps`、r8 = `uniform block cross-stage`、r9 = `sampler bindings + shader diag`、r10 = `entry coverage + diag keys`。换 tag 时改对应头文件一处并同步本文。
- 校验方式：同 tag + 同 SDK + 同路径下 **2× 干净重建 + `cmp` 逐字节**（不要只比 sha256）。**2026-09-27 实测 r16：2× 干净重建**（每次先 `rm -rf stuffs/research/gl4es/build-ohos`）**逐字节一致**（digest `f96d54a5…`，1,255,704 B），随包件与 `natives.manifest` 同哈希。**2026-09-29/30 实测 ctxtiso 三版均 2×/3× 干净重建 `cmp` 逐字节一致**（tls `f5c2d61f…`；tls2 `ea15f779…`；tls3 `35a81e4c…`，均 1,292,568 B）。**2026-10-01 实测「显示列表 id 撞号」修复版 2× 干净重建 + `cmp` 逐字节一致**（`444bc805…`，1,292,568 B）；**其收尾加固版（`993672d9…`，tag `2026-10-01-ctxlistid2`）同为 2× 干净重建 + `cmp` 逐字节一致**。（历史：2026-09-26 r13 2×、2026-09-22 r10 3× 干净重建一致；**2026-12-23 实测 v50 r2 2× 干净重建 + `cmp` 逐字节一致**，见文末 v50 节。）

## Meowcraft delta：固定管线雾（2026-09-29，**已落地**）

> 背景与全部取证：[`notes/90-archive/analysis/render/gl4es固定管线雾-取证与修复.md`](../../../notes/90-archive/analysis/render/gl4es固定管线雾-取证与修复.md)。
> 触发场景：**MC 1.7.10 + OptiFine「Fog: Fast」**（显示列表画区块 + 逐区块改雾）⇒ 世界全透明/零碎面片。
> 状态口径（与 `notes/00-current/已知限制与待解.md` **C12** 一致）：**根因定案 + 已收敛为默认兜底**（该定稿产物 `5c01567d…`，tag `2026-09-29-fogfix-reentrant`；**其后随包件已换成上下文隔离版 `ea15f779…`**，见下节）＝**已落地**；**定稿件**已做同 SDK + 同构建路径 **2× 干净重建 + `cmp` 逐字节一致**（2026-09-29 实测），本轮各**中间变体**只构建过一次。

**新增被 delta 覆盖的文件**（覆盖式，非打补丁 ⇒ 上游改动需手工合并）：

| 文件 | 内容 |
|---|---|
| `deltas/glcore/src/gl/fog.c` | ① 雾追踪（env `MEOW_FOG_TRACE=1`，打印每次雾状态变化，上限 4000）；② 平面雾兜底 `MEOW_FOG_FORCE_RADIAL`（默认开，见下「运行期开关」）。~~每次雾状态变化后调用 `fpe_UploadFogUniforms()`~~ **该推送机制已删除（2026-09-29）**，见下「已删除的机制」 |
| `deltas/glcore/src/gl/fpe.c` | ① FPE 逐绘制诊断（env `MEOW_FPE_TRACE=1` → `[fpetrace]`/`[fogshader]`/`[fogreadback]`/`[fpeattr]`，见下「运行期开关」）。~~`meow_fpe_fog_push()` + `fpe_UploadFogUniforms()`~~ **该推送机制已删除（2026-09-29）**，见下「已删除的机制」 |
| `deltas/glcore/src/gl/fpe.h` | 随上游整份覆盖（内容未改） |
| `deltas/glcore/src/gl/fpe_shader.c` | 随上游整份覆盖 + 诊断：`MEOW_FPE_TRACE=1` 时 dump 前 2 份顶点着色器源码（`[meowshader]`）。**恒等雾（density==0）不在这里判断**——该判定落在 `fpe.c` 的 `fpe_ReleventState()`（见文末 v49 节） |

**运行期开关**（不设 = 默认行为；均可用于实机 A/B）：

| env | 作用 |
|---|---|
| **`MEOW_FOG_FORCE_RADIAL`** | **默认开**（显式 `=0` 关）：把 `GL_FOG_DISTANCE_MODE_NV` 一律按 `GL_EYE_RADIAL_NV` 处理。**依据**：本栈"平面雾变体"渲染坏（几何撕裂）、径向变体正常，而两者只差这个距离模式；实机开启后 OptiFine `Fog: Fast` 画面正常。**E1 判别实验**（曾有的 `MEOW_FOG_FORCE_PLANE=1`：全场景只用平面单变体）实机**仍坏且更稀疏** ⇒ 坏的是**平面变体自身**，不是两变体共存；该开关**已移除**。详见笔记 §"判别实验的结果"。**覆盖范围（2026-09-29 补，已读代码核实）**：该改写只作用于能到达 delta `gl4es_glFogfv()` 钩子的三条路径 —— `glFogfv` / `glFogf` / `glFogi`（`glFogi` 经 `gl4es_glFogi`→`gl4es_glFogf`→`gl4es_glFogfv`，见 `ref/gl4es/src/gl/wrap/gl4eswraps.c:26-28`）。**`glFogiv` 不在覆盖内，且这属文档遗漏而非缺陷**：上游 `gl4es_glFogiv()` 的 `switch(pname)`（同文件 `:29-49`）根本没有 `GL_FOG_DISTANCE_MODE_NV` 分支（只转发 `DENSITY/START/END/MODE/INDEX/COORD_SRC`→`glFogf`、`COLOR`→`glFogfv`）⇒ 距离模式经 `glFogiv` 传入时**早在上游就被丢弃**；FPE 侧 `fpe_glFogfv()`（`deltas/glcore/src/gl/fpe.c:977-1003`）同样只处理 `GL_FOG_MODE` / `GL_FOG_COORDINATE_SOURCE` / `GL_FOG_DISTANCE_MODE_NV` 三个 pname |
| `MEOW_FOG_TRACE=1` | 打印每次雾**状态变化**的实际值（`MODE/START/END/DENSITY/COLOR/COORD_SRC/DISTANCE_MODE_NV`），上限 4000 条；`[fogtrace-list]` 另记**显示列表编译期**的雾调用 |
| `MEOW_FPE_TRACE=1` | 每次 FPE 绘制打 `[fpetrace]`（含变体位与雾值；**只记开了雾的绘制**）+ `[fogshader]`（每个变体一次：真正编译进 GPU 的雾相关 shader 行）+ `[fogreadback]`（把雾 uniform 从 GL **回读**与 `glstate` 比对，上限 600）+ `[fpeattr]`（程序属性 location 与 VAO 顶点指针/步长；属性名按 gl4es 自己的 `builtin_attrib[]` 反查，见下） |
| `MEOW_FOG_NO_NV_DISTANCE=1` | 反向开关：忽略距离模式设置、保持默认平面 ⇒ **可用来复现原 bug**（不是"有效二分"，见笔记 §1②） |
| **`MEOW_FOG_NOOP`** | **默认开**（显式 `=0` 关回上游行为）：`fpe_ReleventState()` 把"EXP/EXP2 + density==0"（恒等雾）归一化成 fog-off 变体，让缓存键自洽（`fpe_state_t` 不含 density ⇒ 判定不能放在生成器里）。见文末 v49 节 |

**日志标记**（**每次运行都会打**，用来证明"设备上跑的到底是哪一版 gl4es"）：
- **`[meow-gl4es] build=<tag> force_radial=<0|1>`** —— 首次 `glFogfv` 时**无条件**打一行（该节时 tag = `2026-10-21-fog-identity-state`；当前 = **`2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2-mcrenderer`**，见文末 mcrenderer 节）。踩过三次"换了件但跑的还是旧件"的坑（判据只看 `strings` 里的标记是**不够**的，必须看这一行）。
- ~~`[fogfix] active: …`~~ —— 该标记随"雾 uniform 推送"整段删除而消失（见下）。
- `[fpeattr]` 的属性名**必须**用 gl4es 自己钉的那套（`_gl4es_Vertex`/`_gl4es_Color`/`_gl4es_MultiTexCoordN`/`_gl4es_FogCoord`…，来自 `shaderconv.c` 的 `builtin_attrib[]`）；手写 `"vertex"`/`"texcoord0"` 之类在生成的 shader 里根本不存在 ⇒ `glGetAttribLocation` 恒 −1 ⇒ 该栏等于没测（已修：改为 `hasBuiltinAttrib()` 反查）。

**已删除的机制（2026-09-29）**："雾变化 / 列表回放时推送 FPE 雾 uniform"（`fpe_UploadFogUniforms()` + `meow_fpe_fog_push()` + `MEOW_FOG_FIX` 开关）。**当初为何存在 / 为何丢弃**：见 `deltas/glcore/src/gl/fog.c` 顶部与该文件同段的完整留档（① 前提错：列表回放本就走 `realize_glenv()`；② 本身有害：`GoUniformfv` 不绑定程序、会把值写进别的程序；③ 判别实验 E2 判定它既非真凶也无疗效）。

**产物（固定管线雾定稿件；现已被下节「每 EGL 上下文隔离」版取代）**：`stuffs/research/gl4es/out-fogfix-reentrant/libgl4es.so`，sha256 `5c01567dd9f0155ef2dbd8de3c9867ed63c92c7aa4617dbf543c5b5af1c80e61`，**1,259,800 B**（tag `2026-09-29-fogfix-reentrant`；`FORCE_RADIAL` 默认开、`FORCE_PLANE` 已除、推送已整段删除；本轮把强制距离模式用的改写缓冲由 `static GLfloat s_forceMode[4]` 改为**每次调用的栈上副本** ⇒ 该函数恢复可重入）⇒ 曾装到 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so` + `natives.manifest`（哈希同上，已核）。**上一版随包件** `87fc358b…`（1,260,408 B，tag `2026-09-29-cleanup`，产物 `stuffs/research/gl4es/out-fogfallback/libgl4es.so`）被本次取代。**该节时随包件 = 「显示列表 id 撞号」修复版 + 收尾加固 `993672d9…`（1,292,568 B，tag `2026-10-01-ctxlistid2`；其前为撞号修复版 `444bc805…`，再前为上下文隔离版 tls3 `35a81e4c…`）；其后 v49→v50，当前见文末 v50 节。**
（本轮迭代过的中间件原样保留在工作区 `stuffs/research/gl4es/` 下：`fogtrace`/`fogfix`(v1 有绑定 bug)/`fogfix2`/`fogfix3`/`fogfix4`/`fpetrace`/`fpetrace2`/`fogreadback`/`fogshader`/`fogshader2`/`fpeattr`/`fogradial`；各自的 sha256 见笔记。重建：`sh tools/gl4es/rebuild_for_meowcraft.sh --delta tools/gl4es/deltas/glcore`。）

> ⚠️ **与上文 r16 基准的关系**：上文 `f96d54a5…`（1,255,704 B）是**加雾改动之前**的基准；其后随包件换成雾兜底版 `5c01567d…`（1,259,800 B，§产物），再换成**上下文隔离版**（tls `f5c2d61f…` → tls2 `ea15f779…` → tls3 `35a81e4c…`，均 1,292,568 B，下节）⇒ 再换成**「显示列表 id 撞号」修复版**（`444bc805…`，1,292,568 B）⇒ 再换成**其收尾加固版**（`993672d9…`，1,292,568 B，tag `2026-10-01-ctxlistid2`，见文末新增节）⇒ **该节时随包件 = `993672d9…`**（其后 v49/v50；当前见文末 v50 节）。
> ✅ **复现校验（2026-09-29 实测）**：**定稿件**在同 SDK + 同构建路径下 **2× 干净重建 + `cmp` 逐字节一致**（脚本每次自 `rm -rf <build>` 并重拷源码副本）⇒ **同路径可复现**成立；**跨路径不可**（RelWithDebInfo 把源路径编进 debug/`.comment` 面）。本轮各**中间**变体只构建过一次。
> **已知未决**：**平面变体自身为何坏**（shader/驱动层）**仍未查** ⇒ 现以 `MEOW_FOG_FORCE_RADIAL`（默认开）作**可逆兜底**；深挖候选手段见笔记 §"判别实验的结果"。

## Meowcraft delta：每 EGL 上下文隔离 glstate（2026-09-29；状态见 `notes/00-current/现状基线.md` §5 第 26 条）

> 背景/取证：[`notes/90-archive/analysis/launch/Forge-splash-崩溃根因与共享上下文修复.md`](../../../notes/90-archive/analysis/launch/Forge-splash-崩溃根因与共享上下文修复.md) §5.3 与 [`notes/00-current/已知限制与待解.md`](../../../notes/00-current/已知限制与待解.md) **C11**。
> 目的：FML 1.7.10 控制台 splash 在**两个线程上各跑一个 EGL 上下文**（splash 线程 = 主上下文；主线程 = 共享上下文，整个加载期重叠）而 gl4es 只有一个进程级 `glstate` ⇒ 数据竞争 ⇒ 原生崩溃。修法是**把 glstate 变成线程局部 + 按 EGL 上下文绑定**（上游 `glx.c` 的 per-context 机制在我们 NOX11+NOEGL 的构建里根本不会被调用）。
> **2026-09-29 23:26 实机（FML splash 打开）**：跑至干净退出，日志见 `[meow-ctx] … (root)` + `… (shared child of root)`、桥 `gl4es: per-context state hook active`、零 `rethrow signo(11)`/厂商 trap/EGL 错误。**逐版本/逐设备口径以 `现状基线.md` §5 第 26 条为准**（本页不复述）。

**新增/覆盖的文件**（覆盖式，非打补丁 ⇒ 上游改动需手工合并）：

| 文件 | 内容 |
|---|---|
| `deltas/glcore/src/gl/gl4es.h` | **整份覆盖**，只改一处：`extern glstate_t *glstate;` → `extern __thread glstate_t *glstate;`（所有 TU 都必须看到 TLS 声明） |
| `deltas/glcore/src/gl/glstate.c` | **整份覆盖**，只改一处：定义改 `__thread`，并把 `default_glstate` 提到 `glstate` 之前（TLS 初始化式用 `&default_glstate`，保证任何线程都不会拿到 NULL） |
| `deltas/glcore/src/gl/meowctx.c`（**新文件**） | 上下文注册表 + `meow_gl4es_bind/unbind/forget`：首绑上下文 = 共享组根（拥有共享对象表），其后每个上下文 `NewGLState(根, 0)`（共享表、独立事务状态）——即 EGL 共享上下文语义 |
| `deltas/glcore/src/gl/meowctx.h`（**新文件**） | 上述三个导出（`-fvisibility=hidden` ⇒ 必须 `EXPORT`，桥用 dlsym 取） |
| `deltas/glcore/src/CMakeLists.txt` | 把 `gl/meowctx.c` / `gl/meowctx.h` 加进 `GL_SRC`/`GL_H` |

**桥侧调用点**（`libs/meowcraftlib/.../meowcraftbridge/egl_gl.c`）：每次成功的 `eglMakeCurrent` 之后通知 gl4es —— 主上下文（`egl_bind`）、共享上下文（`meowMakeCurrentFor` 次级分支）、以及 release/销毁（`EGL_NO_CONTEXT`；销毁时另调 `meow_gl4es_forget`，**进程退出时 `meowTerminate` 对 primary 也调 `meow_gl4es_forget`**）。符号用 `dlsym` 解析（**不加链接期依赖**）；旧 `libgl4es.so` 缺符号时打**一条**英文日志并永久降级（不崩）。**新硬门（2026-09-30 改三态，M-1）**：hook 可用性判定为 `UNKNOWN`/`ABSENT`/`PRESENT`，解析**不再依赖**"已发生过一次成功 `eglMakeCurrent`"——`egl_ensure_context()` 的 gl4es(FPE) 分支在**建上下文时**即 `gl4es_ctx_hook_state()`（dlopen + dlsym，安全于 `initialize_gl4es()` 之前），且 `meowCreateSharedContext` 在判定前先强制解析（`UNKNOWN` 也先尝试），只有 `PRESENT` 才放行共享上下文：`ABSENT`（旧件）打 `shared ctx refused: per-context gl4es state hook ABSENT from the loaded libgl4es.so (hook-less/foreign build) - FML 1.7.10 will fail at SplashProgress.java:199`，`UNKNOWN`（库都加载不出）打 `shared ctx refused: per-context gl4es state hook UNRESOLVED (libgl4es.so could not be loaded to resolve it) - …`，二者都**无条件拒绝** —— 与 `MEOW_ALLOW_SHARED_CTX` 策略正交（见 `运行时环境变量.md` §1）。

**运行期自证日志**（用来证明设备上跑的是这一版、隔离已生效）：
- `[meow-ctx] build=2026-09-30-ctxiso-tls3 tls=1 registry=on`（首次绑定）
- `[meow-ctx] ctx=0x… -> state=0x… (root: owns shared tables)` / `(shared child of root)`
- 桥侧：`gl4es: per-context state hook active (meow_gl4es_bind)`；**确无符号**时 `gl4es: meow_gl4es_bind ABSENT in the loaded libgl4es.so (hook-less build) …`（与"尚未解析/加载不出"的 `UNRESOLVED` 相区分）
- 桥侧硬门（hook 非 `PRESENT` + 有人要共享上下文）：`shared ctx refused: per-context gl4es state hook ABSENT from the loaded libgl4es.so (hook-less/foreign build) - FML 1.7.10 will fail at SplashProgress.java:199`（旧件）或 `… hook UNRESOLVED (libgl4es.so could not be loaded to resolve it) …`（加载不出；见上「桥侧调用点」）
- M-2 已知限制（**仅日志，不改共享语义**）：share-group root 被 `meow_gl4es_forget` 遗忘而注册表仍有活跃子状态时，打 `[meow-ctx] WARN: share-group root forgotten while N child state(s) still alive; the next NewGLState(NULL) starts a NEW object-table group (EGL share group split) - known limitation, see meowctx.c M-2 note`（触发 = **首个被绑定的上下文（root）先于其子被销毁**；进程正常退出不触发）

**TLS 说明**：OHOS 的 clang 默认走**模拟 TLS**（`__emutls_*`，运行时自带、**不新增 DT_NEEDED**；已用 SDK clang 静态核过 `__emutls_get_address` 会被链进 .so）。`__thread` 每次访问是一次 `__emutls_get_address` 调用 ⇒ 若实机看到明显掉帧，需评估 TLS 模型或每线程缓存。

> ✅ **digest 已定（本版 tls3；现已被文末「显示列表 id 撞号」版取代）**：sha256 `35a81e4c67c29dfe515eb56ac77a2280108876fd3274e23140b9202ad4a44ad2`，1,292,568 B（tag `2026-09-30-ctxiso-tls3`）；曾装到 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so` + `natives.manifest`（tag `common`），并同步 `notes/30-supply-chain/{assets-digests.txt,per-so-catalog.md}`（v44）。本件（tls3）相对上一随包件（tls2 `ea15f779…`）只加了一条 **M-2 观测 warn**（root 被遗忘而仍有子存活；纯日志 + 注释，**共享语义不变**、不做引用计数），**无新开关**；同 SDK + 同构建路径 **2× 干净重建 + `cmp` 逐字节一致**（2026-09-30 实测）。**该节时随包件 = `993672d9…`（tag `2026-10-01-ctxlistid2`）；其后 v49/v50，当前见文末 v50 节。**
> 🧪 **构建脚本自检（2026-09-30）**：`build_gl4es_meow.sh` 现打印 `delta-content-sha256`（delta 树内容摘要 = 排序后的 路径+字节 摘要），并在末尾与 `artifact-sha256` **并列**输出，另支持 `--expect-digest H`（或 `$MEOW_GL4ES_EXPECT_DIGEST`）断言产物哈希 ⇒ 防"改了 delta 忘重打/重装 .so"。本次 `delta-content-sha256` = `f449b7791cea1407f2bd76de9d63d39f99bcad04db54149080a725c62acc4f58`。
> ⚠️ **本轮未做（后续项）**：**共享对象表**（`texture.list`/`buffers`/`glsl`/`headlists`/`fpe_cache`/fbo/sampler/query 表）的并发加固。两个上下文按 EGL 语义**共享**这些 khash 表（`NewGLState(根)` 拷指针），而两个线程会并发改它们 ⇒ 仍有**概率性**风险。**不是"加个叶锁"就能了事**：显示列表的 `glEndList` 会 `free_renderlist(kh_value(...))`、`glCallList` 又会遍历它（释放/遍历交叉 ⇒ 需要**引用计数**），而纹理/程序表的 get-create-delete 也不是单次原子操作；且这些改动散落在 `gl4es.c`/`texture.c`/`texture_params.c`/`program.c`/`shader.c`/`fpe_cache.c`/`framebuffers.c`… 十余个大文件里 —— 覆盖式 delta 的维护代价很大。**本隔离已实机验证消掉该崩溃（2026-09-29 23:26）**；若后续仍出现概率性崩溃，再取 `faultlog` 原生栈决定要不要做引用计数。（**v48 进展（2026-10-01）**：`headlists` 的 `glGenLists()` **扫描+插入**已套 `glgenlists_lock`、`drawing.c` 的三处 QUADS 索引缓存已补齐叶锁；**其余表仍未做**，见文末 v48 节与 `notes/00-current/已知限制与待解.md` §C。）

## Meowcraft delta：显示列表 id 撞号（双 GL 上下文）（2026-10-01；状态见 `notes/00-current/现状基线.md` §5 第 26 条）

> 背景与全部取证：工作区根 `stuffs/research/optifine-legacy-render/CTX-LIST-ROOTCAUSE.md` 与 `ENTITY-ARRAYS.md`。
> **症状**：**实体部件被拉成巨大错边形 / 部件缺失 / 错色块 / 第一人称手消失**，且**FML splash 结束后仍坏**（⇒ 不是 splash 自身的问题）。
> **机制（一句话）**：FML splash 会同时存在**两个 EGL 上下文**（splash 线程 + 主线程，属同一共享组）。gl4es 的 `headlists`（显示列表 id → renderlist）按 EGL 语义**在组内共享**，而 `glstate->list.count` 是**每上下文**的：上下文 A 已用 id 1..N，上下文 B 的 `list.count` 从 0 起，而 `glGenLists()` 用「**值非 NULL = 被占用**」判空 ⇒ B 会**重新发出 A 已用的 id**；`glEndList()` 又**无条件** `free_renderlist(共享槽旧值)` 后再写入新列表 ⇒ A 的 id 被 B **顶替**、A 回放时拿到 B 的几何 ⇒ 拉花 / 缺失 / 错色。
> **修法（根因修复，`deltas/glcore/src/gl/gl4es.c`）**：`glGenLists()` 的占位检测由「**看值**（`headlists[id] == NULL`）」改为「**看键**」—— 新增 `gl4es_glListReserved()`，以「id 是否出现在 keyed 表里」为准。**为什么"看值"不够**：共享槽里可以存在**合法 NULL**（列表已删 / 尚未 realize），用值判空会把"已占用"误当"空闲"；改用键后两个上下文各自的 `list.count` **再不会**发出已被占用的 id。
> **判断：「关 FML splash」只是绕过，根因已修**。撞号是共享 `headlists` 与每上下文 `list.count` 的**语义错配**，关掉 splash 只是少一个并发上下文、让问题不显现；`glGenLists()` 看键修复才是根因处理。
> **v48 收尾（在撞号根因修复之上，四处，tag `2026-10-01-ctxlistid2`）**：① `drawing.c` 补**第三处** QUADS 叶锁（`glMultiDrawArrays`）+ 改正两处注释里写错的函数名（→ `glDrawArraysInstanced`）；② `gl4es.c` 给 `glGenLists()` 的**扫描+插入**套文件级 `glgenlists_lock`（依据：FML splash 在**第二线程**驱动第二个共享 EGL 上下文、与主线程整段加载期并发 ⇒ 真可达）；③ `list.c` OOM 分支补 `mode_init_cap = 0`；④ `list.c` 措辞改正（"唯一"→"该族里目前只处理的一个"）。**未改**：`glMultiDrawArrays` 的 QUADS 索引循环 `for(k=0,j=indfirst; k+3<indcnt; k+=4,k+=4)` 的 `j` 不前进（与孪生 `glDrawArrays` 的 `i+=4,j+=4` 不一致 ⇒ 疑上游笔误；路径不可达且属上游，登记在册）。

**新增被 delta 覆盖的文件**（覆盖式，非打补丁 ⇒ 上游改动需手工合并）：

| 文件 | 改动 | 风险分级 |
|---|---|---|
| `deltas/glcore/src/gl/gl4es.c` | ① `glGenLists()` 占位检测：看值（NULL）→ **看键**（新增 `gl4es_glListReserved`）⇒ 修"两个 EGL 上下文发出同一批 display list id"；② （v48）给 `glGenLists()` 的**扫描+插入**套**文件级** `glgenlists_lock` ⇒ 消共享 `headlists` 的 scan+insert 并发 | **根因修复**（①，仅改 id 分配判定）+ **硬化**（②） |
| `deltas/glcore/src/gl/list.c` | ① `append_calllist()`：深拷贝 `mode_inits`（该族里**目前只处理的一个**"被 `memcpy` 共享却被 `free_renderlist` 无条件 `free`"的数组）⇒ 修双释放 / 悬垂；② （v48）该深拷贝分支 OOM 时补 `mode_init_cap = 0`（否则 `list_add_modeinit()` 跳过 realloc、经 NULL 指针写 `mode_inits[0]`）；③ （v48）措辞改正："唯一"→"该族里目前只处理的一个" | **硬化** |
| `deltas/glcore/src/gl/drawing.c` | `GL_QUADS` 立即路径的**进程级静态索引缓存**加叶锁 ⇒ 消并发竞态；**v48 补齐第三处**（`glDrawArrays` / `glDrawArraysInstanced` / `glMultiDrawArrays` **三处**；其中 `glMultiDrawArrays` 的缓存全仓无调用者 ⇒ 证据上不可达，仍加固），并把两处注释里写错的函数名改正为 `glDrawArraysInstanced` | **硬化** |

**自证 / 产物 / 校验**：
- 自证 tag = **`2026-10-01-ctxlistid2`**（`deltas/glcore/src/gl/fog.c` 的 `MEOW_GL4ES_BUILD_TAG`，即设备日志 `[meow-gl4es] build=…` 那行）。
- 产物 = `stuffs/research/gl4es/out/libgl4es.so`，sha256 `993672d9659135cf24d259beda00bf264b025c6ab6204d3ca610628611a45562`，**1,292,568 B**；`delta-content-sha256` = `c8c21d68637079b63c6db9298fed3bb35e45295cf308ec571048e9c354a5111a`（上一版 `7a015405…`）。
- **同 SDK + 同构建路径 2× 干净重建 + 哈希一致（本次实测）**；`strings` 自证产物内含 `2026-10-01-ctxlistid2`。已装到 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so` + `natives.manifest`（tag `common`）。
- **实机验收：已验证（2026-10-01）**：用户导出日志 `Harmomeow-Craft-Launcher/.logs/This PC-1790866511-hilog.txt` 实测 `[meow-gl4es] build=2026-10-01-ctxlistid2` ✓、**`shared ctx created` 出现**（FML splash 第二上下文开着 ⇒ 修复在病态条件下成立）✓、无 `CROSS-CTX`、`lockCursor rc=0` ×8 无失败 ✓、四症状（天上巨三角/错色块/缺胳膊少腿/第一人称手）用户实机确认正常 ✓。
> ⚠️ 仍未做（承接上节后续项）：**共享对象表并发加固**仍未做 —— 本轮（v48）除给 `glGenLists()` 的**扫描+插入**套了文件级 `glgenlists_lock`、并给 `drawing.c` 的三处 QUADS 索引缓存补齐叶锁外，**其余跨上下文共享表（textures / fpe_cache / glsl / buffers / fbo / samplers / queries）仍无锁**，`headlists` 的**释放 / 遍历交叉需引用计数**、`renderlist` 的 `vbo_array`/`vbo_indices`/`ind_lines`/`final_colors` 仍按 memcpy 共享无引用计数。残留项登记见 `notes/00-current/已知限制与待解.md` §C。

## v49：恒等雾归一化（2026-10-21，修 PR #2 的缓存键缺口）

**背景**：PR #2（`57bd4b6`）在 `fpe_shader.c` 的 4 个雾生成点按 `glstate->fog.density==0` 省略雾代码。方向对（density==0 时 EXP/EXP2 是恒等变换），**落点错**：FPE 程序按 `fpe_state_t` 缓存（`fpe_cache.c` 的 `memcmp` + khash），而 `fpe_state_t` 里**没有 density**（`fpe.h`）⇒ 判定在"首次编译某状态组合"时被冻死：

- 先在 density=0 编 ⇒ 世界同组合（density>0）**丢雾**；
- 先在 density>0 编 ⇒ GUI（density=0）**继续黑**；
- PSA（`.gl4es.psa`）同样以该结构体为键 ⇒ 旧档案可绕过修复。

**改法**（最小面）：把判定搬到缓存键的归一化处 —— `fpe.c` 的 `fpe_ReleventState()`（`fixed` 路径的唯一收口，每 draw 重算）：

- 条件：`fixed && fog && !vertex_prg_enable && !fragment_prg_enable && mode∈{EXP,EXP2} && glstate->fog.density==0` ⇒ `dest->fog = 0`，直接落到既有 fog-off 变体；
  （ARB/oldprogram 路径排除：`need_fogcoord` 会强制发雾、而归一化会把 fogmode/source/dist 清零 ⇒ 会改掉 FogSrc 来源）
- **生成器必须消费归一化后的状态**：`fpe_program()` 里 `fpe_VertexShader/FragmentShader` 原本传的是**原始** `glstate->fpe_state` ⇒ 只改 key 的话"雾代码照样生成"（2026-10-21 实测：`[fogshader] prog=22 .fog=1`，1.16.5 字形仍旧全黑）。已改为传 `&state`（与 `fpe_CustomShader(&state)` 同源）；`[fogshader]` / `[meowshader]` 诊断也改成用归一化状态重算，否则 dump 会继续误导；
- 生成器 4 处回到上游原样 `if(fog)`，删除 `meow_fog_noop()`；
- 开关 `MEOW_FOG_NOOP=0` 关回上游行为；
- 首次归一化打 `[fog] identity fog collapsed to fog-off variant (mode=N density=0)`（修法自身的装机自证）；
- **不需要 bump `CACHE_VERSION`**：旧 PSA 里 fog=1 的条目只会在 density>0 的查找中命中（本就该带雾代码）；density=0 的查找归一化成 fog=0 ⇒ 必然 miss 并现场编译。

**边界**：仅 `fixed`（固定管线）路径生效 ⇒ 自定义 / ARB shader 路径不动；`GL_LINEAR` 不纳入；`MEOW_FOG_FORCE_RADIAL` 无关。density 0↔非 0 切换会各编一次（每种状态组合最多 2 个变体），1.16 只在"菜单↔世界"之间切换，可忽略。

**产物 / 校验**：

- tag = `2026-10-21-fog-identity-state`
- sha256 = `60f57b387bd8d62c52cfd8044dfd1d41e3f223187ac3d89fa5ced88bf952269b`，**1,297,272 B**
- `delta-content-sha256` 的口径（与 `build_gl4es_meow.sh:113-114` 实现一致）：对 `deltas/glcore` 下所有文件按相对路径（含 `./` 前缀）排序，逐行取 `sha256sum <file>` 的整行输出（形如 `hash  ./path`），再对这份清单整体取 sha256：
  `( cd deltas/glcore && find . -type f -print | LC_ALL=C sort | while IFS= read -r f; do sha256sum "$f"; done | sha256sum | cut -d' ' -f1 )`
- `delta-content-sha256` = `3b9434e6525df2d8cec03a60033b41dc9c8128f060611ceecff0e1d4807e64dc`
- 同 SDK + 同路径 **2× 干净重建 + `cmp` 逐字节一致**（本次会话实测；构建日志每次覆盖写，事后无法回看 ⇒ 结论只能靠这里记录）
- 已装到 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so` + `natives.manifest`（整文件哈希一致）
- ⚠️ **HSP 内件不是源件的逐字节副本**：打包期去掉了 `.codesign`（16,384 B）与 `.comment`（286 B），整文件 1,297,272 → **1,277,120 B**。校验要比 `.text`（`llvm-objcopy --dump-section .text=/tmp/a.bin`，两份 `cmp`，本轮 921,808 B 一致）或 `strings` 看 tag —— **不要用整文件哈希判"装错件"**。
- 实机验收：**1.16.5 主菜单文字已恢复**（用户实测，2026-10-21；首次通过的件是 `e8180c0a…`，其后只加 ARB 守卫 / 诊断字段 / 命名整理，未改 1.16.5 路径）。进世界雾、1.7.10 + OptiFine `Fog: Fast`、1.20.6 + Fabric 三项是在 `4796a180…`（仅 key 归一化那版）上验的；`e8180c0a…` 起生成器入参改变（所有 FPE 变体都受影响）⇒ 这三项待在本件复验。notes 侧（`现状基线` §5 第 26 条等）待同步。

**注（归因）**：PR 原述"驱动没把 struct uniform 的 density 传给 GPU"与"未设置的 uniform = 0 ⇒ `FogF=1` ⇒ 恒等"自相矛盾；本修**不依赖该解释**（恒等即可省略）。notes 里按"实测该批绘制 `FogF` 被判为 0、机制未定、已规避"记录，别把可能错误的归因写成定论。

## v50：保留 24-bit 深度缓冲，修复 MC 1.16.5 Fancy 云层 Z-fighting（2026-12-23；r2 修复件）

**症状**：GL4ES 下运行 MC 1.16.5（`graphicsMode` / Fancy 3D 云）时，远处云层底面出现大块阶梯状亮白条纹与细胞缝隙（底面 `(168,175,193)` 被内部侧壁 `(209,216,234)` / `(189,196,214)` 大面积穿出）。

**根因**：
1. MC 1.16.5 `Framebuffer`（`deg.class`）用 `glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL)` 创建主 FBO 深度纹理，再用 `glFramebufferTexture2D(..., GL_DEPTH_ATTACHMENT, ...)` 绑定；
2. 上游 gl4es（`v1.1.6-91-g81547d98`）`src/gl/texture.c` 的 `swizzle_texture()` 把 `dest_type` 硬编码初始化为 `GL_UNSIGNED_BYTE`（忽略调用方 `*type`），`GL_DEPTH_COMPONENT` 分支没有 `GL_OES_depth24` 感知（上游会落到 `GL_UNSIGNED_SHORT` = 16-bit），且随后 `internal2format_type()` 见 `*type == GL_UNSIGNED_SHORT` 也不再检查 `hardext.depth24`；
3. 在 `near=0.05` / `far=832`（`renderDistance=13`）下，16-bit 深度在 `z≈200–250` 处的单步量化误差达 **12–19 格**，使 `RenderSystem.disableCull()` 下相交的 3D 云底面与侧壁产生严重阶梯状 Z-fighting；
4. 同时，`framebuffers.c`（`!hardext.depthtex` 回退与 `glRenderbufferStorage` 的 `GL_DEPTH_COMPONENT`/`GL_DEPTH_COMPONENT32` 映射，以及 depth 尺寸查询）及 `texture.c`（`renderdepth` resize）也无条件硬编码了 16-bit。

**改法**（覆盖式 delta，新增 `texture.c` / `framebuffers.c`，更新 `fog.c` tag；两文件顶部均带覆盖式头注释）：
- `deltas/glcore/src/gl/texture.c`：
  - `swizzle_texture()` 在 `hardext.depthtex` 下按 `*type` 选深度类型：`*type==GL_UNSIGNED_SHORT` → `GL_UNSIGNED_SHORT`；否则 `hardext.depth24` 为真 → `GL_UNSIGNED_INT`（24-bit），否则回退 `GL_UNSIGNED_SHORT`。
  - **严格覆盖边界**：unsized `GL_DEPTH_COMPONENT`（含 `GL_FLOAT` / `GL_UNSIGNED_INT`，即 MC 1.16.5 主 FBO 路径）在 depth24=1 时得到 24-bit；显式 `GL_DEPTH_COMPONENT16` **仅在 `type==GL_UNSIGNED_SHORT` 时**保持 16-bit（`internalformat=GL_DEPTH_COMPONENT16 + GL_FLOAT` 在 depth24=1 时会得到 24-bit）；`internalformat=GL_DEPTH_COMPONENT24` 的映射仍是上游缺口（`swizzle_internalformat()` 无该 case，落入 `GL_RGBA`），本版**不新增 case**。原先把 `*format==GL_DEPTH_COMPONENT24/32` 当可触发条件的写法在本调用链不可达，已删除；实际 MC 路径行为不变。
  - `renderdepth` RBO resize 按 `hardext.depth24` 选 `GL_DEPTH_COMPONENT24` / `GL_DEPTH_COMPONENT16`；首次深度纹理分配打一行自证日志 `[meow-gl4es] depth-tex ...`。
- `deltas/glcore/src/gl/framebuffers.c`：
  - 两处 `!hardext.depthtex` RBO 回退与 `glRenderbufferStorage()` 的 `GL_DEPTH_COMPONENT`/`GL_DEPTH_COMPONENT32` 分支按 `hardext.depth24` 选 `GL_DEPTH_COMPONENT24` / `GL_DEPTH_COMPONENT16`；
  - `glGetFramebufferAttachmentParameteriv` 的 `depthtex==0` 分支返回 `hardext.depth24 ? 24 : 16`（不再写死 16，与 RBO 实际格式一致）；
  - 首次回退打一行自证日志 `[meow-gl4es] depth-rbo fallback ...`（两处 fallback 共用一个一次性 flag，最多一行）。
- `deltas/glcore/src/gl/fog.c`：`MEOW_GL4ES_BUILD_TAG` 更新为 `2026-12-23-depth24-r2`。

**r2 相对 r1（`2026-12-23-depth24`）的差异**：删除不可达 `*format==GL_DEPTH_COMPONENT24/32` 判断并简化为等效的 `*type==GL_UNSIGNED_SHORT` / `depth24` 选择（MC 路径不变）；depth 尺寸查询改 `24/16`；RBO fallback 日志 flag 合并；两文件加头注释；tag 升 r2；README 指针/口径/覆盖声明同步。**产物因此变化，需重新验证。**

**产物 / 校验（r2 修复件）**：
- tag = `2026-12-23-depth24-r2`
- sha256 = `9ef67483b1410c684b3d9040b130befafa6576b2298d24897c08b0d7de8416f6`，**1,283,776 B**（本机 OHOS SDK 26.0.0.38 / Clang 15.0.4 / LLD 15.0.4 构建；构建源码副本路径为 `stuffs/prs/pr-8/tmp/fix-build/meow-gl4es-src`，源路径会编入产物 ⇒ 跨路径/跨 SDK hash 不同；已装到 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so` + `natives.manifest`，哈希一致，`install_natives.sh --verify` 通过）
- `delta-content-sha256` = `c7f1095498f9082ad96d9f5e2766c4fa73801abd02156fe5d5e22ea08aa443af`
- 同 SDK + 同路径 **2× 干净重建 + `cmp` 逐字节一致**（2026-12-23 本机实测；两次产物均 `9ef67483…`；日志 `stuffs/prs/pr-8/tmp/fix-build/build{1,2}.log`）
- **实机状态**：初版 **r1**（tag `2026-12-23-depth24`，sha256 `195f3899…`，1,276,040 B，Windows OHOS SDK 构建）已在 MatePad Edge（`1.16.5-fabric-0194`，Maleoon 916B Zink）实测：`[meow-gl4es] build=2026-12-23-depth24 force_radial=1`、`[meow-gl4es] depth-tex depthtex=1 depth24=1 ifmt=0x1902 fmt=0x1902 req_type=0x1406 -> dest_type=0x1405`，无 `LIBGL:`/帧缓冲错误，云层阶梯状亮白伪影与缝隙消失。**r2** 已被下节合并件 `2026-12-23-depth24-r2-sodium` 替代（后经 `-sodium-ebo`/`-sodium-ebo2`）；**`-sodium-ebo2` 已于 2026-12-24 在 MatePad Edge 1.16.5 复测通过**，见对应节；1.7.10 Forge + OptiFine、1.20.6 Fabric 与 1.16 GL4ES + Fabric 亦已在该件实测通过（`notes/00-current/现状基线.md` §5 第 26 条，2026-12-24）；`maxlevel` 新件已实测通过，见下节。
- 备注：`delta-content-sha256` 口径见上节 v49 的说明（已按 `build_gl4es_meow.sh` 实现修正）；r1 的 Windows 构建件（`195f3899…`）与 r2 的 Linux 构建件（`9ef67483…`）不可互比；notes 侧已记录本件 `247e01df…`（`现状基线` §5 第 26 条、`per-so-catalog`、`assets-digests`）；评审/修复记录见工作区根 `stuffs/prs/pr-8/{review.md,fix.md,fix.patch,fix/}`。

## Meowcraft delta：Sodium 0.2.0 `gl4es3` 进世界崩溃与错绘修复（2026-12-23；基于 v50 r2）

**触发场景**：MC 1.16.5 Fabric + Sodium 0.2.0（`gl4es3` 后端）进入世界即触发主渲染线程 `SIGSEGV`（`use_compact_vertex_format: true`）；关闭紧凑顶点格式后虽不崩溃，但每个区块仅渲染出首格 1 个面。

**根因**：
1. `drawing.c` 的 `should_intercept_render()` 调用 `valid_vertex_type(ATT_VERTEX.type)`；上游 `enum_info.h` 未包含 `GL_UNSIGNED_SHORT`（Sodium 0.2.0 紧凑顶点格式 `HFPModelVertexType` 将 `a_Pos` 绑在 attrib `0` 且类型为 `GL_UNSIGNED_SHORT`），即使 `hardext.esversion > 1`（GLES 2/3 原生支持）也会误判为需要拦截，走入 `arrays_to_renderlist()` → `copy_gl_pointer_*()`，将 VBO 偏移直接当作 CPU 指针解引用导致 `SIGSEGV`；
2. `drawing.c` 的 `gl4es_glMultiDrawArrays(GL_QUADS)` 存在上游笔误 `for (int k=0, j=indfirst; k+3<indcnt; k+=4, k+=4)`（未递增 `j`），导致每个区块只画出 `indfirst` 处的 1 个面且 `indices` 尾部为未初始化堆内存；此外 `GLushort` 索引在 `first + count > 65536`（最大索引 `first+count-1 > 65535`）时会溢出。

**改法**（覆盖式 delta，基于上游 `2026-12-23-depth24-r2`，更新 `drawing.c` 与 `fog.c` tag）：
- `deltas/glcore/src/gl/drawing.c`：
  - `should_intercept_render()` 在 `hardext.esversion > 1` 时放行 `GL_UNSIGNED_SHORT`；
  - `gl4es_glMultiDrawArrays(GL_QUADS)` 修复 `k+=4, k+=4` → `k+=4, j+=4`，并在 `first + count > 65536` 且 `hardext.elementuint` 时回退到 `GLuint` 索引缓冲；首次调用输出一行自证日志 `[meow-gl4es] mda(QUADS) ...`。
- `deltas/glcore/src/gl/fog.c`：`MEOW_GL4ES_BUILD_TAG` 更新为 `2026-12-23-depth24-r2-sodium`。

**产物 / 校验（上一版）**：
- tag = `2026-12-23-depth24-r2-sodium`
- sha256 = `8796b51c54a8ee99e97daebc5c44be025f7d38d0cca16f407b427230a1c7874e`，**1,276,832 B**（Windows OHOS SDK 26.0.0 / Clang 15.0.4 构建，已被后续 `2026-12-23-depth24-r2-sodium-ebo` / `-sodium-ebo2` 取代）
- `delta-content-sha256` = `47e9d09d1a5b814ef4241ab1dbacd89f96be9714ff06efad383524a1b3ce1fad`（按 `2d475f5`/`c290ee7` 提交树复算；**原记录 `de42c3a0…` 与提交树不符**，2026-12-23 评审更正；该版产物 `8796b51c…` 未随仓库留存，无法再次复现）
- 同 SDK + 同路径 **2× 干净重建 + `cmp` 逐字节一致**（2026-12-23 实测）。
- MatePad Edge（`1.16.5-fabric-0194`，`gl4es3`，`glthread=0`，Iris `enableShaders=false`，Sodium 全部性能选项开启含 `use_compact_vertex_format: true` / `use_chunk_multidraw: true` / `use_vertex_array_objects: true` / `allow_direct_memory_access: true`）实机日志：
  - `[meow-gl4es] build=2026-12-23-depth24-r2-sodium force_radial=1`
  - `[meow-gl4es] depth-tex depthtex=1 depth24=1 ifmt=0x1902 fmt=0x1902 req_type=0x1406 -> dest_type=0x1405`
  - `[meow-gl4es] mda(QUADS) first=0 count=152 primcount=7 uint=1`
  - 进世界稳定无崩溃；1.7.10 冒烟仍待做。

## Meowcraft delta：`GL_QUADS` 静态 GPU EBO + 状态提升 + 相邻范围合并（2026-12-23；上一版 = `2026-12-23-depth24-r2-sodium-ebo2`）

**背景**：`2026-12-23-depth24-r2-sodium` 在 MatePad Edge（`gl4es3 + glthread=on` + Sodium `0.2.0` `Oneshot`）下稳态为 **45–48 FPS**（vsync 60 Hz）。剖析 `drawing.c` 后发现 `gl4es_glMultiDrawArrays(GL_QUADS)` 和 `gl4es_glDrawArrays(GL_QUADS)` 在每次子绘制中均：
1. 向 `gles_glDrawElements` 传入 CPU 客户端索引指针（`GL_ELEMENT_ARRAY_BUFFER=0`），迫使 Mesa Zink `glthread` 每次将索引表 `memcpy` 进瞬态上传缓冲；
2. 对每个区块的最多 7 个面组重复执行 `pthread_mutex_lock(&quads_lock)` → `realize_textures(1)` → `realize_glenv()`（含 khash 查找与 16 路 attrib 遍历）→ `gles_glDrawElements`。

**改法**（覆盖式 delta，更新 `drawing.c` 与 `fog.c` tag）：
- `deltas/glcore/src/gl/drawing.c`：
  - 新增按 `glstate_t*` 隔离的静态 GPU `GL_ELEMENT_ARRAY_BUFFER` 缓存（`meow_quad_ebo_t`，最多 24 槽 + TLS 1 项快路径，排除 `default_glstate`；句柄直接来自 `gles_glGenBuffers`，不进入 `glstate->buffers`）。`u16` 覆盖 `0..65535`（`196,608 B`，`GL_STATIC_DRAW`），`u32` 在 `hardext.elementuint` 时按 4096 顶点步长惰性扩容；
  - `gl4es_glDrawArrays(GL_QUADS)` 对非负、`first % 4 == 0`、`first + count <= 65536`、`glstate->vao->locked == 0` 且无 `GL_BGRA`/`GL_DOUBLE` 启用属性的绘制走静态 `u16` EBO；
  - `gl4es_glMultiDrawArrays(GL_QUADS)` 对符合条件的整批调用预扫后将 `realize_textures(1)` / `realize_glenv()` / EBO 绑定提到循环外，并将相邻且同索引类型的 `GL_QUADS` 范围合并为单次 `gles_glDrawElements`（实测首调 `primcount=7 raw=6 merged=1`）；其余情况（未对齐/`GL_BGRA`/`GL_DOUBLE`/`GL_SELECT`/`glLockArraysEXT`/`OOM`）原样回退原循环；退出前恢复 `wantBufferIndex(old_want)`。
  - 评审收尾修复（2026-12-23）：① `glstate->vao->locked != 0`（`glLockArraysEXT`）回退旧路径，保留 `glDrawElementsCommon` 的 `ToBuffer` 语义；② u16/u32 边界改为 `first + count > 65536` 才走 u32（`GLushort` 最大索引 65535，`first+count==65536` 仍合法）；③ EBO 上传后用 `glGetBufferParameteriv(GL_BUFFER_SIZE)` 复核（loader 无查询入口时沿用旧信任路径），失败则解绑/删除并置 per-slot 失败标志、回退客户端表；④ u16/u32 静态索引表分配改为先 malloc 后替换，失败 `errorShim(GL_OUT_OF_MEMORY)` 并跳过该范围；⑤ 24 槽耗尽时打一次性日志 `[meow-gl4es] quad EBO slots full (...)`，继续走客户端索引旧路径。
- `deltas/glcore/src/gl/fog.c`：`MEOW_GL4ES_BUILD_TAG` 更新为 `2026-12-23-depth24-r2-sodium-ebo2`。

**产物 / 校验（历史随包件）**：
- tag = `2026-12-23-depth24-r2-sodium-ebo2`
- sha256 = `247e01df2d94e88347aad649b86cc228236ac4caf1467ebbc077f59b7633e891`，**1,287,872 B**（Linux OHOS SDK 26.0.0.38 / Clang 15.0.4 / LLD 15.0.4 构建；构建路径 `stuffs/prs/pr-4/tmp/fix-build/meow-gl4es-src`，`--build stuffs/prs/pr-4/tmp/fix-build/build`、`--out stuffs/prs/pr-4/tmp/fix-build/out`；`DT_NEEDED: libc.so`，无 RPATH/RUNPATH；`1235` 个导出 `gl*` 符号；与 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so`、`stuffs/prs/pr-4/fix/libgl4es.so` 及 `natives.manifest` 一致；`install_natives.sh --verify` 13/13 通过）
- `delta-content-sha256` = `3a62820e62c4589441467d1200cbb0c6c249a13107032c7b79efdb40772ba85b`
- 同 SDK + 同路径 **2× 干净重建 + `cmp` 逐字节一致**（2026-12-23 本机实测；日志 `stuffs/prs/pr-4/tmp/fix-build/build{1,2}.log`，两次产物均 `247e01df…`）。仅在**同 SDK + 同 `--src`/`--build`/`--out` 路径 + 同 delta** 下可逐字节复现本 hash。
- **实机状态（2026-12-24 MatePad Edge 实测通过）**：
  - `gl4es3 + glthread=on`（`1.16.5-fabric-0194`，`3120x1843`，`D=13`，`C: 496/10000`，`E: 46/135`，Sodium `0.2.0+rev.f42b4ca` `Oneshot`，Iris `1.4.5` `enableShaders=false`，Fancy 3D 云开启）：
    - `[meow-gl4es] depth-tex depthtex=1 depth24=1 ifmt=0x1902 fmt=0x1902 req_type=0x1406 -> dest_type=0x1405`
    - `[meow-gl4es] build=2026-12-23-depth24-r2-sodium-ebo2 force_radial=1`
    - `[meow-gl4es] mda(QUADS) ebo=1 primcount=7 raw=6 merged=1 u16=4 u32=0 max16=956 max32=0`
    - **55 FPS**（`Alt+F3` 帧时间：`13 ms min / 18 ms avg / 27 ms max`，TPS `4/11/35 ms`），地形/水体/树叶/箱子/UI/Fancy 3D 云正常且无 Z-fighting，无非 `GL_PIXEL_UNPACK_BUFFER` 的 `LIBGL:` 错误，无 `quad EBO slots full`，无崩溃。
  - `openglv4 + glthread=on`（同世界，`Chunk Renderer: Multidraw`，`Active Buffers: 16–19`，`Submission Mode: Buffer`，Fancy 3D 云开启）：
    - `guard: GLv4 compatibility QUADS enabled`（历史基线：该实测在 `c295453` 上完成，原始日志为 `... for 1.16.5`；合并 `31f3bd5` 后门控统一为 `MEOW_GL_QUADS=1.16`、日志 `... for 1.16.x`；2026-12-24 起改为布尔开关 `MEOW_GL_QUADS=1`、日志不带版本，版本范围由 `RendererPolicy` 决定，见 `tools/glv4/quads-test/README.md`）
    - `guard: multiDrawArraysIndirect(QUADS) dc=7 max=208 ok=1 pv=0 prog=17 c0=(152,1,0,0)`
    - **59–60 FPS**（vsync 60 Hz 满帧；`c295453` 基线 59 FPS，加入本次新增失效钩子后 60 FPS），零 `fallback to original` / `DEVICE_LOST` / 崩溃。
  - 1.7.10 Forge + OptiFine、1.20.6 Fabric、1.16 GL4ES + Fabric 已在该件实测通过（2026-12-24，`notes/00-current/现状基线.md` §5 第 26 条）；`maxlevel` 新件的待测项见下节。

**历史：`2026-12-23-depth24-r2-sodium-ebo`（原评审件，已被 `-sodium-ebo2` 取代）**：
- 原 tag `2026-12-23-depth24-r2-sodium-ebo`，sha256 `04d1a5c2db90dac1ec80df928f3ccf0a4e33254670219f400d558583b66ffee4` / **1,280,960 B**（Windows OHOS SDK 26.0.0 / Clang 15.0.4；源路径 `C:/Users/shenjack/.gemini/antigravity/brain/…/scratch/meow-gl4es-src`），曾在 MatePad Edge 上报告 56–57 FPS。
- **记录问题（2026-12-23 评审，2026-12-24 定位根因）**：其 `delta-content-sha256` 当时记录为 `ddc4750b…`，按 Linux 口径对提交树（`ca6df8d`）复算为 `5acd0d97…` —— 已确认系 Windows 工作区 18/24 文件为 CRLF（索引内为 LF）且 Git Bash MSYS2 `sha256sum` 输出二进制 `*` 标记（`<hash> *./path` 而非 `<hash>  ./path`）所致；Git 索引 LF 字节 + Linux 双空格口径复算与 `5acd0d97…` 逐字符一致。不过该件为 Windows 个人路径构建、Linux 配方无法复现，故已被 `-sodium-ebo2` 取代。

## Meowcraft delta：支持 `GL_TEXTURE_MAX_LEVEL` 与 mipmap 完整性修复，消除远景雪地偏色（2026-12-24；上一版随包件 = `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2`）

**触发场景**：`gl4es` FPE 环境运行 MC 1.16.5（`openglv4` 无此问题）时，远处平缓雪地在大掠射角下呈现明显**偏棕/偏肉粉**（`mipmapLevels: 4` 时约 `RGB=(180,170,160), R-G=+10.0, G-B=+9.9`）；把 `Mipmap Levels` 设为 `0` 并冷启动后，远景雪地反而更亮更粉（`RGB=(219,199,196), R-G=+19.7`），且中远景石头/煤矿仍呈模糊状态（对比 `openglv4 mm0` 为锐利 `GL_NEAREST`）。

**根因**：
1. MC 1.16.5 对 16×16 方块图集调用 `glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, mipmapLevels)`（默认 `4`，因为 `16 >> 4 == 1`，level 4 恰好每方块 `1×1`，level 5 起就会跨图集把相邻不同方块混合；`mipmapLevels=0` 时设为 `0`），并只上传 `0..mipmapLevels` 级；同时 1.16.5 的 `RenderStateShard.MIPMAP_BLOCK_SHEET`（1.17+ 为 `RenderPhase.MIPMAP_BLOCK_SHEET`）把 `GL_TEXTURE_MIN_FILTER` 设为 `GL_NEAREST_MIPMAP_LINEAR`（桌面 GL 依靠 `GL_TEXTURE_MAX_LEVEL=0` 钳制在 level 0 保持 `GL_NEAREST`）；
2. 上游 gl4es（`v1.1.6-91-g81547d98`）在 `src/gl/texture_params.c:305` 把 `GL_TEXTURE_MAX_LEVEL` 仅记在 `texture->max_level` 后直接丢弃（`return; // not on GLES`），即使底层 GLES 已是 OpenGL ES 3.x 或支持 `GL_APPLE_texture_max_level`；
3. `texture.c` 在 `glTexImage2D`/`glTexSubImage2D` 收到 `level == max_level`（如 `4`）时继续用 CPU `pixel_halfscale` 强行生成 `5..10` 级直至 `1×1`（跨 sprite 混合相邻方块颜色）；且其抑制 `max_level==0` 的判断写作 `max_level==base_level && max_level==0`，而 MC 未显式设 `GL_TEXTURE_BASE_LEVEL`（默认 `-1`）导致该守卫失效；
4. `texture_params.c` 的 `realize_textures(1)` 未检查 `max_level==0`，且 `glTexImage2D` 仅在 `bound->mipmap_need` 为真且 `level == maxlevel(w,h)` 时才置 `mipmap_done=1` ⇒ 首次绘制时 `realize_textures(1)` 会对整个方块图集调用 `gles_glGenerateMipmap(GL_TEXTURE_2D)`，不仅在 `mm0` 下强行生成 `1..10` 级（导致中远景模糊+远景雪地发粉），还会在 `mm4` 下覆盖 MC 自算的 alpha-aware mipmap；同时 `gl4es_glTexParameterfv` 走 `samplerParameterfv` 分支时不递增 `bound_changed`，且 `realize_textures(1)` 调用 `gles_glGenerateMipmap` 前未保证 `gleshard->active == i`；
5. **r2 补修的通用缺口（原 PR #10 首版）**：`mipmap_done=1` 在 `level >= max_level` 时只判 `MEOW_TEX_MAX_LEVEL` 开关、未判「该 target 的 `GL_TEXTURE_MAX_LEVEL` 是否真正可转发」。在纯 ES2 / 无 `GL_APPLE_texture_max_level`（`has_max_level=0`）且 `max_level>0` 时，MC 1.16.5/1.7.10 逐 sprite 在 `level==max_level` 上传的 1×1 子矩形不会补 `>max_level`；`realize_textures` 又因 `mipmap_done=1` 跳过 `glGenerateMipmap` ⇒ `>max_level` 级只剩 `NULL` 分配（未定义/黑），上游本会用 `glGenerateMipmap` 填满。且 `glCopyTexSubImage2D`/`glCompressedTexImage2D` 等其它 `max_level`/mipmap 合成调用方未纳入同一门控。

**改法**（覆盖式 delta：新增 `texture_params.c`、`texture_read.c`、`texture_compressed.c`、`meowtexmax.h`、`tools/gl4es/tests/test_max_level.c`；更新 `texture.c` 与 `fog.c` tag；**按能力/目标而非 MC 版本分支，覆盖所有 mip 合成调用方**）：
- `deltas/glcore/src/gl/meowtexmax.h`（纯决策 helper，host 可测）：`meow_tex_max_level_supported(esversion, ver, exts)`（ES3/`GL_VERSION` 含 `"OpenGL ES 3."`/精确扩展 token `GL_APPLE_texture_max_level`）、`meow_tex_max_level_target_for(target)`（1D/2D/3D/RECT→2D；cube/cube-face→CUBE；proxy/未知→0）、`meow_tex_mark_mipmap_done`、`meow_tex_reset_mipmap_done`、`meow_tex_suppress_zero_max`；
- `deltas/glcore/src/gl/texture_params.c`：
  - `meow_gles_has_tex_max_level()` 进程内原子缓存一次探测；**FPE 下 `LIBGL_ES=2` 使 `hardext.esversion=2`，故 `GL_VERSION` 回退是必需的**（本机 EGL 探针：请求 ES2 上下文实际报 `OpenGL ES 3.2 B312`）；打印一行自证 `[meow-gl4es] tex-max-level=<0|1> (es3=... apple_ext=... ver=...)`；`MEOW_TEX_MAX_LEVEL=0` 为整组开关；
  - `meow_tex_max_level_target(target)` 是唯一「能否钳制」决策点（`has_max_level` + target 归一）；`gl4es_glTexParameterfv(GL_TEXTURE_MAX_LEVEL)` 在可转发时 `realize_bound` 后转发 `gles_glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, param)`（cube/face 显式绑定 cube 对象）并刷新 `bound_changed`；`samplerParameterfv` 命中分支同样刷新 `bound_changed`；
  - `get_texture_min_filter()` 与 `realize_textures(1)` 在 `max_level==0 && base_level<=0` 时把 `*_MIPMAP_*` 折叠为 `GL_NEAREST`/`GL_LINEAR` 并置 `mipmap_need=0`；`realize_textures(1)` 在调用 `gles_glGenerateMipmap(target)` 前同步 `gleshard->active = i`（整组均受 `MEOW_TEX_MAX_LEVEL` 门控）；
- `deltas/glcore/src/gl/texture.c`：`glTexImage2D`/`glTexSubImage2D` 的 `has_max_level` 改由 `meow_tex_max_level_target(target) != 0` 决定；**只有可转发时**才钳制 `>max_level` 合成循环、才在 `level>=max_level` 置 `mipmap_done=1`（`meow_tex_mark_mipmap_done`）；`level==0` 的 `mipmap_done` 复位用 `meow_tex_reset_mipmap_done`（`enabled && (!valid || 尺寸变化 || max_level==0)`）；`suppress_zero_max` 用纯 helper；`glTexStorage2D` 用 `meow_tex_max_level_target` 转发（含 cube 绑定/`errorGL`）；不可转发时保持上游合成 + `realize_textures` 的 `glGenerateMipmap` 回退；
- `deltas/glcore/src/gl/texture_read.c`（`glCopyTexSubImage2D` 的独立 mipmap 路径）与 `deltas/glcore/src/gl/texture_compressed.c`（DXT 模拟的 `level>0` 手写合成循环）同样接入 `meowtexmax.h`：可转发时按 `max_level` 截断/标记 done，不可转发时保留上游 `glGenerateMipmap`/循环；
- `deltas/glcore/src/gl/fog.c`：`MEOW_GL4ES_BUILD_TAG` 更新为 `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2`；
- `tools/gl4es/tests/test_max_level.c`：host 测试（30+ 断言）覆盖扩展 token、能力判定、target 归一、P1-1 门控、reload 复位、`base_level=-1`/mm0、`MEOW_TEX_MAX_LEVEL=0` 严格回退；命令见文件头。

**`MEOW_TEX_MAX_LEVEL=0`（严格 A/B 回退）**：禁用探测（不查 GL、返回 0，仅打印一行 disabled）、MAX_LEVEL 转发/cube 绑定、`bound_changed` 刷新、min-filter 折叠、`mipmap_need` 抑制、`level==0` 的 `mipmap_done` 复位、`suppress_zero_max` 新式（回到 `max==base && max==0`）、合成循环上限、`mipmap_done` 新置位、copytex/compressed 新门控、`glTexStorage2D` 转发、`realize_textures` 的 active/target 修复 ⇒ 对 `GL_TEXTURE_MAX_LEVEL`/mipmap 语义与上游 gl4es 等价（保留的差异：一行 stderr 提示；env 首次探测后进程内缓存、需重启；depth24/QUADS/fog/ctx 等既有 Meowcraft 修复与本机制无关、不随该开关回退）。

**产物 / 校验（上一版随包件，Linux 重建 r2）**：
- tag = `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2`
- sha256 = `cb851baf12e3995377833e108a75808339b8e1426217bdc43f07249a45283ee4`，**1,291,968 B**（Linux OHOS SDK 26.0.0.38 / Clang 15.0.4 / LLD 15.0.4；构建路径 `stuffs/prs/pr-10/tmp/fix-build/meow-gl4es-src`，`--build stuffs/prs/pr-10/tmp/fix-build/build`，`--out stuffs/prs/pr-10/tmp/fix-build/out1`/`out2`；同路径 **2× 干净重建 + `cmp` 逐字节一致**；`DT_NEEDED: libc.so`、无 RPATH/RUNPATH、`1235` 个导出 `gl*`、`.codesign` 在；与 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so`、`stuffs/prs/pr-10/fix/libgl4es.so`、`natives.manifest` 一致；`install_natives.sh --verify` 13/13 通过）
- `delta-content-sha256`（Linux LF + 双空格口径）= `0b9d9c5ff98e53d7aa853d92323a1ed6c5b387e80dc3b1258fb36476ca12c754`
- **实机验证状态（2026-12-24，MatePad Edge，r2）**：1.16.5 Fabric + Sodium + GL4ES 下日志 `build=2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2`、`tex-max-level=1 (es3=1 apple_ext=1 ver=OpenGL ES 3.2 Mesa 25.0.1 (git-daae09003a))`、`mda(QUADS) ...`；加 `MEOW_TEX_MAX_LEVEL=0` 时 `tex-max-level=0 (disabled by MEOW_TEX_MAX_LEVEL=0)`；1.7.10 Forge + OptiFine、1.20.6 GL4ES core（`created OpenGL ES 3.2 context for gl4es core backend (MEOW_GL3=1)`）、1.16 OpenGLv4 自动档（当时日志 `guard: GLv4 compatibility QUADS enabled for 1.16.x`；现日志不带版本）均正常；无 `LIBGL:` / `fallback to original` / `DEVICE LOST` / SIGSEGV。首版 `2026-12-24-...-maxlevel`（Windows 个人路径件，已被 r2 取代）曾在 MatePad Edge（`1.16.5-fabric-0194`，`gl4es3 + glthread=on`，Sodium `0.2.0`）报告：
  - `[meow-gl4es] tex-max-level=1 (es3=1 apple_ext=1 ver=OpenGL ES 3.2 Mesa 25.0.1 (git-daae09003a))`（与仓库 FPE 桥的 ES2 请求并不矛盾：本机 EGL 探针显示 ES2 请求实际返回 `OpenGL ES 3.2`；`has` 由 `GL_VERSION` 回退判 1）
  - `[meow-gl4es] build=2026-12-24-depth24-r2-sodium-ebo2-maxlevel force_radial=1`
  - `mm0`/`mm4` 远景雪地偏粉/偏棕消失（`R-G` 由 +19.7 降到 -1.1 / -1.7，与 `openglv4` 一致；首版测量；r2 用户目视正常且日志无错误；r2 覆盖 `has=0` fallback、其它 mip 合成 caller 与 `MEOW_TEX_MAX_LEVEL=0` 严格性）。
- **本机实测（非设备）**：`tools/gl4es/tests/test_max_level.c` 全部 PASSED；host EGL 探针（同 `/system/lib64/libEGL.so`+`libGLESv3.so`，同一配置属性，`EGL_CONTEXT_CLIENT_VERSION=2`）→ `GL_VERSION=OpenGL ES 3.2 B312`、`GL_APPLE_texture_max_level` 不存在、`glTexParameteri(GL_TEXTURE_MAX_LEVEL,2)` 成功且回读 2、ES3.2 `glGenerateMipmap` 遵守 `MAX_LEVEL`（level 3+ 宽度 0）。
- **历史：首版 `2026-12-24-depth24-r2-sodium-ebo2-maxlevel`（Windows 构建，已被 r2 取代）**：sha256 `69dc4bd54b7a863c5b295fe1b604e06d0837da1be64baee98c70ffe8fd666bbc` / 1,284,184 B；内嵌 `C:/Users/shenjack/.gemini/...` Windows 个人路径、缺 `.codesign`、`delta-content-sha256`=`830852b7…`；已由本 r2 Linux 重建件取代。

## Meowcraft delta：`glGetBooleanv` 桌面能力查询修复（修复 GL4ES + Sodium 0.2.0 雾缺失；2026-12-24；上一版随包件 = `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2`，当前见下节 mcrenderer）

**触发场景**：MC 1.16.5 Fabric + **Sodium 0.2.0** + GL4ES 进世界时，远处水面/岸线没有正常浅蓝雾（看起来偏暗、发紫）；切到 OpenGLv4 正常；临时移除 Sodium 后 GL4ES 也正常（FPE 固定管线雾正常）。

**根因（通用桌面能力查询缺口）**：
- `gl4es` 的 `glGetBooleanv` 直接把 pname 转发给 GLES；而 `GL_FOG`、`GL_ALPHA_TEST`、`GL_LIGHTING` 等是桌面 GL 能力枚举，GLES 不认识这些枚举、**不写回** `params`（LWJGL `glGetBoolean` 用零初始化缓冲，因此读到 false；本次诊断日志 `[fogdiag] get-booleanv GL_FOG -> 0`）。
- Sodium 实际**预编译 `NONE` / `LINEAR` / `EXP2` 三套 chunk 程序**，`ChunkRenderShaderBackend.begin()` 每帧按 `LegacyFogHelper.getFogMode()` 选择；`getFogMode()` 先查 `GL_FOG`，false 时直接返回 `ChunkFogMode.NONE`。于是每帧都选 `NONE` 变体：该变体本来就没有定义 `USE_FOG` / `u_Fog*`（parent 27 只有 5 个非雾 uniform 是正常结果，**不是 define 丢失**）。
- OpenGLv4 走 Mesa 桌面 GL，`glGetBooleanv(GL_FOG)` 正确返回 true → 选 `LINEAR` → 雾正常。

**改法（能力查询统一走 gl4es 状态，不只特判 GL_FOG）**：
- 新增覆盖式 delta `deltas/glcore/src/gl/wrap/gles.c`（基于上游 `src/gl/wrap/gles.c`，上游是手维护文件，delta 仅新增 helper + getter 分支）：
  - `meow_gl_is_emulated_capability(pname)` 列出与 `gl4es_glIsEnabled` 完全一致的 **71 个能力枚举**（`GL_FOG`、`GL_ALPHA_TEST`、`GL_LIGHTING`、`GL_LIGHT0..7`、`GL_CLIP_PLANE0..5`、`GL_TEXTURE_GEN_*`、`GL_COLOR_MATERIAL`、`GL_COLOR_SUM`、client arrays、`GL_TEXTURE_1D/2D/3D/CUBE_MAP`、`GL_MAP1/2_*`、`GL_VERTEX_PROGRAM*` 等）；
  - `gl4es_glGetBooleanv` 对这些 pname 取 `gl4es_glIsEnabled(pname)` 的状态，并**归一化为规范 `GL_TRUE`/`GL_FALSE`（0/1）**；`glIsEnabled` 对 `GL_TEXTURE_2D/3D/CUBE_MAP` 返回原始位掩码（2/4/16）是上游既有行为，getter 不直接透传；其它非能力 pname 仍走 GLES。
- `fog.c` 的 `MEOW_GL4ES_BUILD_TAG` 升为 `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2`；无需新增环境变量。
- 边界：本次只覆盖**能力枚举**；`GL_FRAGMENT_PROGRAM_ARB` / `GL_TEXTURE_RECTANGLE_ARB`（gl4es 已跟踪但 `glIsEnabled` 未覆盖的既有缺口）、非能力桌面布尔状态、以及 `glGetIntegerv`/`glGetFloatv` 查询能力枚举仍未覆盖，见 `已知限制与待解.md` §C24。

**构建 / 产物 / 可复现性**（Linux OHOS SDK 26.0.0.38 / Clang 15.0.4 / LLD 15.0.4；**从工作区根执行**）：
```sh
cd <workspace>
sh Harmomeow-Craft-Launcher/tools/gl4es/build_gl4es_meow.sh \
  --src ref/gl4es --sdk-native "$HOME/.harmonybrew/opt/ohos-sdk/native" \
  --delta Harmomeow-Craft-Launcher/tools/gl4es/deltas/glcore \
  --build "$PWD/stuffs/research/gl4es/fog-diag/build" \
  --out "$PWD/stuffs/research/gl4es/fog-diag/out6"
# 清掉 build 与 meow-gl4es-src 后，同命令再输出到 out7；cmp out6 out7 应逐字节一致
```
- 规范路径 2× 干净重建：`out6` / `out7` 均 `1cbcdd3d…` 且 `cmp` 一致；日志 `build6.log` / `build7.log`；二进制内嵌 31 条源路径均为 `stuffs/research/gl4es/fog-diag/...`。
- tag = `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2`
- sha256 = `1cbcdd3de445bc86ba5448caf007dc09c2380963614c880e74cd7e605e94ea80`，**1,291,968 B**
- `delta-content-sha256`（Linux LF + 双空格口径）= `8d1048d81a3a7cec483d1d1634c2614e6b6d8bd679e5439e376417f650ac660a`
- ELF：`DT_NEEDED: libc.so`、无 RPATH/RUNPATH、`1235` 个导出 `gl*`；与 `libs/meowlwjgls/libs/arm64-v8a/libgl4es.so`、`natives.manifest` 一致，`install_natives.sh --verify` 13/13。
- 上一版 `...-glbool`（`63b44df5…`，旧路径 `stuffs/fog-diag/` 构建，已归档到 `stuffs/research/gl4es/fog-diag/old-path/`）被 `glbool2` 取代（`glbool2` = 归一化修正 + 规范路径重打；同 tag 不复用）；更早 `cb851baf…` 为 `...-maxlevel-r2`。

**审查与验证（2026-12-24，MatePad Edge）**：
- 独立审查：[stuffs/research/gl4es/fog-diag/review.md](../../../stuffs/research/gl4es/fog-diag/review.md)；跟进记录：[resolution.md](../../../stuffs/research/gl4es/fog-diag/resolution.md)。审查确认根因链、71 项清单对齐、`PUSH_IF_COMPILING` 使显示列表/`glBegin` 路径无新 flush/error；Major-1（`GLboolean` 未归一化）与 Major-2（旧路径构建/账本）已修。
- **上一版 `glbool` 实机**：1.16.5 Fabric + Sodium 0.2.0 + GL4ES + glthread on，日志 `build=...glbool`，用户截图确认雾恢复（与 OpenGLv4 对照，归档 `screenshots/`）；无 `LIBGL:` / `fallback to original` / `DEVICE LOST`；无致命 SIGSEGV/崩溃（日志中 138 次已处理 `signo(11)` 与修复前一致），正常 `Stopping!`。无 Sodium + GL4ES 对照正常；OpenGLv4 对照正常。
- **`glbool2` 宿主 EGL 复核**：`GL_FOG isEnabled=1/getBooleanv=1`；`GL_TEXTURE_2D/3D/CUBE_MAP` 的 `getBooleanv=1`（`isEnabled` 仍为上游位掩码 2/4/16）；显示列表编译/回放、`glBegin`、错误上报、非能力 pname 均无回归（`review-tmp/new2-hosttest.txt`）。
- **`glbool2` 实机回归（2026-12-24 用户，MatePad Edge）**：1.16.5 Fabric + Sodium 0.2.0 + GL4ES（`build=...glbool2`）、1.7.10 Forge + OptiFine + GL4ES（`build=...glbool2`）、1.20.6 Fabric + GL4ES core（`created OpenGL ES 3.2 context for gl4es core backend`）均正常进世界/退出；无 `LIBGL:` / `fallback to original` / `DEVICE LOST` / 致命崩溃，正常 `Stopping!`；日志 `This PC-1798056517/6618/6748-hilog.txt`。
- 诊断取证：`stuffs/research/gl4es/fog-diag/`（fogdiag/2/3 与 `out6/out7` 重建产物、截图、审查与宿主探针）；诊断代码仅临时进入工作区，未进入本随包件。

### 后续小改：FPE `GL_RENDERER` 品牌化（tag `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2-mcrenderer`；2026-12-24）

- **只改字符串**：新增覆盖式 delta `deltas/glcore/src/gl/getter.c`（相对上游仅 1 行），把 FPE 的
  `GL_RENDERER` 从 `GL4ES using <真实 GLES renderer>` 改为 `Meowcraft GL4ES using <真实 GLES renderer>`；
  **`GL_VERSION` 仍为 `2.1 gl4es wrapper 1.1.7`**，`GL_MAJOR_VERSION/GL_MINOR_VERSION` 不变，
  `renderer_string[128]` 缓冲区不变（`snprintf(..., 127, ...)` 有界，本机当前约 68 字节，不会截断）；
  core 后端（`meowcore`）的 `GL_VERSION`/`GL_RENDERER` 不受影响。
- `fog.c` 的 `MEOW_GL4ES_BUILD_TAG` 更新为 `...-glbool2-mcrenderer`；规范路径 2× 干净重建 `out8`/`out9`
  `cmp` 一致（`build8.log` / `build9.log`）；host EGL 探针（`review-tmp/new3-hosttest.txt`）确认
  `GL_VERSION=2.1 gl4es wrapper 1.1.7` 未变、`GL_RENDERER=Meowcraft GL4ES using Maleoon 916`，
  `GL_FOG`/纹理能力/显示列表/`glBegin`/错误路径结果与 `glbool2` 一致。
- tag = `2026-12-24-depth24-r2-sodium-ebo2-maxlevel-r2-glbool2-mcrenderer`
- sha256 = `46a921f50fb01078f74237c1b8c1437b0ca4b0c7bf104573ccf4af97ee0824c1`，**1,291,968 B**
- `delta-content-sha256` = `afc8368d501d9ea696e7ba4f6b1b19c723043bd108f0553470f15c9179ee7d80`
- 随包 `libgl4es.so`、`natives.manifest` 已同步，`install_natives.sh --verify` 13/13；已安装设备。
- 上一版 `glbool2` = `1cbcdd3d…`（1,291,968 B，tag `...-glbool2`）。
- **设备 F3 确认（2026-12-24 用户）**：1.16.5 / 1.7.10 + GL4ES 实机 `GL_RENDERER` 显示 `Meowcraft GL4ES using zink Vulkan 1.2 (Maleoon 916 ...)`，`GL_VERSION` 仍为 `2.1 gl4es wrapper 1.1.7`；正常。
