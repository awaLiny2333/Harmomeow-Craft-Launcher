import { deviceInfo } from '@kit.BasicServicesKit';
import { RENDERER_LIB, RENDERER_ENV, RENDERER_LIB_GL4ES,
  RENDERER_ENV_GL4ES, RENDERER_BACKEND_VULKAN,
  RENDERER_BACKEND_GL4ES3, RENDERER_AUTO } from '../constants/LaunchDefaults';

/**
 * 「推荐」是否该用**系统桌面 GL**：**2in1 与 tablet** 预期有；其它设备（如 phone/tv）没有
 * `/system/lib64/libGLv4.so`，必须落到本地 GLES（gl4es 档）。见 [`已知限制与待解.md`] §A8。
 * 缓存一次（设备类型进程内不变）。
 */
let desktopGlExpected: boolean | null = null;
export function isDesktopGlExpected(): boolean {
  if (desktopGlExpected === null) {
    // deviceInfo is a platform read: never let a throw abort a launch. On failure we
    // fall back to "no desktop GL"; the auto path then picks GL4ES only for versions
    // where its core backend is supported (26.2+ has no working GL fallback).
    let t = '';
    try {
      t = deviceInfo.deviceType;
    } catch (e) {
      t = '';
    }
    desktopGlExpected = (t === '2in1' || t === 'tablet');
  }
  return desktopGlExpected;
}

/**
 * 渲染后端选择（按 MC 版本），单一事实源。
 *
 * 自动（推荐）分派：
 * - **≥26.3**：默认 **Vulkan**（手机/2in1/tablet 一致）。26.3/26.4 的 renderpearl 改用 SDL3 建 GL
 *   上下文，现有 gl4es 桥（GLFW/EGL 路径）接不上；GL4ES 在 ≥26.3 仍可选但不可用。Vulkan 失败时
 *   MC 仍会回退 RendererChoice 的 GL 侧：2in1/tablet → 系统桌面 GL；其它设备没有可用的 GL 回退
 *   （见 [`已知限制与待解.md`] §A8 / §B11）。
 * - **1.17–26.1**：有系统桌面 GL 的设备（2in1/tablet）→ **GL guard**（`libmeowglguard.so`，
 *   透传到 `libGLv4.so`/Zink）；其它设备（如 phone）→ **gl4es core**（ES 3.2）。26.1 / 26.1.2 实测
 *   GL4ES core 可正常进世界游玩。
 * - **26.2**：有系统桌面 GL 的设备 → **GL guard**；**无桌面 GL 的设备（手机/其它）自动档 →
 *   Vulkan**（GL4ES 在 26.2 启动期 SIGSEGV，§C19；系统桌面 GL 不存在 ⇒ 只能走 Vulkan）。
 *   自动档不会把 26.2 的其它设备导向 GL4ES。
 * - **≤1.16**：MC 用固定管线 GL。**legacy GLv4 兼容版本（当前 1.15.x / 1.16.x）在 2in1/tablet 的自动档
 *   改走系统桌面 GL（OpenGLv4 compat，由 GL guard 的 `GL_QUADS` 兼容路径兜底）**；其余 ≤1.16
 *   （1.14 及更早，以及无桌面 GL 的手机等设备上的 1.15.x / 1.16.x）→ **gl4es**（自编，桌面 GL→原生
 *   GLES 翻译层）。gl4es 在 GLES context 上仿真固定管线，绕开系统 `libGLv4.so`（Mesa Zink）compat
 *   路径的渲染错乱。此路径下 `glProfile` 无意义（桥走 GLES 分支），仍传 `compat` 以保持桌面回落行为。
 *
 * 显式「OpenGLv4 / GL4ES / Vulkan」覆盖不做版本强制改写（除 auto）。
 *
 * ⚠️ 传入的 `mcVersion` 必须是**解析继承/补丁后的真 MC 版本号**（`MinecraftLauncher.readVersionId()` 的产出，
 * 如 `1.16.5`/`1.21.10`/`26.1.2`；Fabric 实例也会解析回基座版本），**不是实例名/目录名**——实例名可被玩家任意取
 * （对齐 HMCL），用它判版本会选错后端/profile。
 */
