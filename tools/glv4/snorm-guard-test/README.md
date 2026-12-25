# A12 SNORM guard 集成回归（宿主 mock GL）

在已配置 `clang`（或 `gcc`）和 C 运行库的 x64 主机上，从仓库根执行：

```sh
sh tools/glv4/snorm-guard-test/run.sh
```

测试编译**生产源码** `meowglguard.c` + `meowglshader.c` + `meowglsnorm.c`（hilog 用 `stub/` 的可打印桩），加载 mock `libGLv4.so` 和可切换的 mock `eglGetCurrentContext`，经真实 `glXGetProcAddress` 路径调用 A12 wrapper：

- `auto` + 原生 SNORM FBO 不支持：`glTexImage2D`/`glTexStorage2D`/`glRenderbufferStorage`/`glRenderbufferStorageMultisample` 的 SNORM 分配映射为 16F/32F；带数据上传与非 SNORM 不改；
- 探针状态恢复：调用前后 texture/draw-FBO/read-FBO/RB 绑定保持不变；探针用 4×4 并在同一格式上恢复；
- `auto` + 原生 SNORM FBO 完整：保持原生格式；
- `auto` 保守回退：超过 16 个 context（表满）或 `eglGetCurrentContext()==NULL` 时仍映射为 float（不静默回原生）；
- `=1` 强制映射：不依赖 context 表/EGL context，17 个 context 与 NULL context 都映射；不调用 `glGetError`；
- `=0` 关闭：不映射，且无 A12 映射日志；
- 日志契约：断言 `mapping to RGBA16F(0x881A)` / `RGB16F(0x881B)` / `R32F(0x822E)`、`keeping native`、`force-mapping ...`、目标名与入口名（`via TexImage2D` 等）；
- 预存 GL error：`auto` 探针消费并仍映射；`=1`/`=0` 不触碰错误队列。

当前结果：6 个进程、**35 checks**，全部 PASS（`run.sh` 同时校验日志文本）。mock 只验证 guard 控制流/映射/入口/日志；真实 FBO 探测事实由 A12 探针与实机日志证明，最终以实机 A/B 为准（1.19.4/1.16.5 Complementary、`=0` 回到 36061、`=1` 强制替代、maps/雷暴/WSR 画面）。
