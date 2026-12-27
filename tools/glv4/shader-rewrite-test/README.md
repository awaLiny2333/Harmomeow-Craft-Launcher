# GLv4 shader 改写回归（宿主）

在已配置 `clang`（或 `gcc`）和 C 运行库的宿主上，从仓库根执行：

```sh
sh tools/glv4/shader-rewrite-test/run.sh
```

测试直接编译 **`meowglshader.c` 生产代码**，不依赖设备、GL、OHOS 头文件或应用构建；当前 **172 checks**。覆盖：

- Iris 1.4.5 `centerDepth.fsh`：`out float outputColor` → `out vec4`、赋值改 `vec4(...)`、注释中同形文本不命中、`iris_fragColor` 不改；
- Chocapic/BSL 风格 `vec3` Spheremap `decode`：插入 `if (f > 4.0) return vec3(0.0);`；注释隔开仍命中；同一 shader 多个 `decode` 全部改写；
- GLv4 旧版 `#version 110/120` + `flat`/`noperspective varying` 或 `GL_EXT_gpu_shader4` 独占纹理内置函数调用（`texelFetch2D`/`texelFetch2DOffset`/`textureSize2D`/`texture2DGrad` 等）：在 `#version` 后注入 `#extension GL_EXT_gpu_shader4 : enable`；注释槽/空行替换保持行数与 `__LINE__`，无槽时插入并 +1 行；`noperspective`、`noperspective centroid`/`centroid noperspective`、`invariant flat`、`flat` 多声明、`return textureSize2D(...)`、CRLF、`#version` 前有注释均覆盖；
- 头注入反例：`#version 130`/`100`、带 profile 的 120、`flat` 或内置函数仅注释、`//` 行尾 `\` 续行（含 CRLF）、`#pragma` 行内 token、`flat` 作标识符/成员、`flat out`、`smooth varying`、`flat`+`centroid`（含前缀/后缀）、`flat noperspective`/`noperspective flat`、重复插值限定符、用户自定义同名 polyfill 函数/原型、同名变量、成员 `.texelFetch2D()`、非 `gpu_shader4` 的 `texture2DLod`、`#define`/`#if`/`#line`、已有 `enable`/`disable`、关闭开关 → 原样透传；
- 叠加：头注入与 Spheremap `decode` / scalar 改写同时命中时两者都保留；
- 反例：`vec4`/非 `vec3` 返回函数、内层 block、`n.xy` 超出 160 字节窗口、各 `MEOW_FIX_*` 关闭 → 原样透传；
- 结果长度/释放契约。

`MEOW_FIX_EXT_GPU_SHADER4` 默认开、仅 GLv4 guard 且 Compatibility 上下文生效（1.17+ core 的 Iris 330 core 源不触发）；`=0` 可回退。**P2 加固已做**：`//` 行尾 `\` 续行按 GLSL 预处理拼接视为注释延续；`#pragma` 等指令行不参与限定符扫描；拒绝 `flat`+`noperspective` 与重复插值限定符；允许 `noperspective centroid`/`centroid noperspective`。仍保留残余风险：EXT 新增关键字（`uvec2/3/4`、`usampler*` 等）作标识符的源在注入后可能变保留字（仅当原本可编译且被误触发；见 REPORT §4.2）。宿主模拟不替代实机：仍需 owner 确认 `=0` A/B 与 1.17.1/1.19.4 回归；实机结果落 `notes/00-current/现状基线.md` 与 `已知限制与待解.md`。