export class RendererChoice {
  /** 传给 `-Dorg.lwjgl.opengl.libname`，也是桥预 dlopen 的目标（两者必须一致）。 */
  lib: string;
  /** `MEOWCRAFT_RENDERER`：桥据此决定建桌面 GL 还是 GLES+gl4es 上下文。 */
  env: string;
  /** `MEOWCRAFT_GL_PROFILE`：仅桌面 GL 路径使用（core / compat）。 */
  glProfile: string;
  /** 非空则给 MC 追加游戏参数 `--graphicsBackend <值>`（如 `vulkan`）；GL 侧设置不受影响。 */
  graphicsBackend: string;
  /** 后端自带的额外渲染 env 行（`K=V`，可含换行）；启动器会拼进 `renderEnv`。空 = 无。 */
  extraEnv: string;

  constructor(lib: string, env: string, glProfile: string, graphicsBackend: string, extraEnv: string) {
    this.lib = lib;
    this.env = env;
    this.glProfile = glProfile;
    this.graphicsBackend = graphicsBackend;
    this.extraEnv = extraEnv;
  }
}

interface McVersionParts {
  major: number;
  minor: number;
}

/** 解析真 MC 版本号（忽略补丁号/后缀，如 `1.16.5-forge-...` → 1.16）。 */
function parseMcMajorMinor(mcVersion: string): McVersionParts | null {
  const m: RegExpMatchArray | null = mcVersion.match(/^(\d+)\.(\d+)/);
  return m === null ? null : { major: parseInt(m[1]), minor: parseInt(m[2]) };
}

/**
 * 该 MC 版本是否带 **VulkanBackend**（26.2 引入；26.3 改为 VulkanFeatureSets）。
 * 只在传给 MC 的游戏参数 `--graphicsBackend` 上把关：MC 默认 **GL 优先**，不显式要求就永远不会去试 Vulkan
 * （见 notes/20-design/render/vulkan/后端-机制.md）；而更老的版本不认这个参数，
 * 传了会让 MC 的参数解析失败，所以必须按版本放行。传了也有安全垫：VULKAN 模式的候选是
 * {VulkanBackend, GlBackend}，初始化失败会尝试回退 GL；2in1/tablet 可回退桌面 GL，无桌面 GL 设备自 26.2 起无可用 GL 回退（26.2 GL4ES 不可用；≥26.3 SDL3 接不上）。
 */
export function supportsVulkanBackend(mcVersion: string): boolean {
  const v = parseMcMajorMinor(mcVersion);
  return v !== null && (v.major > 26 || (v.major === 26 && v.minor >= 2));
}

/**
 * 「自动（推荐）」是否该先试 Vulkan：
 * - **MC ≥26.3**：手机/2in1/tablet 一致；
 * - **MC 26.2**：仅当设备**没有系统桌面 GL**（如 phone；`isDesktopGlExpected()` 为假）时 → Vulkan；
 *   有桌面 GL 的 2in1/tablet 仍走桌面 GL。
 *
 * 26.3 起 renderpearl 改用 SDL3 建 GL 上下文，旧 gl4es 桥（GLFW/EGL 路径）接不上；26.4 更是
 * 直接用 SDL 默认 GL 库，忽略 `-Dorg.lwjgl.opengl.libname`。因此把自动档改为 Vulkan 主选，
 * 避免自动落到不可用的 GL4ES；26.2 在无桌面 GL 的设备上没有可用 GL（GL4ES 启动期 SIGSEGV），
 * 同理自动改走 Vulkan。显式选择其它后端仍然尊重。
 */
function autoPrefersVulkan(mcVersion: string): boolean {
  const v = parseMcMajorMinor(mcVersion);
  if (v === null) {
    return false;
  }
  if (v.major > 26 || (v.major === 26 && v.minor >= 3)) {
    return true;
  }
  return v.major === 26 && v.minor === 2 && !isDesktopGlExpected();
}

/**
 * GL4ES core 后端的支持版本：**1.17–26.1**。
 *
 * - 26.1 / 26.1.2 实测可正常进世界游玩（GL4ES core，用户实机）；
 * - **26.2 起不支持**：26.2 走 GL4ES 在启动资源/图集加载阶段 Render 线程 SIGSEGV（未进入世界）；
 *   ≥26.3 的 SDL3 / renderpearl 路径也接不上旧 gl4es 桥。见 notes `已知限制与待解.md` §C19；
 * - 26.2 只走系统桌面 GL（≥26.2 可选 Vulkan）；无桌面 GL 的设备不支持。
 */
function isGl4esCoreSupported(mcVersion: string): boolean {
  const v = parseMcMajorMinor(mcVersion);
  if (v === null) {
    return false;
  }
  if (v.major === 1) {
    return v.minor >= 17 && v.minor <= 21;
  }
  return v.major === 26 && v.minor === 1;
}

