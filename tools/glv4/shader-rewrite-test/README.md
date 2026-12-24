# GLv4 shader 改写回归（宿主）

在已配置 `clang`（或 `gcc`）和 C 运行库的宿主上，从仓库根执行：

```sh
sh tools/glv4/shader-rewrite-test/run.sh
```

测试直接编译 **`meowglshader.c` 生产代码**，不依赖设备、GL、OHOS 头文件或应用构建。覆盖：

- Iris 1.4.5 `centerDepth.fsh`：`out float outputColor` → `out vec4`、赋值改 `vec4(...)`、注释中同形文本不命中、`iris_fragColor` 不改；
- Chocapic/BSL 风格 `vec3` Spheremap `decode`：插入 `if (f > 4.0) return vec3(0.0);`；注释隔开仍命中；同一 shader 多个 `decode` 全部改写；
- 反例：`vec4`/非 `vec3` 返回函数、内层 block、`n.xy` 超出 160 字节窗口、两个 `MEOW_FIX_*` 关闭 → 原样透传；
- 结果长度/释放契约。

宿主模拟不替代实机：仍需 owner 在 1.16.5 + Chocapic、1.17.1 + Chocapic、1.19.4 + BSL/Chocapic 上确认日志与画面；实机结果落 `notes/00-current/现状基线.md` 与 `已知限制与待解.md`。
