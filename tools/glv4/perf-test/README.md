# GLv4 `meowglperf` 清屏状态机宿主回归

本目录是 [meowglperf.h](../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglperf.h) 的宿主-only C11 回归测试。测试直接包含生产头文件，用 fake GL 入口、fake `OH_LOG_Print`、fake draw-buffer/attachment 模型模拟清屏、延迟清屏、FBO0 失效、generic/named 附件改绑、context switch 与 display-list 停用路径；不依赖设备、OpenGL/EGL 或 OHOS 头文件。

## 运行

在仓库根目录执行：

```sh
sh tools/glv4/perf-test/run.sh
sh tools/glv4/perf-test/run.sh --sanitize
```

需要 `clang`（可用 `CC` 覆盖）和宿主 C 运行库。

- 无参数：先用 `-std=c11 -Wall -Wextra -Werror -O2` 构建并跑全部场景，再用 `-O1 -g -fsanitize=undefined -fno-sanitize-recover=all` 重跑（UBSan 运行时不可用时仅提示并保留 `-O2` 结果）。
- `--sanitize`：用 `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer` 构建并跑全部场景。

退出码非 0 即失败。

## 覆盖内容

1. **`perf_init` 默认与组合语义**：`MEOW_SKIP_REDUNDANT_CLEAR` 默认 0（即使 `MEOW_GL_QUADS=1`）；`MEOW_DEFER_CLEAR=1` 缺少 skip 时关闭并告警；`perf_init(0)` 强制关闭 skip/defer/fbo0 并告警；`MEOW_DEFER_CLEAR` 默认随 skip；`MEOW_FBO0_INVALIDATE` 默认 0、显式 `=1` 可独立启用、显式 `=0` 可关闭。
2. **延迟清屏兑现前提与恢复**：`GL_SCISSOR_TEST`、基础 `glColorMask` 部分开启、`GL_RASTERIZER_DISCARD` 及组合场景下，校验 `glClearBufferfv` 调用瞬间 scissor/discard 关闭、mask 全开、目标为记录的 draw-buffer slot，并在清屏后恢复原状态；当前 FBO 不同时还会切回原 FBO 再恢复。
3. **带 `GL_NONE` 空洞的 draw buffer 映射**：`glDrawBuffers(2, {GL_NONE, GL_COLOR_ATTACHMENT0})` 下延迟清屏记录 slot 1；materialize 与全局 flush 两条路径都在 slot 1 清屏。fake 模型按实际映射判定是否命中 `ATT0`，slot 0 命中 `GL_NONE` 不会清到纹理。
4. **`glColorMaski` / `glBindImageTexture` 永久停用**：先兑现 pending，随后当前 context 不再 skip/defer；恢复 `glColorMask(1,1,1,1)` 与 scissor 关闭后仍立即清屏；连续同色清屏也立即执行。
5. **sticky 标志跨首次 sync 与 context 切换**：在首次 bind/clear 之前设置 `glColorMaski` / `glBindImageTexture`，断言首次 `perf_sync_context` 后标志仍为 1、后续清屏不 skip/defer；再切换 `MEOW_QUADS_CURRENT_CTX` 验证跨 context 仍保持。
6. **附件改绑（review2 P2-1）**：`glFramebufferRenderbuffer`、`glFramebufferTextureLayer`、`glFramebufferTexture2D(GL_READ_FRAMEBUFFER, …)`（含与 draw FBO 相同/不同两种情况）都先兑现旧 pending；旧纹理解除前被清，新 renderbuffer/layer/纹理不会被迟到补清，目标 FBO 标记 `unsafe` 后应用 clear 立即执行。layer 入口同时更新 `color_tex` 并在后续 draw 标脏。
7. **FBO0 `fbo_drawn` 与统计（review2 P2-4）**：颜色 `glClearBufferfv`、颜色 `glBlitFramebuffer` 之后下一次全屏 quad 不再触发 `GL_COLOR` 失效；`fbo0_inv_hits` 递增；`MEOW_SKIP_CLEAR_STATS=1` 下到 120 帧时打印 `fbo0_inv (…): hits=1`。
8. **`glPopAttrib` 保守状态（review2 P2-5）**：`perf_note_pop_attrib` 兑现 pending 并设置 depth/stencil/discard=1、`vp_known=0`、`fbo_drawn=1`、`draw_fbo/read_fbo=0`、`draw_buf_n=0`、全部已跟踪 FBO `unsafe=1`；随后 FBO0 全屏 draw 不失效，应用 clear 立即执行。
9. **`dirty_all` / 未知 FBO 先 flush（review2 P2-6）**：越界 texture id 上传触发 `perf_dirty_all_tex`，以及向未跟踪 FBO 绘制的 `perf_dirty_fbo_targets` 路径，都在标脏前兑现全部 pending（FBO 切换与恢复顺序也校验）。
10. **采样器数组 / unit≥32（review2 P2-7）**：program 的 `sampler2D` 数组（size>1）或绑定在 unit 40 的 sampler，触发保守 `perf_flush_all_pending`，清掉不属于当前 draw FBO 的 pending 纹理；场景提前把 32 个纹理单元标为已知空绑定，避免“未知单元”兜底掩盖缺陷。
11. **display list（review2 P2-3）**：`perf_note_display_list` 先兑现 pending，只打一次 WARN，并将 skip/defer/fbo0/tbdr/profile 全部清零；重复调用不再有 GL 副作用/告警，后续 clear 立即执行，新的 `perf_wrap` 不再包装。
12. **非颜色附件不改 `unsafe`、不 flush pending（review3 P2-1）**：在已有 2D 颜色附件与 pending 颜色的 FBO 上，依次挂 depth/stencil renderbuffer、depth layer、depth texture2D、generic texture、READ target depth RB、named depth RB、named stencil layer；每次都断言 FBO 仍 `unsafe=0`、pending 仍在、纹理未被清。之后验证 pending 仍可 flush、同色 clear 仍可 skip、异色 clear 仍可 defer。
13. **generic 附件（review3 P2-3）**：`glFramebufferTexture` 颜色附件——纹理经 `glBindTexture(GL_TEXTURE_2D, …)` 记录为 2D 且 level 0 时 `color_tex` 跟踪、`unsafe=0`、skip 生效；绑定到 `GL_TEXTURE_3D` 或从未绑定则 `color_tex` 仍跟踪、`unsafe=1`、clear 不延迟且后续 draw 把该纹理标脏。generic detach（texture 0）先 flush 旧 pending，清空 `color_tex` 并置 `unsafe=1`，再次 detach 保持 `unsafe`，后续 clear 立即执行。
14. **named-FBO 附件变体（task item 4）**：`glNamedFramebufferTexture` 的 2D 安全 / 3D unsafe 跟踪、`glNamedFramebufferTextureLayer`（旧 pending 先清、`color_tex` 跟踪、`unsafe=1`、draw 标脏、后续 clear 立即）、`glNamedFramebufferRenderbuffer` 颜色附件（flush pending、`unsafe=1`、新 RB 不被自动误清）；非颜色 named depth RB/stencil layer 归入第 12 项验证“不改 unsafe、不 flush”。
15. **context switch + 已同步 hooks（review3 P2-4）**：在旧 context 挂 pending 后切换 `MEOW_QUADS_CURRENT_CTX`，分别以 `glReadPixels`、`glDeleteTextures`、`glDrawBuffers`、`glDeleteFramebuffers`、`glClearBufferfv`、`glBlitFramebuffer` 作为切换后首个调用，断言旧 pending 被丢弃、`clr_flushed==0`、fake GL 仅看到该 hook 自身调用（无 bind/clear 等旧 context 调用）。另以 `perf_note_tex_upload`（guard 的 TexImage/TexSubImage 路径）验证 context 切换后不误兑现旧 pending。
16. **辅助边界**：纹理上传 / `glPopAttrib` 前兑现 pending；原有 init 组合与 `glColorMaski`/`glBindImageTexture`、`GL_NONE` slot 1 等回归保留。