/** 把 auto 在 ≥26.3（以及无桌面 GL 设备上的 26.2）解析成显式 Vulkan；其它情况原样返回。 */
function resolveRendererBackend(mcVersion: string, backend: string): string {
  return backend === RENDERER_AUTO && autoPrefersVulkan(mcVersion)
    ? RENDERER_BACKEND_VULKAN
    : backend;
}

/**
 * 启动时**是否真会要求 MC 去试 Vulkan** —— 唯一门控，`GameLauncher` 与 UI 副行共用。
 *
 * 两个条件：
 * 1. 生效后端为 `vulkan`：显式选择，或「自动（推荐）」在 ≥26.3（及无桌面 GL 设备上的 26.2）
 *    被解析成 Vulkan；
 * 2. MC 版本 ≥26.2（`supportsVulkanBackend`）—— 更老的版本不认 `--graphicsBackend`，
 *    传了会让 MC 的参数解析失败。
 *
 * ⚠️ 即便返回 true，Vulkan 初始化失败时 MC 仍会尝试回退 GL；2in1/tablet 可回退桌面 GL，无桌面 GL 设备自 26.2 起无可用 GL 回退（26.2 GL4ES 不可用；≥26.3 SDL3 接不上），GL 侧走 `RendererChoice.env`
 * （openglv4 / gl4es）—— 那是回退路径，不是"主选后端"。
 */
export function vulkanBackendRequested(mcVersion: string, backend: string): boolean {
  return resolveRendererBackend(mcVersion, backend) === RENDERER_BACKEND_VULKAN
    && supportsVulkanBackend(mcVersion);
}

/** MC 版本（json 内部 id）是否 legacy（<1.17，用固定管线 GL，需 compatibility profile）。 */
function isLegacyVersion(mcVersion: string): boolean {
  const v = parseMcMajorMinor(mcVersion);
  return v !== null && (v.major < 1 || (v.major === 1 && v.minor < 17));
}

interface LegacyGlv4CompatVersion extends McVersionParts {
  /** 该版本在 GL guard 下的贴图上传同步策略（GALLIUM_THREAD 开启时）：`flush` = 需要同步；`none` = 免同步。 */
  guardSync: 'flush' | 'none';
}

/**
 * 允许走 legacy GLv4 compat（桌面 OpenGLv4 compat + GL guard 的 GL_QUADS 转换）的 MC 版本段。
 *
 * 这里是**唯一的版本白名单**：GameLauncher 只按它注入布尔开关 `MEOW_GL_QUADS=1`，native guard
 * 不解析/枚举 MC 版本号；新增或移除版本只改这张表。
 *
 * - **1.15.x**：渲染架构已换代（`ModelPart`/`RenderType`/`BufferUploader`，无 display list），
 *   GL_QUADS 在 list 外，guard 可覆盖；实机默认 `none` 时方块/动物贴图坏（1.15 的图集/动画上传
 *   在 renderpass 内走 Mesa staging），需 `flush`；guard 侧用智能预刷（draw 后首次上传前 flush）
 *   避免每张精灵一次 flush，见 `meowglguard.c`。
 * - **1.16.x**：已实测（1.16 / 1.16.5；1.16.1–1.16.4 未单独验证）；`none` 的实测环境带
 *   Sodium/其它 mod，裸 vanilla 的 1.16.x 尚未单独验证。
 * - **1.14 及更早**：实体模型在 `ModelRenderer` display list 内，guard 结构上够不到；禁止加入。
 */
const LEGACY_GLV4_COMPAT_VERSIONS: readonly LegacyGlv4CompatVersion[] = [
  { major: 1, minor: 15, guardSync: 'flush' },
  { major: 1, minor: 16, guardSync: 'none' },
];

/** 白名单版本匹配：允许可选补丁号与 `-`/`+` 后缀（如 `1.15.2-forge-...`、`1.16.5+...`），
 * 与旧白名单正则的边界一致，避免把 `1.16foo`/`1.16.5:2` 这类非规范 id 误判进白名单。 */
function parseMcCompatVersion(mcVersion: string): McVersionParts | null {
  const m: RegExpMatchArray | null = mcVersion.match(/^(\d+)\.(\d+)(?:\.\d+)?(?:$|[-+])/);
  return m === null ? null : { major: parseInt(m[1]), minor: parseInt(m[2]) };
}

/** 按版本查 legacy GLv4 兼容策略；不在表内返回 null（版本白名单唯一入口）。 */
function legacyGlv4CompatPolicy(mcVersion: string): LegacyGlv4CompatVersion | null {
  const v = parseMcCompatVersion(mcVersion);
  if (v === null) {
    return null;
  }
  return LEGACY_GLV4_COMPAT_VERSIONS.find(
    (item: LegacyGlv4CompatVersion) => item.major === v.major && item.minor === v.minor) ?? null;
}

