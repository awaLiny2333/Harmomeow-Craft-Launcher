# tools/jna — JNA native dispatch（`libjnidispatch.so`）

> 目标：复现随包 JNA native。**JNA jar 不在这里构建**（它由游戏 libraries 提供；
> MC 26.4 用 `jna-5.19.1-mojang.jar`，启动期 `NativeLibrariesBootstrap.loadJNA()` 就会
> 调 `com.sun.jna.Native.getLastError()`，所以 native 必须能在 el1 被加载）。
> 机制/现象：`notes/40-adaptation/jna-ohos.md`。

## 1. 上游 / 版本

| 项 | 值 |
|---|---|
| JNA 源码 | [java-native-access/jna](https://github.com/java-native-access/jna) tag **`5.15.0`**，commit `fad4d1dc4e791f8083d6a3afa28a3ea8bdcbe0ee` |
| native ABI | **7.0.2**（从 JNA `common.xml` 的 `jni.major/minor/revision` 读取） |
| API checksum | `5fb98531302accd485c534c452dd952a`（同 `common.xml`） |
| libffi | JNA 源码自带的 **3.4.4**（`native/libffi/`；静态并入） |
| JNI 头 | 主仓 `libs/meowcraftlib/src/main/cpp/meowcraftbridge/jni.h` + `jni_md.h` |

JNA 5.19.1 的 native 机制期望 ABI 7.0.4；JNA 的兼容判定只要求 major 相同且 native minor
不小于期望 minor（7.0.2 满足 7.0），所以 MC 26.4 的 5.19.1 jar 能接受这份 5.15.0 native。
JNA 4.4–5.13（native ABI 6.x；MC 1.16.x–1.20.2 的路径）会拒绝它；那些版本的 JNA 走非必须路径
（oshi 有合成拓扑，朗读器仍缺 `libflite`）。

## 2. 文件

| 文件 | 作用 |
|---|---|
| `build_jna_meow.sh` | 基础脚本：参数全传（JNA 源码树、SDK native、JNI 头目录、输出/构建目录），不修改源码树；编 JNA 自带 libffi → 生成 JNI 头 → 编 `dispatch.c` + `callback.c` → 链接 → strip → 校验 |
| `rebuild_for_meowcraft.sh` | 本机包装：固定 JNA 5.15.0，缺 `ref/jna` 时自动浅 clone；外部输入默认指向工作区 `ref/jna`、主仓 JNI 头、brew SDK；产物落 `stuffs/research/jna/out/` |
| `gen_headers.py` | 不依赖 `javac -h`（当前沙箱无可用 JVM）：从 `Native.java` / `Function.java` 的 `static final` 常量生成 `com_sun_jna_Native.h` / `com_sun_jna_Function.h`；JNA 5.15.0 下生成 42 + 7 个常量，与 2026-09-09 PoC 的生成头逐字节一致 |
| `fficonfig.h` | 手写 aarch64-linux-ohos (musl) `fficonfig.h`；与 `tools/lwjgl/build_libffi.sh` 同一套配置（JNA 的 libffi 3.4.4 不引用 3.8 专用宏，残留定义无害） |

## 3. 构建

```sh
# 从 JNA 5.15.0 源码重建（自动 clone ref/jna；仓库/产物/日志在 stuffs/research/jna/）
sh tools/jna/rebuild_for_meowcraft.sh
# -> stuffs/research/jna/out/libjnidispatch.so
#    日志 stuffs/research/jna/build-meow.log

# 或显式调用基础脚本（外部输入全由参数传入）
sh tools/jna/build_jna_meow.sh \
    --src <ref/jna> --sdk-native <OHOS SDK>/native \
    --jni-include <主仓>/libs/meowcraftlib/src/main/cpp/meowcraftbridge \
    --out <输出目录> --build <scratch 目录>
```

构建脚本会自己生成 `ffi.h`/`fficonfig.h` 到 scratch 目录，把 JNA 自带 libffi 3.4.4 编成
`libffi.a`，再编 JNA。需要 `python3`（仅用于生成那两个 JNI 常量头）和 OHOS SDK 的
`aarch64-unknown-linux-ohos-clang` / `llvm-ar` / `llvm-strip` / `llvm-nm` / `llvm-readelf`。
SDK 默认路径见各脚本（brew：`$HOME/.harmonybrew/opt/ohos-sdk/native`；用
`OHOS_SDK_NATIVE` 覆盖）。

预期警告（非错误）：libffi `java_raw_api.c` 的 deprecated 提示，以及 JNA 自带 libffi
3.4.4 `tramp.c` 对 `open_temp_exec_file()` 的隐式声明提示（该函数在 `closures.c` 定义，
3.4.4 的 `tramp.c` 没有原型；不影响编译/链接）。

## 4. 2026-12-15 验证

| 项 | 结果 |
|---|---|
| 产物 | `stuffs/research/jna/out/libjnidispatch.so`，**145,024 B** |
| sha256 | **`b8f4c4e8d650cb8625ebc0a0211ec5c57c80cfa8f93a761f55c6dff1be3bd854`** |
| 可复现 | 连续 2 次 wrapper 干净重建 + 1 次开发期独立构建，**三次同哈希** |
| 动态依赖 | `DT_NEEDED` 仅 `[libc.so]`；`SONAME=libjnidispatch.so`；`getNativeVersion` 内嵌 `7.0.2` |
| 导出 | 69 个 `Java_com_sun_jna_*`；关键方法（`getNativeVersion`、`getAPIChecksum`、`getLastError`、`invokeVoid`、`createNativeCallback`、`JNI_OnLoad`）齐全，与当前随包件逐一相同 |
| 构建 | JNA 5.15.0 + JNA 自带 libffi 3.4.4，aarch64 OHOS；JNI 头由 `gen_headers.py` 生成 |
| 当前随包 | **2026-12-15 已切换到本配方产物**（`natives.manifest` 同步更新，两个 JRE HSP 已重做）；同日 26.4 启动到标题界面并通过窗口/鼠标交互实测 |

**随包件已换新**（2026-12-15）：`libs/meowlwjgls/libs/arm64-v8a/libjnidispatch.so` 现在是本配方产物
（145,024 B，sha256 `b8f4c4e8…`）。此前的 2026-09-09 PoC（170,264 B，sha256 `7f7ce2ea…`）是
26.4 首次启动验证所用的版本，现已作为历史留档；两者同为 JNA 5.15.0 / ABI 7.0.2。换装后的 26.4
启动/窗口交互复验结果见 `notes/00-current/现状基线.md` §5 第 13 条（2026-12-15 通过）。

后续重编 / 复装：
```sh
sh tools/jna/rebuild_for_meowcraft.sh
sh tools/lwjgl/install_natives.sh --native libjnidispatch.so=stuffs/research/jna/out/libjnidispatch.so
# 会更新 natives.manifest；之后按工程流程重装两个 HSP 与 HAP
```

## 5. 许可

JNA 为 LGPL-2.1-or-later / Apache-2.0 双许可，本工程随包 JNA 按 **Apache-2.0** 分支使用；
libffi 3.4.4 为 MIT。许可全文/声明见主仓
`entry/src/main/resources/rawfile/licenses/JNA-Apache-2.0.txt`、
`libffi-MIT.txt` 与 `THIRD-PARTY-NOTICES.md`。

## 6. 相关

- 现象、JNA 5.15.0 → 5.19.1 版本矩阵、启动链：
  [`notes/40-adaptation/jna-ohos.md`](../../../notes/40-adaptation/jna-ohos.md)
- 历史全栈配方（2026-09-09 PoC 及当时的 SDK/工具链）：
  [`notes/90-archive/analysis/supply-chain/supply-chain-retired/jna-selfbuild-recipe.md`](../../../notes/90-archive/analysis/supply-chain/supply-chain-retired/jna-selfbuild-recipe.md)
- 供应链：`notes/30-supply-chain/per-so-catalog.md` §B、`provenance-master.md` §2/§3