fake GL 记录每次 mutating 调用及调用时状态，并维护 texture target、每 FBO 的 draw-buffer 映射与 attachment kind（2D texture / renderbuffer / layer）；断言同时覆盖调用序列、调用瞬间的 scissor/discard/mask/FBO/attachment 状态、最终恢复状态，以及 fake 纹理是否真正被清。

## 当前结果

`sh tools/glv4/perf-test/run.sh`：8 个 init 组合 + 36 个运行期场景，每个构建 **2271 checks**；`-O2` 与 UBSan 两个构建共 **4542 checks**（88 个进程运行）。

`sh tools/glv4/perf-test/run.sh --sanitize`：同一批 8 + 36 场景，ASan+UBSan 构建 **2271 checks**（44 个进程运行）。全部 PASS，无 sanitizer 报告。

测试敏感性：本轮在 `/tmp` 中还原 12 类 review3 修复（去除非颜色附件过滤、named RB 颜色过滤、generic 附件忽略纹理 target、`glBindTexture` 不记录 target、generic detach 不置 unsafe、named layer 当安全 2D、非颜色 layer 不记录 `color_tex`、named layer 不跟踪、readPixels/drawBuffers/deleteTextures/upload 去掉 sync），对应场景均被拒绝；上一轮 9 类 review2 突变验证见 [`fix-perf-test2.md`](../../../../stuffs/prs/pr-12/fix-perf-test2.md)。

## 边界

- 只验证头文件状态机与 fake GL 调用顺序，不替代真机/真实驱动上的清屏、TBDR 失效、性能与画面验证。
- 不覆盖评审 findings 中其余项：完整多 context/多线程状态迁移（仅覆盖 sticky 标志及部分 hook 的 context switch）、imageLoad/imageStore 与 compute 依赖、`glCopyTex*` 源 FBO pending、DSA/压缩上传、`glInvalidate*`、sRGB/dither/conditional render、TBDR mode 2、非 `glDrawArrays` 的 FBO0 失效序列等。
- FBO0 运行期测试只验证全屏无混合 4 顶点 quad 与 clearBuffer/blit 的开关行为；viewport 是否覆盖整帧、shader discard、`glDrawElements`/MDI 等组合未覆盖。
- `perf_note_pop_attrib` 的 `unsafe` 标记对当前已跟踪的 FBO 生效；pop 之后首次出现的全新 FBO ID 会在 `perf_get_fbo_track` 中重新初始化（`memset`）为未标记状态。本回归只断言已跟踪 FBO 的保守行为。
- 非 named layer 的 `unsafe` 还会由 `perf_note_attachment_change`（draw_handled=0）置位；把 layer attach kind 仅改为 explicit-2D 的突变不会单独使非 named FBO 变安全（named layer 路径与 `color_tex` 记录突变会被拒绝）。
- 仅覆盖 `glNamedFramebufferTexture` / `glNamedFramebufferRenderbuffer` / `glNamedFramebufferTextureLayer` 的附件语义；named draw-buffer 变体、DSA draw buffer 变体等未新增场景。
- 每个进程只验证一个 `perf_init` 组合；`run.sh` 用独立进程覆盖环境变量矩阵，不测试非法环境变量值或 `MEOW_TBDR_INVALIDATE`/`MEOW_GL_PROFILE` 全组合。
