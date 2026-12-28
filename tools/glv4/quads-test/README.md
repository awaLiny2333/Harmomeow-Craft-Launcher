# GLv4 四边形兼容绘制回归与 1.16.x 实机对照

> 本文合并了原 `tools/glv4/QUADS_1_16.zh.md`：上半部分是宿主回归测试与当前实现边界，
> 下半部分是 1.15.x / 1.16.x 的实机对照证据与启停方式。

## 宿主回归测试

在已配置 Clang（或可用 `CC` 覆盖）和 C 运行库的宿主上，从仓库根目录执行：

```sh
sh tools/glv4/quads-test/run.sh
```

Windows / PowerShell：

```powershell
pwsh -NoProfile -File tools/glv4/quads-test/run.ps1
```

测试直接包含生产头文件，模拟真实 GL 入口；不依赖设备、图形库或应用构建。四种平台宏组合应依次输出三次 `target-off PASS` 和一次 `target-on PASS`；另有一组 `ohos-arm64` + `-DMEOW_PERF_HOOKS` 桩构建输出 `QUADS target-on perf PASS`。正向组还会检查布尔开关 `MEOW_GL_QUADS`、渲染器/profile 门（旧版本值如 `1.16.5` 一律视为关闭，只认 `1`/`0`）、未写回的状态、当前 VAO 的 EBO 切换、双面填充、两种激发顶点、极限计数、索引内容及每次调用恰好提交一次。`MEOW_GL_QUADS_PROG` 的默认关闭、仅 `1` 开启而 `0`/空/未设/非法值关闭（非空非法值恰好打一条 WARN）、初始化复位旧值，以及默认 `prog!=0` 单绘制回退也在此组内验证。

Sodium 的 `glMultiDrawArrays`（Oneshot）与 `glMultiDrawArraysIndirect`（Multidraw）路径同在正向组内：覆盖首次 MDI、换上下文后先 bind/upload 再 MDI、`MEOW_QUADS_CURRENT_CTX` 返回 NULL 时仍转换（临时 EBO/命令缓冲，绘制后删除）、`glBufferDataARB`/`glBufferSubDataARB` 更新影子，以及 `glClearBuffer*`/`glClearNamedBuffer*`/`glCopyNamedBufferSubData`/`glInvalidateBuffer*`、`glFlushMapped*`/`glUnmap*`（含 `glUnmapBufferARB`/`glUnmapNamedBufferEXT`/`glFlushMappedNamedBufferRangeEXT`）、`glBufferStorageEXT`/`glNamedBuffer*EXT`、`glMap*EXT`、`glBindBufferBase/Range`（SSBO/XFB/AC 失效；只读 UBO 不失效）等写入口的失效回退。

缓存状态机与显示列表/立即模式回归同在正向组内：`glDeleteVertexArrays` 必须清空整张 VAO→EBO 缓存（`n=0`/`arrays=NULL` 空操作不得改动；删除后未镜像的 EBO 变更与重绑同名 VAO 必须重查而非命中陈旧 0）；删除 buffer 只失效引用它的非当前 VAO 缓存条目，不得把条目改写成 0；跨 context 或尚无 context 的状态钩子只置脏、不得镜像/清脏位；`glEndList`（`GL_COMPILE` 及非 `GL_COMPILE`）后全量重查并清空 VAO 与 MDI 缓存；`glBegin` 入口即登记 draw-dirty，`glBegin`/`glEnd` 不置状态脏位。
按 OpenGL 4.5 Compatibility §21.4.1，`glBindBuffer`/`glBindVertexArray` 等绑定命令即使在 `GL_COMPILE` 期也立即执行，测试因此不按编译状态延迟/跳过其镜像，并断言编译期内绑定立即生效；只有 `glUseProgram`、`glEnable/Disable` 等会被编译进显示列表的状态命令在测试模型中按“只记录不执行”（`recordOnly`）处理，并在 `glEndList` 后断言全量重查。显示列表路径的 opt-in perf 集成另由 `-DMEOW_PERF_HOOKS` 桩构建覆盖：`quads_draw` 先调 `perf_before_fullscreen_draw` 再登记 `perf_note_draw_to_fbo`；`glBegin` 在真实调用前触发 perf，`glEnd`/`glCallList` 在 Begin 内以及 `quads_in_begin`/`quads_compiling_list` 期间不触发；非零 `glNewList`（`GL_COMPILE` 与 `GL_COMPILE_AND_EXECUTE`）在真实调用前触发 `perf_note_display_list`，`list==0` 不触发。

