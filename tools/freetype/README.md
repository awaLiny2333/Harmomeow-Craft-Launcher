# tools/freetype — 自编 OHOS 版 FreeType（libfreetype.so）

用**上游 FreeType 2.15.0 源码**自编鸿蒙版 `libfreetype.so`，替换外部转手来的预编译件
（`libs/meowlwjgls/libs/arm64-v8a/libfreetype.so`），把可控性从「归因（未复现）」升级为「**源码级**」。

## 为什么 / 关键发现
- `libfreetype.so` 是 **MC 字体渲染**的 native（LWJGL `lwjgl-freetype` 绑定）。
- **安全升级**：2.13.3 的 TrueType hinting 路径存在 `Ins_SHZ` 越界写攻击面（MC 1.20.5+ 的 TTF 资源包路径可触达；公开研究称其为 minecraft2shell）；修复只落在 **2.15.0**（2.14.2/2.14.3 不含）。2.15.0 同时含 `CVE-2026-95512`（CID loader DoS）与 `CVE-2026-27171`（gzip）等修复。
- MC 26.4 的官方依赖为 `org.lwjgl:lwjgl-freetype:3.4.3-mojang-2.15.0`；我们走随包 el1 的 `libfreetype.so`，升级到 2.15.0 与官方对齐。MC 1.20.5+ 走 FreeType（1.13.2–1.19.4 走 STB TrueType，不经过本库）；26.2+ 启动期会 eager load `freetype`。
- **ABI 兼容**：2.15.0 相对 2.13.3 的全量动态导出集为空 diff（`FT_/FTC_/TT_` 220 个，T 符号 222）；`SONAME=libfreetype.so.6`、`DT_NEEDED=libz.so + libc.so` 不变。2.15.0 没有对应的外部 OHOS 参照件，因此不再做「`.text/.rodata` 与外部参照件逐字节一致」的对比；验证口径改为 tag/commit + ABI/导出面 + 2× clean rebuild `cmp` + 行为验收。
- 2.14.2 的 LCD filtering 变化对**我们的构建**无影响：`FT_CONFIG_OPTION_SUBPIXEL_RENDERING` 默认关闭，本配方未开启；MC 不调用 LCD filter/Face_Properties；`libfontmanager` 的 `FT_Library_SetLcdFilter` 在两个版本都返回 `Unimplemented_Feature`。

## 文件

| 文件 | 作用 |
|---|---|
| `build_freetype_meow.sh` | **独立通用**构建脚本：路径全从参数来，无项目假设；不修改 CMake 开关 |
| `rebuild_for_meowcraft.sh` | 本项目 wrapper：`ref/freetype` 拉临时 worktree(`VER-2-15-0`) → 构建 → 落 meowlwjgls |

## 用法

```sh
sh tools/freetype/rebuild_for_meowcraft.sh              # 默认 tag VER-2-15-0
sh tools/freetype/rebuild_for_meowcraft.sh VER-2-15-0   # 显式
sh tools/freetype/build_freetype_meow.sh --src <源码树> --sdk-native <SDK>/native --out <目录>
```

SDK 不在默认位置时用 `OHOS_SDK_NATIVE` 覆盖（默认 `$HOME/.harmonybrew/opt/ohos-sdk/native`）。

## 构建配置
- OHOS clang 15 + sysroot；`BUILD_SHARED_LIBS=ON`。
- **只留 zlib**：`FT_DISABLE_BZIP2/PNG/HARFBUZZ/BROTLI=ON`；2.15.0 新增的 `FT_DISABLE_HVF`（macOS）与 `FT_DISABLE_STREAM_SUPPORT` 保持默认 OFF。
- 产物 `SONAME=libfreetype.so.6`，`DT_NEEDED=libz.so + libc.so`。
- strip + 去掉 OHOS 元数据段（`.permission`/`.codesign`/`.comment`）。
- 断言：导出 `FT_/FTC_/TT_` 符号 ≥ 200（实际 220；T 符号 222，另含 `_init`/`_fini`）。

## 核验（2026-12-24，当前件）

| 项 | 结果 |
|---|---|
| 版本 / 源 | FreeType **2.15.0**；`ref/freetype` tag `VER-2-15-0`（commit `37515cf5…`） |
| 导出 | 220 个 `FT_/FTC_/TT_`；与 2.13.3 全量导出 diff 为空 |
| 大小 / sha256 | 741,872 B；`2bf3b634ff2caf7f43329b10327a76d090f77349d5fe29aa056373cc8c5dc4fd` |
| 可复现 | **2× 同路径 clean rebuild + `cmp` 一致**；候选件在当时 3 条不同路径构建亦同哈希 |
| 实机 | 当前件随两个 HSP 装入；26.4/26.3 常规启动已确认；含 TTF 资源包的字体路径未专项验收（旧 2.13.3 件曾验收 MC 字体正常） |

## 相关
- 溯源：`notes/30-supply-chain/provenance-master.md` §4、`per-so-catalog.md` §B
- 上游：`ref/freetype`（完整 clone，含 `VER-2-15-0` tag）
- 适配说明：`notes/40-adaptation/freetype-ohos.md`
- 对照（同类自编）：`tools/openal/`
