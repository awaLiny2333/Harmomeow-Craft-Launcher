# A12 SNORM RT 策略回归（宿主）

在已配置 `clang`（或 `gcc`）和 C 运行库的宿主上，从仓库根执行：

```sh
sh tools/glv4/snorm-rt-test/run.sh
```

测试直接编译 **`meowglsnorm.c` 生产代码**（纯 C，无 GL/OHOS 依赖），覆盖：

- 8-bit SNORM → 16F、16-bit SNORM → 32F 的映射表与分量保持；
- `MEOW_FIX_SNORM_RT=auto|1|0`（`on`/`off`）解析；
- `auto` 先探测、真实 FBO 失败才映射；已支持格式保持原生；
- `force`/`off` 路径；
- `pixels != NULL`（带数据上传）不映射；
- tracker 的 add/replace/delete/reuse/overflow（guard 最小集不使用 tracker；保留为可选诊断/未来查询别名）。

真实 FBO 探测与映射入口在 `meowglguard.c`（`glTexImage2D`/`glTexStorage2D`/`glRenderbufferStorage*`）；宿主模拟不替代实机。实机验收见 A12 报告/运行日志：`guard: SNORM FBO probe ...`、`guard: SNORM RT ...`、`MEOW_FIX_SNORM_RT=0` 回到原 36061。