宿主模拟不证明目标编译器宏、设备画面或性能。正式包另需确认 ARM64 OHOS 启动日志 `guard: GLv4 compatibility QUADS enabled`、`multiDrawArraysIndirect(QUADS) … ok=1`，并检查标题、世界遮挡与 Sodium Oneshot/Multidraw 场景；若日志出现 `multiDrawArraysIndirect(QUADS) fallback to original (<reason>)`，表示该次 MDI 回退到了原始 `GL_QUADS` 调用（已知边界：首次上传前无影子；经未跟踪 target（UBO/PBO/EBO 等）或服务端写（TF/SSBO/atomic/PBO 回读等）写入、以及可写绑定先于影子形成时，影子可能 stale；映射/清空/拷贝/绑 SSBO·TF·AC 等已跟踪入口会失效并回退），需记录原因。用户可在额外渲染环境变量中设 `MEOW_GL_QUADS=0` 后重启游戏关闭。

版本范围由 ArkTS `RendererPolicy.isLegacyGlv4CompatVersion` 唯一决定（当前 1.15.x / 1.16.x）；启动器只注入布尔 `MEOW_GL_QUADS=1`，native guard 不解析 MC 版本号。1.14 及更早使用 `ModelRenderer` display list，模型 quad 在 guard 之外，不在本转换覆盖范围；1.15.x 与 1.16.5 同代（`ModelPart`/`RenderType`/`BufferUploader`，无 display list）。1.15.x 首轮实测（当时 auto 为 `none`）图集/动画贴图上传会踩 Mesa staging，故 `guardNeedsSync(1.15)=true`；guard 的 `flush` 对 quads 版本采用“draw 后首次上传前 flush”的智能预刷，避免每张精灵一次 `glFlush` 的 ~10 FPS；1.16.x 仍免同步。`MEOW_GL_QUADS` 只认 `1`/`0`，旧版本值会打 WARN 并按关闭处理。

## 1.15.x / 1.16.x 实机对照（实测样本 1.16.5）

在本次实机对照中，把符合条件的 `GL_QUADS` 改用索引三角形提交后，主菜单副标题恢复正常，
世界中的水面和云层不再穿透前景地形。同一视角下，稳态帧率从 1.97 提升到 10.31 FPS。

本对照只实测 1.16.5；1.15.x 与 1.16.x 使用同一套 GLv4 兼容/guard 路径
（1.15 + Fabric 已实测 76 FPS；1.15.1/1.15.2 未单独验证）。
1.14 及更早的 `ModelRenderer` display list 模型在 guard 之外，不在覆盖范围。

1.15 的实机补充（2026-12-24）：首轮实测（当时自动仍为 `none`）方块/动物图集贴图大面积错乱，
`MEOW_GUARD_SYNC=flush` 画面正常但每上传一次 flush 只有 ~10 FPS ⇒ 1.15 改走同步；guard 对 quads
版本把 `flush` 实现为“draw 后首次上传前 flush 一次”的智能预刷（连续上传不重复 flush）。
智能预刷实机：1.15 + Fabric 默认配置 **76 FPS**，方块/草/动物贴图正常。1.16.x 仍免同步
（实测环境带 Sodium/其它 mod；裸 vanilla 1.16.x 待单独验证）。

### 实验条件

- Minecraft 1.16.5 Fabric，保留原有 143 个模组；LWJGL 3.4.3。
- 桌面 GLv4，OpenGL 4.2 Compatibility，Mesa 25.0.1 Zink，Maleoon 916B。不是 GL4ES。
- 同一进程每 12 秒切换一次。A 组执行原始 `glDrawArrays(GL_QUADS, …)`；
  B 组把符合条件的调用改成 `glDrawRangeElementsBaseVertex(GL_TRIANGLES, …)`。
  两组执行相同的 GL 状态查询，保持线程设置和纹理上传后的同步策略不变。

### 画面证据

先单独检查标题：`JAVA EDITION` 是独立纹理，不是字体。连续三次观测都显示，
主标两次绘制后，游戏请求从 256×256 主图切到副标，绘制前查询的 GL 绑定名与请求一致，
第 0 级尺寸也是正确的 128×16。但画面仍像用副标的 UV 采到了主图，并非正常阴影。

