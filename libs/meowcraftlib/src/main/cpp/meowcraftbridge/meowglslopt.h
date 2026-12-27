/*
 * meowglslopt.h - 与具体光影包无关的 GLSL 源码优化（冷编译路径）。
 *
 * 当前实现：通用零权重 mix 早退（实验性近似档，由 guard 的 MEOW_OPT_ZERO_WEIGHT=1 显式开启）。
 * 若某向量函数形如
 *   vec3 f(vec3 p, ...) { ...; 只写 p 一次; p.rgb = mix(p.rgb, 昂贵计算, 权重); return p; }
 * 且权重是若干因子的乘积、其中某个提前定义的局部标量因子可能为 0，则在该因子最后一次写入
 * 所在完整语句后插入 `if (因子 == 0.0) return p;`。不识别包名或函数名，只依赖通用语法约束。
 *
 * 语义边界：数学上有限值且权重为 0 时 mix 恒等返回输入；但逐像素非一致提前 return 会让
 * 被跳过区的隐式 texture2D LOD/导数落入 GLSL 规范未定义区，也未跨过程证明辅助调用无全局写。
 * 因此本模块不宣称严格等价、默认关闭；仅在显式选择近似档时用于冷编译试验。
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

/* 成功改写返回 1；未命中、超长或分配失败返回 0 并保持 out 全零。 */
int meow_glsl_opt_zero_weight(const char *source, size_t len, MeowGlslOpt *out);
void meow_glsl_opt_free(MeowGlslOpt *out);

#ifdef __cplusplus
}
#endif
#endif /* MEOWGLSLOPT_H */
