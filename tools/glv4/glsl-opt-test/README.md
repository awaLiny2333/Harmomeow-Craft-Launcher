# 通用 GLSL 零权重 mix 早退（宿主回归）

直接在宿主编译生产文件 `meowglslopt.c`，不依赖设备、GL 或 OHOS 头文件。
本目录只覆盖独立分析器；guard 级 flag 解析、`count == 1` 集成与双重改写组合不在本目录范围（由 guard 集成层负责，超出本目录改动范围）。

```sh
# POSIX 宿主（clang + libc）
sh tools/glv4/glsl-opt-test/run.sh
# 追加 ASan/UBSan
sh tools/glv4/glsl-opt-test/run.sh --sanitize
```

```powershell
# Windows / PowerShell
pwsh -NoProfile -File tools/glv4/glsl-opt-test/run.ps1
```

当前 **182 checks**，覆盖：

- 通用正例：任意函数/变量名、`*= → =0` 写入链、权重为纯乘积、无 swizzle、`vec2`、全括号权重、多个函数同源双命中、注释干扰、仅 `#version`/`#extension` 指令、CRLF/裸 CR 源码（无续行时）、括号/下标/函数调用因子（含因子内部的 `+`、下标内的 `*`）；
- 形态覆盖：`write; p = mix(...); return p;` 紧邻无桥接（P2-1）、swizzle 相邻形态、声明即零相邻形态、局部 `float` 无初始化器后赋值、`float` 值参数作因子且被跳过区只改值参数/顶层局部；
- 数据流边界：因子必须是函数顶层局部 `float` 或 `float` 值参数、无同名遮蔽；只识别直接写入（赋值/复合赋值/自增自减）；在最后一次写入所在完整顶层语句后插入，且该语句之后无提前 `return`/`discard`；权重顶层必须是纯乘积；
- 保守拒绝：混合权重（`s*0.5+0.5`、`s*x+y`、`s*x>0?1:0.25`、`s*0.5/2.0`、`s*x>=...`、逻辑/三目、括号逗号等顶层非 `*` 运算）、预处理条件/宏/行拼接、`#pragma` 等其它指令、预定义 `__LINE__`、原始源中任何反斜杠紧跟 LF/CRLF/裸 CR（代码或注释内均拒绝，含块注释 `*\`+换行+`/`）、任意 `out`/`inout` 参数（不仅 P）、被跳过区（含候选 mix 实参）里的非局部直接写入与 `atomic*`/`imageAtomic*`/`imageStore`/`memoryBarrier`/`groupMemoryBarrier`/`barrier`/`EmitVertex`/`EndPrimitive`/`EmitStreamVertex`/`EndStreamPrimitive` 等已知副作用内置、成员/字段/数组元素当作因子写入或零证据、内部作用域遮蔽、非 `float` 标量因子、用户定义/声明 `mix`、参数 P 提前被写/读、非向量返回、mix 首参/分量不匹配、mix 与 return 间有语句、因子在条件里被读或传给调用、无零字面量写入、重复因子出现等；
- 结果契约与边界：未命中返回全零、`out.len` 不含 NUL、命中计数正确、空参/过短/超过 256 KiB 源、释放幂等。

## 语义定位（重要）

该 pass **不包含任何光影包名或函数名**，按通用 GLSL 语法识别“最终 `mix(P, EXPR, W)` 返回未改参数 P”的形状，并在可零的局部标量乘数最后写入后插入 `if (S == 0.0) return P;`。因此实质是延迟求值零权重分支的编译器优化。

在 GL guard 中由 `MEOW_OPT_ZERO_WEIGHT=1` 显式开启，**默认关闭**。

### 启用时的保守契约（安全前提）

- **预处理/宏**：原始源中任何反斜杠紧跟 LF、CRLF 或裸 CR（无论位于代码还是注释内）在注释剥离前整源拒绝，不建模 phase-3 行拼接；只允许行首 `#version` / `#extension`，出现其它 `#` 指令（`#if`、`#ifdef`、`#else`、`#define`、`#pragma`、`#line` 等）、行内 `#` 或预定义 `__LINE__` 也整源拒绝。
- **用户 `mix`**：源码中任何 `mix` 声明/定义/原型或非调用形式出现，整源拒绝；只有内建 `mix` 调用参与匹配。
- **函数与参数**：只分析返回 `vec2`/`vec3`/`vec4` 的函数；P 必须是同类型值参数；函数参数表内任意参数带 `out`/`inout` 即拒绝；P 在函数体内只能出现于赋值目标、`mix` 首参、`return` 值三处。
- **因子溯源**：S 必须是无同名遮蔽、非数组的函数顶层 `float` 局部变量（允许声明时无初始化器）或 `float` 值参数；成员/字段/下标写入不会被视为对局部标量的写入或零证据；S 的其它出现必须是直接写入，读取或传参即拒绝。
- **纯乘积权重**：权重顶层必须是纯乘积：顶层只允许 `*` 连接各因子；因子可为标识符、数字、括号表达式、下标/成员访问或函数调用。顶层出现 `+ - / % ? : && ||`、比较、位运算、赋值、自增自减、逗号等（含 `s * 0.5 + 0.5`、`s * x + y`、`s * x > 0.0 ? 1.0 : 0.25`、`s * 0.5 / 2.0`）一律拒绝；顶层一元 `+/-` 也须写进括号因子（如 `(-0.5) * s`）。括号/下标/调用内部的运算不受顶层限制（如 `(a + b) * arr[idx * 0] * s` 允许）。
- **被跳过区**：guard 插入到最后一次写入所在完整顶层语句之后；从插入点到候选 `mix`（含其第二/第三实参）之间不得有 `return`/`discard`、不得直接写非局部左值（全局变量、`gl_FragColor`、`gl_FragData`、`gl_FragDepth`、结构/数组链根非局部等），也不得调用已知副作用内置：`atomic*`、`imageAtomic*`、`imageStore`、`memoryBarrier`/`memoryBarrier*`、`groupMemoryBarrier`/`groupMemoryBarrier*`、`barrier`、`EmitVertex`、`EndPrimitive`、`EmitStreamVertex`、`EndStreamPrimitive`（大小写按 GLSL 规范），以及 invocation-interlock begin/end。写参数、函数顶层局部或声明初始化器允许被跳过。
- **行尾与注释**：行注释按 LF 或 CR 结束；由于原始源中反斜杠+LF/CRLF/CR 已在剥离前整源拒绝，`// ... \`、块注释 `*\`+换行+`/` 与裸 CR 续行都不会进入分析。

### 仍未证明的边界

- 逐像素非一致的提前 `return` 会让被跳过区内 `texture2D` 等隐式 LOD/导数处于 GLSL 规范未定义控制流。
- 未做跨过程纯度证明：被跳过区内调用的辅助函数仍可能写全局、带 `out`/`inout` 参数、执行 `discard` 或依赖其返回值；这些不在本地拒绝范围内。直接写全局与已知副作用内置已按上节拒绝。
- 数值上假定其余乘数有限；`0 * Inf`、NaN、Inf 等例外不保证等价。
- 插入 guard 只多用 `\n\t`（LF），CRLF 源会混入 LF 行尾；每插入一条 guard，后续源码行号 +1（因此使用 `__LINE__` 或 `#line` 的源已整体拒绝）。