按副标 UV 从同一截图的大标题预测错图，A 组亮度相关系数为 0.991，B 组为 0.014。
另经目视确认，B 组恢复了清晰、居中、单行的 `JAVA EDITION`。世界场景独立对照也确认
遮挡恢复。两处现象都随提交路径改变，但实验不能证明它们在驱动内部有同一个具体根因。

### 世界稳态样本

固定原视角，游戏画面 3120×1843，视距 13 个区块。连续两轮 A/B，测量期间不截图。
每组只取 6 个完整的 EGL 统计窗，排除切换尾段；帧率按总帧数除以总时间计算，耗时按帧数加权。

| 指标 | A：原始四边形 | B：索引三角形 |
| --- | ---: | ---: |
| 总帧数 / 总时间 | 38 / 19.293 s | 188 / 18.233 s |
| 帧率 | 1.97 FPS | 10.31 FPS |
| 每帧渲染阶段耗时 | 471.54 ms | 95.03 ms |
| 每帧交换缓冲耗时 | 36.22 ms | 1.96 ms |
| 每帧渲染线程 CPU 时间 | 78.26 ms | 33.57 ms |

用未舍入的帧率计算，B 约为 A 的 **5.23 倍**。这是本机、该场景的对照，不是正式版帧率承诺。
绘制调用另按包含尾段的窗口统计：A 转换 0 / 67,739 次，B 转换 355,608 / 355,608 次。
两种统计窗口不同，不能用这些调用数除以上表帧数。

## 启用、回退与复核

- 启动器对 legacy GLv4 兼容版本（当前 1.15.x / 1.16.x）设置布尔开关 `MEOW_GL_QUADS=1`；
  版本范围只由 `RendererPolicy.isLegacyGlv4CompatVersion` 决定，原生 guard 不再解析版本号。
  原生端仅在 ARM64 OHOS 启用，启动时记录一次 `guard: GLv4 compatibility QUADS enabled`。
  在额外渲染环境变量中设置 `MEOW_GL_QUADS=0` 并重启游戏，即可关闭；移除覆盖后恢复默认。
  旧版本值（`1.16`、`1.16.5` 等）已不再识别（guard 会打一次 WARN 并按关闭处理），统一用 `1`/`0`。
  ⚠️ 1.15 上 `MEOW_GL_QUADS=0` 同时关闭 QUADS 转换并退回每上传一次 flush（~10 FPS，且 raw QUADS 错绘会回来），不是调优选项。
- [转换实现](../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglquads.h)按激发顶点约定选择对角线，
  保留原 `first` 作为基顶点。单次 `glDrawArrays(GL_QUADS)` 默认仍只处理符合条件的固定管线填充绘制
  （`CURRENT_PROGRAM == 0`）；着色器程序绘制需要显式 `MEOW_GL_QUADS_PROG=1`，因为它会改变
  `gl_VertexID`/`gl_BaseVertex`/顶点调用次数等可观察语义，不能作为无条件等价转换。该开关只认 `1`/`0`
  （默认 `0`；未设/空/其它非空值按 `0` 处理，非空非法值启动时打 WARN）。提交前确认当前 VAO
  未绑定索引缓冲；状态不符、索引范围不安全或单次超过 262,144 个顶点时，沿用原调用。
- 同一转换头也承接 Sodium 0.2.0 的 `glMultiDrawArrays`（Oneshot）与 `glMultiDrawArraysIndirect`
  （Multidraw，支持着色器，经 `glMultiDrawElementsIndirect` 派发）；这条既有多绘制/MDI 路径不受
  `MEOW_GL_QUADS_PROG` 控制（Sodium 依赖它）。MDI 依赖上传影子：无影子（如尚未上传、经 map/未跟踪入口写入）
  或状态不满足时回退原始调用，并打一行 `multiDrawArraysIndirect(QUADS) fallback to original (<reason>)`。
- 在仓库根目录运行 `sh tools/glv4/quads-test/run.sh`（Windows 用 `pwsh -NoProfile -File tools/glv4/quads-test/run.ps1`）做[本地桩测试](#宿主回归测试)。
  实机复核需分别检查标题字样、世界遮挡以及同视角的稳定帧率；桩测试不验证 GPU 输出。