/** 是否为 legacy GLv4 兼容版本（固定管线 + compat profile；覆盖上表，允许 `1.15.2-forge-...` /
 * `1.16.5+...` 等带后缀的已解析版本号）。用于 guardNeedsSync 策略、GLv4 GL_QUADS 注入与
 * 兼容版本的自动档桌面 GL 分流。 */
export function isLegacyGlv4CompatVersion(mcVersion: string): boolean {
  return legacyGlv4CompatPolicy(mcVersion) !== null;
}

/**
 * GL guard 是否需要贴图上传同步（= 不给它 `MEOW_GUARD_SYNC=none` 时的默认行为）。`flush` 在
 * quads 实际启用时由 `meowglguard.c` 的智能预刷实现（draw 后首次上传前 flush），不是每上传一次；
 * `MEOW_GL_QUADS=0` 或 quads 初始化失败时退回每上传一次 flush。
 *
 * 实测（见 notes 20-design/perf/glthread-GL-guard-方案.md §2.2、§2.4；机制 2026-12-24 订正）：
 * - **26.x** 在 glthread 下会触发 Mesa 25.0.1 `tc_texture_subdata` staging 分支的越界读/前端线程
 *   直调竞争（上游 `5983a554616d` 已修）→ 间歇崩溃（~50%）→ **必须每次同步**（flush 可让下次上传
 *   跳过 staging）；
 * - **1.17–1.21.x** 从未因它崩过（数十次实机），而 1.21.10 主菜单会以 **~2800 次/秒**的小图上传
 *   （1x1…32x32）把「每次同步」放大成灾难性掉帧 → **必须不同步**（glthread 的收益照拿）；
 * - **1.15.x（走 OpenGLv4 时，自动或显式）**：实测默认 `none` 时方块/动物贴图大面积错乱；`flush` 画面正常，
 *   但旧实现每上传一次 flush 只有 ~10 FPS → **需要同步**；guard 的 `flush` 对 quads 版本改为
 *   “draw 后首次上传前 flush 一次”的智能预刷，连续上传不再重复 flush；
 * - **1.16.x（走 OpenGLv4 时，自动或显式）**：实测模组包 ~1130 次/秒动画纹理上传下，每次 `glFlush()`
 *   触发海量 Zink `vkQueueSubmit` / HVGR `ioctl`，占去 ~65% 帧时间；关闭后帧率由 ~10 升至 ~42 FPS
 *   且未观察到崩溃 → **不同步**（该结论来自带 Sodium/其它 mod 的实测；裸 vanilla 1.16.x 待验）；
 * - **其余 <1.17 版本（如 1.12.2 / 1.8.9 / 1.7.10）** 尚未在 OpenGLv4 下实测 → **保守返回 true**
 *   （需要时可在额外环境变量中手动设 `MEOW_GUARD_SYNC=none`）。
 * 认不出/26.x 及更高版本 → 保守返回 true（同步）。
 */
export function guardNeedsSync(mcVersion: string): boolean {
  // GLv4 兼容白名单按版本表决定同步策略（1.15.x=flush；1.16.x=none）。
  const compat = legacyGlv4CompatPolicy(mcVersion);
  if (compat !== null) {
    return compat.guardSync === 'flush';
  }
  // 其余 legacy（<1.17，含 1.14 及更早）仍保守同步（宁可慢，不可崩）。
  if (isLegacyVersion(mcVersion)) {
    return true;
  }
  const v = parseMcMajorMinor(mcVersion);
  if (v === null) {
    return true;
  }
  return !(v.major === 1 && v.minor <= 21);
}