### 资源与静默跳过上限

- 源码长度：`len < 32` 或 `len > 256 KiB`（`OPT_MAX_SOURCE`）直接跳过；
- 因子/P/参数名长度：不超过 63 字节（`OPT_MAX_NAME`），超长跳过；
- 函数参数个数：不超过 32（`OPT_MAX_PARAMS`）；
- 单源最多插入 32 条 guard（`OPT_MAX_EDITS`）；
- guard 集成层当前仅在 `count == 1` 时调用本 pass（多段拼接源不会命中）；以上超限均静默返回未改写。

### 漏报/跳过影响（启用前必读）

除资源上限外，本 pass 会因整源保守拒绝而跳过大量真实源码：任何非 `#version`/`#extension` 指令（含 Iris/Jcpp 预处理后可能保留的 `#pragma`）、任何反斜杠+行尾（含注释内）、含 `__LINE__`、含用户/非调用形式 `mix` 的源都会被直接跳过。因此实际 pack 上的命中率可能远低于单包设备观察；启用前应在目标 pack 上统计跳过原因与真实命中数。

### 设备证据（仅研究参考）

当前设备对照（KUDA v6.5.56，原生 3120×1843，仅研究证据）：`MEOW_OPT_ZERO_WEIGHT=1` 在 Iris 预处理后的实际源码上自动命中 1 处反射零权重 blend，4–5 FPS → 9–11 FPS；雪地白天/夜间截图整体正常，但隐式导数风险无法由截图排除，仍需多包与水/玻璃边缘专项核验；该观察为单设备单包非严格回归，不能替代正确性验证。
