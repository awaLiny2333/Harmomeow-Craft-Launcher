# GLv4 `meowglperf` 清屏状态机宿主回归

本目录是 [meowglperf.h](../../../libs/meowcraftlib/src/main/cpp/meowcraftbridge/meowglperf.h) 的宿主-only C11 回归测试。测试直接包含生产头文件，用 fake GL 入口、fake `OH_LOG_Print`、fake draw-buffer/attachment 模型模拟清屏、延迟清屏、FBO0 失效、generic/named 附件改绑、texture/RB 删除、context switch 与 display-list 停用路径；不依赖设备、OpenGL/EGL 或 OHOS 头文件。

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

1. **`perf_init` 默认、opt-out 与组合语义**：默认开启 skip/defer 需要 `quads_ok=1` 与 `MEOW_GL_PERF_DEFAULT=1` **同时成立**（启动器仅在活跃 Iris 光影包时注入）；环境变量未设置或 `MEOW_GL_PERF_DEFAULT=0` 时全关且静默；`MEOW_GL_PERF_DEFAULT=1` 但 `quads_ok=0` 仍全关；`MEOW_GL_PERF_DEFAULT=1` + `MEOW_SKIP_REDUNDANT_CLEAR=0` 关闭 skip/defer；显式 `MEOW_SKIP_REDUNDANT_CLEAR=1` 即使没有 `MEOW_GL_PERF_DEFAULT`（或 `=0`）仍可 opt-in；显式 `MEOW_DEFER_CLEAR=0` 保留 skip；`MEOW_DEFER_CLEAR=1` 缺少 skip 时关闭并告警；非法 `MEOW_GL_PERF_DEFAULT` 值告警并保持默认关闭，但显式 `MEOW_SKIP_REDUNDANT_CLEAR=1` 仍生效；`quads_ok=0` 下显式 skip/defer/fbo0 opt-in 被强制关闭并告警；`MEOW_FBO0_INVALIDATE` 仍默认 0、可独立于 skip 启用或显式关闭；同时断言 `perf_active()` 与最终标志一致。
2. **延迟清屏兑现前提与恢复**：`GL_SCISSOR_TEST`、基础 `glColorMask` 部分开启、`GL_RASTERIZER_DISCARD` 及组合场景下，校验 `glClearBufferfv` 调用瞬间 scissor/discard 关闭、mask 全开、目标为记录的 draw-buffer slot，并在清屏后恢复原状态；当前 FBO 不同时还会切回原 FBO 再恢复。
3. **带 `GL_NONE` 空洞的 draw buffer 映射**：`glDrawBuffers(2, {GL_NONE, GL_COLOR_ATTACHMENT0})` 下延迟清屏记录 slot 1；materialize 与全局 flush 两条路径都在 slot 1 清屏。fake 模型按实际映射判定是否命中 `ATT0`，slot 0 命中 `GL_NONE` 不会清到纹理。
4. **`glColorMaski` / `glBindImageTexture` 永久停用**：先兑现 pending，随后当前 context 不再 skip/defer；恢复 `glColorMask(1,1,1,1)` 与 scissor 关闭后仍立即清屏；连续同色清屏也立即执行。
5. **sticky 标志跨首次 sync 与 context 切换**：在首次 bind/clear 之前设置 `glColorMaski` / `glBindImageTexture`，断言首次 `perf_sync_context` 后标志仍为 1、后续清屏不 skip/defer；再切换 `MEOW_QUADS_CURRENT_CTX` 验证标志仍保持（此时全局优化也会按 context-switch 语义永久停用）。
6. **附件改绑（review2 P2-1）**：`glFramebufferRenderbuffer`、`glFramebufferTextureLayer`、`glFramebufferTexture2D(GL_READ_FRAMEBUFFER, …)`（含与 draw FBO 相同/不同两种情况）都先兑现旧 pending；旧纹理解除前被清，新 renderbuffer/layer/纹理不会被迟到补清，目标 FBO 标记 `unsafe` 后应用 clear 立即执行。layer 入口同时更新 `color_tex` 并在后续 draw 标脏。
7. **FBO0 `fbo_drawn` 与统计（review2 P2-4）**：颜色 `glClearBufferfv`、颜色 `glBlitFramebuffer` 之后下一次全屏 quad 不再触发 `GL_COLOR` 失效；`fbo0_inv_hits` 递增；`MEOW_SKIP_CLEAR_STATS=1` 下到 120 帧时打印 `fbo0_inv (…): hits=1`。
8. **`glPopAttrib` 保守状态（review2 P2-5）**：`perf_note_pop_attrib` 兑现 pending 并设置 depth/stencil/discard=1、`vp_known=0`、`fbo_drawn=1`、`draw_fbo/read_fbo=0`、`draw_buf_n=0`、全部已跟踪 FBO `unsafe=1`；随后 FBO0 全屏 draw 不失效，应用 clear 立即执行。
9. **`dirty_all` / 未知 FBO 先 flush（review2 P2-6）**：越界 texture id 上传触发 `perf_dirty_all_tex`，以及向未跟踪 FBO 绘制的 `perf_dirty_fbo_targets` 路径，都在标脏前兑现全部 pending（FBO 切换与恢复顺序也校验）。
10. **采样器数组 / unit≥32（review2 P2-7）**：program 的 `sampler2D` 数组（size>1）或绑定在 unit 40 的 sampler，触发保守 `perf_flush_all_pending`，清掉不属于当前 draw FBO 的 pending 纹理；场景提前把 32 个纹理单元标为已知空绑定，避免“未知单元”兜底掩盖缺陷。
11. **display list（review2 P2-3）**：`perf_note_display_list` 先兑现 pending，只打一次 WARN，并将 skip/defer/fbo0/tbdr/profile 全部清零；重复调用不再有 GL 副作用/告警，后续 clear 立即执行，新的 `perf_wrap` 不再包装。
12. **非颜色附件与删除加固语义（review3 P2-1 / review5 P2-1 及后续变更）**：
    - **不同 FBO 保持 pending 且不改 `unsafe`**：在 FBO 10 挂 2D 颜色附件与 pending 后，把 draw/read target 切到 FBO 20/30 并依次挂 depth/stencil renderbuffer、layer、texture2D、generic texture，以及 named RB/tex/layer（含未跟踪 FBO）；交叉验证 READ target 指向其它 FBO 时不冲刷 DRAW FBO 的 pending、DRAW target 指向其它 FBO 时不冲刷 READ FBO 的 pending。每次都断言 FBO 10 仍 `unsafe=0`、pending 仍在、纹理未被清。注意三个 named 非颜色入口即使无 pending 也会无条件 `perf_sync_context`（正常同 context 下无 GL 副作用；context 切换检测见第 15 项）。最后在 FBO 10 上验证 pending 仍可 flush、同色 clear 仍可 skip、异色 clear 仍可 defer。
    - **同一 FBO 先冲刷再改附件**：对挂有 pending 的 FBO 执行 depth/stencil 的 `glFramebufferRenderbuffer`、`glFramebufferTexture2D`、`glFramebufferTexture`、`glFramebufferTextureLayer` 及 named RB/tex/layer 变更时，断言先在该 FBO 上补发 `glClearBufferfv`（含 colorMask 保存/恢复），随后才出现真实附件事件；READ target 指向 pending FBO 且 draw target 为其它 FBO 时校验 `glBindFramebuffer` 切回 pending FBO 并恢复原 draw FBO 的顺序，named 且 draw target 不同时同样校验，DRAW target 指向 pending FBO 且 read target 不同时则直接清屏不切换。每次变更后 FBO 仍 `unsafe=0`；无 pending 的后续非颜色变更不再发清屏；同色 clear 仍可 skip、异色 clear 仍可 defer。
    - **多 pending 与 `GL_NONE` 空洞 slot**：两个 FBO 同时各挂一份 pending 时，对其中一个 FBO 做同 FBO 非颜色附件只冲刷该 FBO、另一 FBO 的 pending 保持；随后 named 非颜色附件冲刷剩余那份并恢复 draw FBO。对第三个无关 FBO 的非颜色附件不冲刷任何 pending。`GL_DRAW_BUFFER0=GL_NONE`、`GL_COLOR_ATTACHMENT0` 在 slot 1 的 pending，在同 FBO 非颜色附件（直接附着，以及 named 附着且 draw FBO 为其它 FBO）下都在 slot 1 正确清屏并恢复 draw FBO。
    - **删除加固**：`glDeleteTextures` 与 `glDeleteRenderbuffers`（含 `glDeleteRenderbuffersEXT` 别名）删除前先兑现全部 pending。场景在已挂 depth texture / depth RB 的 FBO 上挂 pending 颜色清屏后删除该 depth 附件，断言先出现 `glClearBufferfv` 清屏事件、再出现删除事件；随后重挂 depth 断言清屏不会被重放或丢失，且同色 clear 仍可 skip。另验证删除与 pending 无关的纹理时会按顺序兑现多个 FBO 的全部 pending，以及无 pending 时正常删除仍转发并清理 `bound_tex2d` / texture target 跟踪。