/** `mcVersion` = 解析后的真 MC 版本号（`MinecraftLauncher.readVersionId()` 产出），**不是实例名**。 */
export function rendererForVersion(mcVersion: string, backend: string): RendererChoice {
  // GL profile 永远按版本判定：<1.17 用固定管线必须 compatibility，≥1.17 用 core。
  // 「后端」覆盖只切换 lib/env，不改变 profile 语义（否则 1.16.5 选 OpenGLv4 会被 core 拒而崩）。
  const legacy = isLegacyVersion(mcVersion);
  const glProfile = legacy ? 'compat' : 'core';
  // auto 在 ≥26.3（及无桌面 GL 设备上的 26.2）解析为 Vulkan；显式选择（含 GL4ES）不改写。
  const effectiveBackend = resolveRendererBackend(mcVersion, backend);
  if (effectiveBackend === RENDERER_BACKEND_VULKAN) {
    // 要求 MC 先试 Vulkan；**GL 侧与 auto 同规则**（同一设备门）：2in1/tablet 用桌面 GL；
    // 无桌面 GL 的设备仅在 GL4ES core 受支持时回退到 GL4ES（1.17–26.1），
    // 26.2+ 没有可用的 GL 回退（26.2 的 GL4ES 启动期 SIGSEGV，≥26.3 的 SDL3 路径也接不上）。
    // 注意：这是 Vulkan 失败后的回退，不是主选。
    if (legacy) {
      return new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, RENDERER_BACKEND_VULKAN, '');
    }
    if (isDesktopGlExpected()) {
      return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, RENDERER_BACKEND_VULKAN, '');
    }
    if (isGl4esCoreSupported(mcVersion)) {
      return new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, RENDERER_BACKEND_VULKAN,
        'MEOW_GL3=1\nMEOW_STRICT_CAPS=1');
    }
    // 26.2+ 无桌面 GL：没有可用 GL 回退；仍给桌面 GL 选择，让 MC 回退到 GlBackend 时明确失败。
    return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, RENDERER_BACKEND_VULKAN, '');
  }
  if (effectiveBackend === RENDERER_BACKEND_GL4ES3 || effectiveBackend === RENDERER_ENV_GL4ES) {
    // 合并后的「GL4ES」档：**按 MC 版本自动分流**。
    //   ≤1.16 / legacy：固定管线，只有 FPE 一条路（ES 无固定管线）→ 不注入 MEOW_GL3。
    //   ≥1.17：走 gl4es fork 的 core 后端（原生 GLES 3.2）—— MEOW_GL3=1 让桥建 ES 3.2 上下文
    //          并把 gl4es 的 glXGetProcAddress 切到 meowcore_*；MEOW_STRICT_CAPS=1 让能力守卫
    //          用"公布 + 可解析"的诚实口径（否则会误判桌面专属入口可用）。
    //   ⚠️ 显式选 GL4ES 不做版本强制改写：26.1 可用；26.2 走同一路径会在启动期 SIGSEGV
    //      （§C19）；≥26.3 在 SDL3/renderpearl 路径不可用（§B11）。自动档已避开 26.2+ 的 GL4ES。
    return legacy
      ? new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, '', '')
      : new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, '',
        'MEOW_GL3=1\nMEOW_STRICT_CAPS=1');
  }
  if (effectiveBackend === RENDERER_ENV) {
    return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, '', '');
  }
  // 自动（推荐）在 <26.3 上的分流（26.2 且无桌面 GL 已在上方解析为 Vulkan）：
  //   1. legacy 且属于 GLv4 兼容版本（当前 1.15.x / 1.16.x；profile 仍为 compat）：
  //      - 2in1 / tablet → 系统桌面 GL（OpenGLv4 compat，靠 GL guard 的 GL_QUADS 兼容路径兜底）
  //      - 其它设备（无桌面 GL，如 phone）→ gl4es FPE
  //   2. 其余 legacy（1.14 及更早）→ gl4es FPE
  //   3. 现代版本（1.17–26.1）：
  //      - 2in1 / tablet → 系统桌面 GL（core）
  //      - 其它设备 → gl4es core（MEOW_GL3）
  //   4. 26.2（仅剩有桌面 GL 的情况）：
  //      - 2in1 / tablet → 系统桌面 GL（core）
  //      （无桌面 GL 的 26.2 已在上方解析为 Vulkan；GL4ES 在 26.2 启动期 SIGSEGV）
  if (legacy) {
    if (isLegacyGlv4CompatVersion(mcVersion) && isDesktopGlExpected()) {
      return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, '', '');
    }
    return new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, '', '');
  }
  if (isDesktopGlExpected()) {
    return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, '', '');
  }
  if (isGl4esCoreSupported(mcVersion)) {
    return new RendererChoice(RENDERER_LIB_GL4ES, RENDERER_ENV_GL4ES, glProfile, '',
      'MEOW_GL3=1\nMEOW_STRICT_CAPS=1');
  }
  // 26.2+ 无桌面 GL：GL4ES 不支持；返回桌面 GL 选择，设备缺 libGLv4 时由启动期明确失败
  // （≥26.3 与无桌面 GL 的 26.2 自动档已在上面解析为 Vulkan，不会到这里）。
  return new RendererChoice(RENDERER_LIB, RENDERER_ENV, glProfile, '', '');
}
