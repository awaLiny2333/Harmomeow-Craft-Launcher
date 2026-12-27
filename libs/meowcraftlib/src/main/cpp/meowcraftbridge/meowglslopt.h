/*
 * meowglslopt.h - 与具体光影包无关的 GLSL 源码优化（冷编译路径）。
 *
 * 当前实现：通用零权重 mix 早退（实验性近似档，由 guard 的 MEOW_OPT_ZERO_WEIGHT=1 显式开启）。
 * 若某向量函数形如
 *   vec3 f(vec3 p, ...) { ...; 只写 p 一次; p.rgb = mix(p.rgb, 昂贵计算, 权重); return p; }
 * 且权重是若干因子的乘积、其中某个函数作用域局部 float 因子可能为 0，则在该因子最后一次
 * 直接写入所在顶层语句之后插入 `if (因子 == 0.0) return p;`。不识别包名或函数名。
 *
 * 保守契约（本节是安全前提，不是可选近似）：
 * - 原始源中任何反斜杠紧跟 LF/CRLF/裸 CR（含注释内）即整源拒绝（不建模 phase-3 行拼接）。
 *   源码只允许 `#version`/`#extension` 预处理指令；出现其它 `#` 指令、行内 `#` 或预定义
 *   `__LINE__` 也整源拒绝。因此 `#if`/`#define` 等条件编译与宏完全不参与分析。
 * - 源码中不得存在用户定义/声明的 `mix` 或非调用形式的 `mix` 标识符，否则整源拒绝。
 * - 候选函数返回 vec2/vec3/vec4；P 是对应向量类型的值参数；函数参数列表中任意参数都不能
 *   带 `out`/`inout`；P 在函数体内只能出现于最终赋值目标、mix 首参、return 值三处。
 * - 因子必须是无同名遮蔽、非数组的函数顶层 `float` 局部变量（可无初始化器）或 `float`
 *   值参数；成员/字段/数组元素不会当作因子写入或零证据。
 * - 权重顶层必须是纯乘积：只允许 `*` 连接因子（因子可为标识符/数字/括号表达式/下标/成员/
 *   函数调用）；顶层 `+ - / % ? : && ||`、比较/位运算/赋值/自增/逗号等一律拒绝。
 * - 从插入点到候选 `mix`（含其全部实参）之间不得有 `return`/`discard`、对非局部左值的
 *   直接写入（全局、`gl_*` 输出等），也不得调用已知有直接副作用的内置（`atomic*`、
 *   `imageAtomic*`、`imageStore`、`memoryBarrier*`、`groupMemoryBarrier*`、`barrier`、
 *   `EmitVertex`/`EndPrimitive`/`EmitStreamVertex`/`EndStreamPrimitive` 等）；写入参数、
 *   函数顶层局部或声明初始化器是允许的。
 *
 * 仍未证明的语义边界：逐像素非一致的提前 return 会让被跳过区里的隐式 texture LOD/导数
 * 落入 GLSL 规范未定义区；未做跨过程纯度证明，被跳过区内的辅助函数仍可能写全局、带
 * `out`/`inout` 参数或执行 `discard`；数值上假定其余乘数有限，忽略 `0*Inf`/NaN 例外。
 * 因此本模块不宣称严格等价、默认关闭；仅在显式选择近似档时用于冷编译试验。
 *
 * 资源与静默跳过上限：len 需在 [32, 256 KiB]；因子/P/参数名不超过 63 字节；函数参数不超过 32 个；
 * 单源最多插入 32 条 guard；超过即静默跳过（返回 0）。guard 集成层当前另有 count == 1 限制。
 * `#pragma`/`#line`/`#define`/反斜杠/`__LINE__`/用户 `mix` 的整源拒绝会显著降低真实预处理源命中率。
 */
#ifndef MEOWGLSLOPT_H
#define MEOWGLSLOPT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *data;      /* 改写后的完整源码（NUL 结尾）；未命中时为 NULL */
    size_t len;      /* 不含结尾 NUL */
    unsigned guards; /* 插入的零权重早退数量 */
} MeowGlslOpt;

/* 成功改写返回 1；未命中、超长、预处理器/宏风险或分配失败返回 0 并保持 out 全零。 */
int meow_glsl_opt_zero_weight(const char *source, size_t len, MeowGlslOpt *out);
void meow_glsl_opt_free(MeowGlslOpt *out);

#ifdef __cplusplus
}
#endif
#endif /* MEOWGLSLOPT_H */