13. **generic 附件（review3 P2-3）**：`glFramebufferTexture` 颜色附件——纹理经 `glBindTexture(GL_TEXTURE_2D, …)` 记录为 2D 且 level 0 时 `color_tex` 跟踪、`unsafe=0`、skip 生效；绑定到 `GL_TEXTURE_3D` 或从未绑定则 `color_tex` 仍跟踪、`unsafe=1`、clear 不延迟且后续 draw 把该纹理标脏。generic detach（texture 0）先 flush 旧 pending，清空 `color_tex` 并置 `unsafe=1`，再次 detach 保持 `unsafe`，后续 clear 立即执行。
14. **named-FBO 附件变体（task item 4）**：`glNamedFramebufferTexture` 的 2D 安全 / 3D unsafe 跟踪、`glNamedFramebufferTextureLayer`（旧 pending 先清、`color_tex` 跟踪、`unsafe=1`、draw 标脏、后续 clear 立即）、`glNamedFramebufferRenderbuffer` 颜色附件（flush pending、`unsafe=1`、新 RB 不被自动误清）；非颜色 named depth RB/tex/layer 的语义归入第 12 项（同 FBO 先冲刷、其它 FBO 保持 pending 且不改 `unsafe`，无 pending 时也无条件 `perf_sync_context`）。
15. **context switch 永久停用与首个 context（review3 P2-4 及后续变更）**：在旧 context 挂 pending，并同时启用 skip/defer/fbo0/tbdr/profile、记录 tex/fbo/bound 纹理/program sampler/fbo0_seen/vp 状态后切换 `MEOW_QUADS_CURRENT_CTX`；分别以 `glReadPixels`、`glDeleteTextures`、`glDrawBuffers`、`glDeleteFramebuffers`、`glClearBufferfv`、`glBlitFramebuffer`、`perf_note_tex_upload`（guard 的 TexImage/TexSubImage 路径）、三个 named 非颜色附件入口（`glNamedFramebufferTexture` / `glNamedFramebufferRenderbuffer` / `glNamedFramebufferTextureLayer` 的 depth/stencil 附件）以及两个 draw hook `perf_note_draw_to_fbo` 与 `perf_before_fullscreen_draw`（`quads_draw` 在 real draw 前分别调用；各自独立进程作为首个切换后入口，验证不会在新 context 里 materialize/flush 旧 pending，GL 事件数为 0）作为切换后首个入口。断言 skip/defer/fbo0/tbdr/profile 全部变 0、`perf_active()==0`、只打一条含 `perf GL context switch detected` 的 WARN（有 pending 时 `pending clears dropped=1`，named 无 pending 时 `pending clears dropped=0`）、旧 pending 被丢弃且 fake GL 只看到该 hook 自身调用（无任何补清或补绑 FBO 的旧 context 调用）、draw/read FBO 与 tex/fbo/bound-tex/prog-sampler 跟踪及 `fbo0_seen`/`vp_known` 被清空；`clr_merged==0` 且 fake 纹理未被清；再次切换 context 不再告警且不产生 GL 副作用；之后的重绑/重复同色清屏每次都立即执行（不 skip、不 defer），`perf_wrap` 直接返回真实实现。独立 `ctx-switch-to-null` 场景验证 token → `NULL` 也按切换处理（停用、清空、告警），且之后的 NULL→NULL、NULL→token、token→NULL 均不再告警或补清。首个合法 context（ctx `NULL` → token）由独立 `first-context` 场景验证：在 `MEOW_GL_PERF_DEFAULT=1` 下先以 named 非颜色附件作为首个 hook 验证无条件 sync 不会误停用，再验证默认开启的 skip/defer 正常工作。
16. **context-switch 首调入口覆盖（review6 P2-4）**：扩展参数化 `ctx-switch` 场景，在旧 context 挂 pending 后以新 context 的常见首调作为第一个 post-switch 调用，新增 `glClear`、`glBindFramebuffer`（reviewer 点名的最高优先首调），以及 `glDeleteRenderbuffers`、`glGenerateMipmap`、`glGenerateTextureMipmap`、`glCopyTexSubImage2D`、`glCopyTexImage2D`、`perf_note_pop_attrib` 与 `perf_note_display_list` 入口。除既有的 one-shot WARN、全标志清零、pending 丢弃、无旧-FBO 补清/补绑、状态清空与后续非优化清屏断言外：`glClear` 入口断言只有应用自身的 `FG_EV_CLEAR`（无 `glClearBufferfv`/补绑）；`glBindFramebuffer` 入口绑定 FBO 30 且仅出现该 `FG_EV_BIND_FBO`，并校验 `draw_fbo`/`read_fbo` 更新为 30；`glGenerateTextureMipmap` 以 pending 纹理 1 为目标确保漏 sync 会补清；`perf_note_pop_attrib`/`perf_note_display_list` 入口断言无 GL 事件且各自状态（`unsafe`/`display_list_seen`）正确；`glGenerateMipmap`/`glCopyTex*` 入口同时验证嵌套 `perf_dirty_bound_tex2d` 的 sync 路径。
17. **辅助边界**：纹理上传 / `glPopAttrib` 前兑现 pending；原有 `glColorMaski`/`glBindImageTexture`、`GL_NONE` slot 1 等回归保留。
18. **未初始化 context 的 FBO0/TBDR 保守性（review5 P2-5）**：在 skip/defer `=1`、`MEOW_FBO0_INVALIDATE=1`、`MEOW_TBDR_INVALIDATE=1/2` 下以 `g_mock_ctx=NULL` 启动（TLS 当前 context token 不可用），先构造本可触发 FBO0 失效（`draw_fbo=0`、`fbo_drawn=0`、`vp_known=1` 全屏条件）与 TBDR 失效/清屏（`draw_fbo=5`、`cur_prog=7`、`GL_TRIANGLES` 全屏）的 TLS 状态；调用 `perf_before_fullscreen_draw` 后断言 fake GL 无任何事件（无 invalidate/clear）、`inv_hits`/`fbo0_inv_hits` 均为 0、`ctx` 仍为 NULL、`fbo_drawn` 被置 1。随后提供首个合法 token，断言首次 sync 只初始化不触发失效；再验证正常 FBO0 失效与 TBDR mode 1 invalidate / mode 2 clear 均按预期发生且事件参数正确。

