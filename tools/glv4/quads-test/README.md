# GLv4 四边形兼容绘制回归

在已配置 Clang 和 C 运行库的 x64 主机上，从仓库根目录执行：

```powershell
pwsh -NoProfile -File tools/glv4/quads-test/run.ps1
```

测试直接包含生产头文件，模拟真实 GL 入口；不依赖设备、图形库或应用构建。四种平台宏组合应依次输出三次 `target-off PASS` 和一次 `target-on PASS`。正向组还会检查布尔开关 `MEOW_GL_QUADS`、渲染器/profile 门（旧版本值如 `1.16.5` 一律视为关闭，只认 `1`/`0`）、未写回的状态、当前 VAO 的 EBO 切换、双面填充、两种激发顶点、极限计数、索引内容及每次调用恰好提交一次。

Sodium 的 `glMultiDrawArrays`（Oneshot）与 `glMultiDrawArraysIndirect`（Multidraw）路径同在正向组内：覆盖首次 MDI、换上下文后先 bind/upload 再 MDI、`MEOW_QUADS_CURRENT_CTX` 返回 NULL 时仍转换（临时 EBO/命令缓冲，绘制后删除）、`glBufferDataARB`/`glBufferSubDataARB` 更新影子，以及 `glClearBuffer*`/`glClearNamedBuffer*`/`glCopyNamedBufferSubData`/`glInvalidateBuffer*`、`glFlushMapped*`/`glUnmap*`（含 `glUnmapBufferARB`/`glUnmapNamedBufferEXT`/`glFlushMappedNamedBufferRangeEXT`）、`glBufferStorageEXT`/`glNamedBuffer*EXT`、`glMap*EXT`、`glBindBufferBase/Range`（SSBO/XFB/AC 失效；只读 UBO 不失效）等写入口的失效回退。

宿主模拟不证明目标编译器宏、设备画面或性能。正式包另需确认 ARM64 OHOS 启动日志 `guard: GLv4 compatibility QUADS enabled`、`multiDrawArraysIndirect(QUADS) … ok=1`，并检查标题、世界遮挡与 Sodium Oneshot/Multidraw 场景；若日志出现 `multiDrawArraysIndirect(QUADS) fallback to original (<reason>)`，表示该次 MDI 回退到了原始 `GL_QUADS` 调用（已知边界：首次上传前无影子；经未跟踪 target（UBO/PBO/EBO 等）或服务端写（TF/SSBO/atomic/PBO 回读等）写入、以及可写绑定先于影子形成时，影子可能 stale；映射/清空/拷贝/绑 SSBO·TF·AC 等已跟踪入口会失效并回退），需记录原因。用户可在额外渲染环境变量中设 `MEOW_GL_QUADS=0` 后重启游戏关闭。

版本范围由 ArkTS `RendererPolicy.isLegacyGlv4CompatVersion` 唯一决定（当前 1.15.x / 1.16.x）；启动器只注入布尔 `MEOW_GL_QUADS=1`，native guard 不解析 MC 版本号。1.14 及更早使用 `ModelRenderer` display list，模型 quad 在 guard 之外，不在本转换覆盖范围；1.15.x 与 1.16.5 同代（`ModelPart`/`RenderType`/`BufferUploader`，无 display list）。1.15.x 首轮实测（当时 auto 为 `none`）图集/动画贴图上传会踩 Mesa staging，故 `guardNeedsSync(1.15)=true`；guard 的 `flush` 对 quads 版本采用“draw 后首次上传前 flush”的智能预刷，避免每张精灵一次 `glFlush` 的 ~10 FPS；1.16.x 仍免同步。`MEOW_GL_QUADS` 只认 `1`/`0`，旧版本值会打 WARN 并按关闭处理。