fake GL 记录每次 mutating 调用及调用时状态，并维护 texture target、每 FBO 的 draw-buffer 映射与 attachment kind（2D texture / renderbuffer / layer）；断言同时覆盖调用序列、调用瞬间的 scissor/discard/mask/FBO/attachment 状态、最终恢复状态，以及 fake 纹理是否真正被清。

## 当前结果

`sh tools/glv4/perf-test/run.sh`：21 个 init 组合 + 62 个运行期进程（含 21 个 context-switch 入口点、`ctx-switch-to-null`、`first-context` 与 `uninit-ctx` 的 TBDR mode 1/2 两轮），每个构建 **6141 checks**；`-O2` 与 UBSan 两个构建共 **12282 checks**（166 个进程运行）。

`sh tools/glv4/perf-test/run.sh --sanitize`：同一批 21 + 62 进程，ASan+UBSan 构建 **6141 checks**（83 个进程运行）。全部 PASS，无 sanitizer 报告。

测试敏感性：此前 review3 轮次在 `/tmp` 中还原 12 类修复（去除非颜色附件过滤、named RB 颜色过滤、generic 附件忽略纹理 target、`glBindTexture` 不记录 target、generic detach 不置 unsafe、named layer 当安全 2D、非颜色 layer 不记录 `color_tex`、named layer 不跟踪、readPixels/drawBuffers/deleteTextures/upload 去掉 sync），对应场景均被拒绝；上一轮 9 类 review2 突变验证见 [`fix-perf-test2.md`](../../../../stuffs/prs/pr-12/fix-perf-test2.md)。本轮在 `/tmp` 副本中对新行为做突变验证：去掉同 FBO 非颜色 flush 被 `noncolor-same-fbo-flush` 与 `noncolor-multi-pending` 拒绝；改为 flush-all 被 `noncolor-attachments` 与 `noncolor-multi-pending` 拒绝（`noncolor-same-fbo-flush` 仍通过，单 pending 时两者等价）；去掉 context-switch 停用被 `ctx-switch-*` 与 `ctx-switch-to-null` 拒绝（`first-context` 仍通过）；去掉 named 非颜色 `perf_sync_context` 被三个 `ctx-switch-named-*` 拒绝；去掉 `perf_note_draw_to_fbo` 的 sync 被 `ctx-switch-draw` 拒绝（会看到新 context 中的 `glClearBufferfv` materialize 事件，`ctx-switch-fullscreen-draw` 仍通过，两个 draw hook 互相隔离）；去掉 `perf_before_fullscreen_draw` 的 sync 被 `ctx-switch-fullscreen-draw` 拒绝；去掉 `perf_before_fullscreen_draw` 的 `s->ctx == NULL` 守卫被 `uninit-ctx-tbdr1` 与 `uninit-ctx-tbdr2` 拒绝（首轮 NULL 调用仍发出 invalidate/clear 事件）；另外去掉删除前 `perf_flush_all_pending` 被 `delete-hardening` 拒绝。review6 首调入口新增突变：去掉 `perf_hook_clear` 的 sync 被 `ctx-switch-clear` 拒绝；去掉 `perf_hook_bind_fbo` 的 sync 被 `ctx-switch-bind-fbo` 拒绝（首个 bind 初始化失效，pending clear 不再 defer）；去掉 `perf_hook_delete_rbs` 的 sync 被 `ctx-switch-delete-rbs` 拒绝；去掉 `perf_hook_gen_tex_mipmap` 的 sync 被 `ctx-switch-gen-tex-mipmap` 拒绝；去掉 `perf_note_pop_attrib` 的 sync 被 `ctx-switch-pop-attrib` 拒绝；去掉 `perf_note_display_list` 的 sync 被 `ctx-switch-display-list` 拒绝。仅去掉 `perf_hook_gen_mipmap`/`perf_hook_copy_tex*` 的顶层 sync 时，因 `perf_dirty_bound_tex2d` 内仍有 sync，对应 `ctx-switch-gen-mipmap`/`copy-tex-*` 仍通过；同时去掉该嵌套 sync 后三个入口均被拒绝。

## 边界

- 只验证头文件状态机与 fake GL 调用顺序，不替代真机/真实驱动上的清屏、TBDR 失效、性能与画面验证。
- 删除加固回归只验证“删除前兑现 pending”的调用顺序与清屏保留；fake 模型不判定真实 GL 的 FBO 完整性/附件失效，也不覆盖删除 color attachment 纹理后的 `unsafe` 语义。
- 不覆盖评审 findings 中其余项：多 context 下仅验证首次切换触发永久停用与首个 context 正常初始化，不做跨 context 状态迁移/多线程同步；其它未覆盖项包括 imageLoad/imageStore 与 compute 依赖、`glCopyTex*` 源 FBO pending、DSA/压缩上传、`glInvalidate*`、sRGB/dither/conditional render、TBDR mode 2 的其它 draw/clear 路径（仅在 `uninit-ctx` 正常路径校验 mode 2 clear）、非 `glDrawArrays` 的 FBO0 失效序列等。
- FBO0 运行期测试只验证全屏无混合 4 顶点 quad 与 clearBuffer/blit 的开关行为；viewport 是否覆盖整帧、shader discard、`glDrawElements`/MDI 等组合未覆盖。
- `perf_note_pop_attrib` 的 `unsafe` 标记对当前已跟踪的 FBO 生效；pop 之后首次出现的全新 FBO ID 会在 `perf_get_fbo_track` 中重新初始化（`memset`）为未标记状态。本回归只断言已跟踪 FBO 的保守行为。
- 非 named layer 的 `unsafe` 还会由 `perf_note_attachment_change`（draw_handled=0）置位；把 layer attach kind 仅改为 explicit-2D 的突变不会单独使非 named FBO 变安全（named layer 路径与 `color_tex` 记录突变会被拒绝）。
- 仅覆盖 `glNamedFramebufferTexture` / `glNamedFramebufferRenderbuffer` / `glNamedFramebufferTextureLayer` 的附件语义；named draw-buffer 变体、DSA draw buffer 变体等未新增场景。
- 每个进程只验证一个 `perf_init` 组合；`run.sh` 用独立进程覆盖环境变量矩阵，仅覆盖 `MEOW_GL_PERF_DEFAULT` 非法值告警，不测试其它非法环境变量值或 `MEOW_TBDR_INVALIDATE`/`MEOW_GL_PROFILE` 全组合。`uninit-ctx` 在 token 不可用时直接构造 TLS 全屏条件以验证守卫，未覆盖真实驱动上 token 查询失败的时序。context-switch 停用是进程级永久状态，因此 21 个切换后入口点、`ctx-switch-to-null`、`first-context` 与 `uninit-ctx` 的 TBDR mode 1/2 也各自起独立进程。
