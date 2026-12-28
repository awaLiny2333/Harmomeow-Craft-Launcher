import { common } from '@kit.AbilityKit';
import { BusinessError, commonEventManager, deviceInfo } from '@kit.BasicServicesKit';
import { fileIo } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { buildLaunchArgv, readVersionId } from './MinecraftLauncher';
import { startJvm } from '../state/JvmLauncher';
import { stageClasspathDir } from './ClasspathStager';
import { Account, AccountsTools, ACCOUNT_TYPE_MICROSOFT } from './AccountsTools';
import { readAppGlobalSettings } from './AppSettings';
import { readInstanceSettings, ensureInstanceLogsDir, ensureDirUsable } from './InstanceSettings';
import { MEOW_HOME_DIR, NATIVES_DIR, versionDir, mcRunDir, mcRunLogsFallbackDir } from '../constants/Paths';
import { WINDOW_DEFAULT_W, WINDOW_DEFAULT_H, RENDERER_ENV, RENDERER_ENV_GL4ES } from '../constants/LaunchDefaults';
import { COMMON_EVENT_ACCOUNTS_CHANGED } from '../constants/Constants';
import { rendererForVersion, guardNeedsSync, vulkanBackendRequested, isLegacyGlv4CompatVersion } from './RendererPolicy';
import { resolveVersionByPath } from './VersionResolver';
import { resolveJavaRuntime, JavaChoice } from './JavaPolicy';
import { JavaRuntime } from './JavaRuntime';
import { runtimeStatus } from './JavaEnvScanner';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'GameLauncher';

/**
 * 解析"这一次启动用哪套 JRE"—— **启动路径的唯一解析点**。
 *
 * 为什么单独抽出来：`GameWindow` 必须在**第一次桥调用之前**（= 注入 surface 之前）就知道该用哪个
 * HSP 模块（桥按模块隔离，选错模块后没法改），而 `launchGame` 内部也要同一套结论 ⇒ 两处调同一个函数，
 * 避免"两次解析结果不一致"。纯只读（读实例设置 + 解析版本 json），可重复调用。
 */
export function resolveLaunchRuntime(gameRoot: string, versionId: string,
  jsonPath: string): JavaChoice {
  const instance = readInstanceSettings(gameRoot, versionId);
  const resolved = resolveVersionByPath(jsonPath);
  const mcVersion = resolved !== null ? resolved.mcVersion : readVersionId(jsonPath);
  const loader = resolved !== null ? resolved.loader : '';
  return resolveJavaRuntime(mcVersion, loader, instance.javaEnv);
}

/**
 * 「启动前检查」的结果：**该实例该用哪套 JRE**（与启动链同一处解析，见 `resolveLaunchRuntime`）
 * ＋ **那一套在沙箱里是否就绪**（就绪判据与「Java 环境」区同一处，见 `runtimeStatus`）。
 */
export class LaunchJreStatus {
  /** 该实例实际会用的那套 JRE。 */
  runtime: JavaRuntime;
  /** 该套是否已解压且数据令牌一致。 */
  installed: boolean;
  /** 有数据但令牌不符（旧数据 → 需升级），区别于完全未解压。 */
  needsUpgrade: boolean;
  /** 为什么选这套（JavaPolicy 的**日志用**稳定英文诊断串；进 hilog）。 */
  reasonDiag: string;

  constructor(runtime: JavaRuntime, installed: boolean, needsUpgrade: boolean, reasonDiag: string) {
    this.runtime = runtime;
    this.installed = installed;
    this.needsUpgrade = needsUpgrade;
    this.reasonDiag = reasonDiag;
  }
}

/**
 * **启动前的那一次 JRE 检查** —— 全项目唯一的「能不能启动」JRE 判据。
 *
 * 与旧做法（"任一套解压了就全局放行 + 到处提示"）相反：
 *  - 只认**该实例实际要用的那一套**（`resolveLaunchRuntime` × `JavaPolicy`，即启动链同一处解析）；
 *  - 就绪判据用该套自己的 `readyPath()` + 数据令牌（`runtimeStatus`，即「Java 环境」区同一处判据）；
 *  - 纯只读、可重复调用、**不做任何 UI**（谁决定提示由调用方看着办：主进程启动门据此弹对话框，
 *    `launchGame` 据此兜底拒绝起 JVM）。
 */
export function checkLaunchJre(filesDir: string, gameRoot: string, versionId: string,
  jsonPath: string): LaunchJreStatus {
  const choice = resolveLaunchRuntime(gameRoot, versionId, jsonPath);
  const status = runtimeStatus(filesDir, choice.runtime);
  return new LaunchJreStatus(choice.runtime, status.installed, status.needsUpgrade, choice.reasonDiag);
}

/**
 * 完整启动流程（与游戏窗 UI 解耦）：stage classpath → 校验账户 → 组装 argv → 启动 JVM。
 * 调用方（GameWindow）负责先注入 surface；本函数只做"起 JVM"。
 * 账户为必需前置：无选中账户直接拒绝（绝不静默造号），UI 层已按此门控启动按钮。
 */
/**
 * 日志前**打码凭据**：argv 里会带 `--accessToken <微软 access token>`（账户由 ArkTS 直接组进
 * game 参数），整条打进 hilog 就等于把令牌写进日志。
 * 这里只保留前 4 位，其余以 `(masked)` 代替（保留长度可读性不做，避免泄露长度）。
 */
function maskCredentials(cmd: string): string {
  const key = '--accessToken ';
  let out = cmd;
  let idx = out.indexOf(key);
  while (idx >= 0) {
    const start = idx + key.length;
    const space = out.indexOf(' ', start);
    const end = space < 0 ? out.length : space;
    const token = out.substring(start, end);
    if (token.length > 4) {
      out = out.substring(0, start) + token.substring(0, 4) + '(masked)' + out.substring(end);
    }
    idx = out.indexOf(key, start);
  }
  return out;
}

export async function launchGame(ctx: common.UIAbilityContext, gameRoot: string, jsonPath: string,
  versionId: string, width: number, height: number): Promise<void> {
  const cpDir = stageClasspathDir(ctx, gameRoot, jsonPath, versionId);
  if (cpDir.length === 0) {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'launch abort: classpath stage failed for %{public}s', versionId);
    return;
  }
  // ★staging 目录**按 classpath 形态**物化（见 `ClasspathStager.classpathUsesWildcard`）：
  //  - flat（本版本 `-cp` 是 `<dir>/*`，vanilla / Fabric）：铺**整份声明库**，逐件完整；
  //  - slim（`-cp` 是显式列表：launchwrapper 系 ordered / Forge ≥1.13 与 NeoForge 的 real-tree）：
  //    只铺**随包件 + oshi 补丁件**（下面传的 `classpath`/`classpathDir` 里，slim 形态只用到
  //    `classpathDir` —— 启动路径按绝对路径从它取那几件；`classpath` 通配只在 flat 形态被采用）。
  // 运行目录 = `<cacheDir>/mc-run/<key>-<id>`（与 `mc-cp/` 对等的一级目录，按游戏根分区）⇒ 同名而不同
  // 根的实例不共享 run 目录（java.io.tmpdir / jna.tmpdir / SharedLibraryExtractPath / natives 解压目标；
  // 见 `Paths.gameRootKey`）。
  const runDir = mcRunDir(ctx.cacheDir, gameRoot, versionId);
  for (const d of [runDir, `${runDir}/${NATIVES_DIR}`]) {
    try {
      // 递归：`<cacheDir>/mc-run` 可能尚不存在；非递归 mkdir 会失败并被下面的 catch 吞掉，
      // 结果 java.io.tmpdir / natives 解压目录整场都不存在（启动日志里的 “java.io.tmpdir
      // directory does not exist”）。
      fileIo.mkdirSync(d, true);
    } catch (e) {
      // 已存在则忽略
    }
  }
  // 账户沙箱 home（filesDir 内，可写）。
  const meowHome = `${ctx.filesDir}/${MEOW_HOME_DIR}`;
  // 高级选项覆盖（读应用级 `app-settings.json` 的 global 段，全局唯一）：0/空 = 自动。
  const settings = readAppGlobalSettings(ctx);
  // 必须已选中账户：无账号不允许启动（UI 已门控；此处兜底拒绝，绝不静默造号）。
  const accounts = new AccountsTools(ctx);
  const account: Account | null = accounts.selected();
  if (account === null) {
    hilog.warn(LOG_DOMAIN, LOG_TAG, 'launch abort: no account selected');
    return;
  }
  let launchAccount: Account = account;
  let tokensRefreshed = false;
  if (account.type === ACCOUNT_TYPE_MICROSOFT) {
    // 微软账户：启动前确保 token 新鲜（过期则用 refresh_token 续期）；
    // 续不动 → 与主进程门控一致：中止启动，不拿坏 token 硬启。
    try {
      const fresh = await accounts.ensureMicrosoftFresh(account);
      launchAccount = fresh.account;
      tokensRefreshed = fresh.refreshed;
    } catch (e) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'launch abort: microsoft refresh failed: %{public}s',
        (e as Error).message);
      return;
    }
  }
  if (tokensRefreshed) {
    // 主进程已在开窗前的预检中同步过一次；若本进程又发生了兜底续期（两个进程各有一套
    // AppStorageV2/AccountState），主进程看不到文件变化，需要发跨进程事件让它重读。
    // best-effort：事件失败绝不能反过来让本次续期/启动失败。
    notifyAccountsChanged(ctx);
  }
  // 逐版本设置（隔离 / 渲染后端 / 线程化渲染）从**实例目录内**的 .hmmcraft 文件读
  // （不是 Preferences）：随实例目录跨机迁移，且按"目录 + 实例名"区分，同名实例不串。
  const instance = readInstanceSettings(gameRoot, versionId);
  // 版本隔离（逐版本开关）：隔离时游戏运行目录 = <gameRoot>/versions/<id>，
  // 存档/选项/日志/资源包落版本目录，与其它版本互不干扰；assets/libraries 仍是共享根（不随隔离变）。
  const isolated = instance.isolation;
  const gameDir = isolated ? versionDir(gameRoot, versionId) : gameRoot;
  // 落盘物证统一到**实例**的 `.hmmcraft/logs`（游戏目录 = 进程 cwd 保持干净，铁律：不污染硬盘）：
  // **即使未开隔离也按 `versions/<id>` 归位**（各实例不混、hs_err 不互相覆盖）；建不出目录则退沙箱，
  // 绝不退回游戏目录（否则 JVM 又会把 hs_err 写到 cwd）。见 ensureInstanceLogsDir 的注释。
  let logsDir = ensureInstanceLogsDir(versionDir(gameRoot, versionId));
  if (logsDir.length === 0) {
    // 兜底：实例内 `.hmmcraft/logs` 建不出来时，退到 runDir 内的 `logs-fallback/`（不写游戏目录、不退化到 cwd）。
    logsDir = mcRunLogsFallbackDir(runDir);
    if (!ensureDirUsable(logsDir)) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'fallback logs dir unavailable: %{public}s', logsDir);
      logsDir = '';
    }
  }
  hilog.info(LOG_DOMAIN, LOG_TAG, 'version %{public}s isolation=%{public}s runDir=%{public}s',
    versionId, isolated ? 'on' : 'off', runDir);
  const cpuChip = readCpuChip();
  // 渲染后端按**版本 json 的内部 id**（真 MC 版本号）选：≥26.3 自动档 → Vulkan；
  // 1.17–26.1 自动档 → 桌面 GL（无桌面 GL 设备 gl4es core）；26.2 → 有桌面 GL 走桌面 GL，
  // 无桌面 GL（手机等）自动档 → Vulkan（GL4ES 在 26.2 启动期 SIGSEGV；≥26.2 可选 Vulkan）；
  // 1.15.x/1.16.x 在桌面设备走 GLv4 compat；
  // 其余 ≤1.16 → gl4es/GLES。
  // 注意：versionId 现在是实例名（目录名，玩家可任取），不能拿它判版本。
  const mcVersion = readVersionId(jsonPath);
  const renderer = rendererForVersion(mcVersion, instance.rendererBackend);
  // ★ 本次启动用哪套 JRE：**数据驱动**（JavaPolicy 的「段→约束」表 × JavaRuntime 的「可用套」表），
  // 用户可在实例设置里覆盖（`instance.javaEnv`；auto = 交给策略）。选中的那一套自带
  // home（数据）+ libsDir（el1）+ zipfsPatchDir + bin/java ⇒ **不可能**出现"数据用 A、el1 用 B"。
  // 同一解析也用于 `GameWindow` 选桥（`resolveLaunchRuntime`）⇒ 选桥与启动参数**同源**。
  // 日志自证（排查"这台实例为什么用了 8 而不是 26"时先看这一行）：
  const jre = checkLaunchJre(ctx.filesDir, gameRoot, versionId, jsonPath);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'JRE for %{public}s: %{public}s (%{public}s)',
    versionId, jre.runtime.id, jre.reasonDiag);
  // 【兜底数据门】主进程启动门（`launchInMainProcess`）已按**同一判据**放行过；但数据可能在
  // 放行后被删/改，`launchGame` 也可能被别的入口直接调用 ⇒ 这里再判一次，缺数据绝不硬起
  // （`startJvm` 只自检 el1 的 `libjli.so`，管不到 java.home 的数据）。
  if (!jre.installed) {
    hilog.error(LOG_DOMAIN, LOG_TAG,
      'launch abort: JRE %{public}s not ready for %{public}s (needsUpgrade=%{public}s)',
      jre.runtime.id, versionId, jre.needsUpgrade ? 'yes' : 'no');
    return;
  }
  // 【F75 env-cleanup】生效为 Vulkan（显式选 Vulkan，或 auto 在 ≥26.3 解析成 Vulkan）时，
  // 只需带上游戏参数 `--graphicsBackend vulkan`；"选哪个 Vulkan 库"由 MinecraftLauncher 的
  // `-Dorg.lwjgl.vulkan.libname` 承载（Vulkan = shim，否则 = no-vulkan 占位库）。因此这里
  // **不再注入 MEOW_VK_SHIM**：shim 一经加载即默认挂钩；需要纯透传时由用户「额外渲染环境变量」
  // 显式写 `MEOW_VK_SHIM=0`。
  const vulkanBackendSelected = vulkanBackendRequested(mcVersion, instance.rendererBackend);
  // jdk.zipfs 补丁目录（随包 JRE 数据里的 lib/patch/jdk.zipfs）：**存在才**加 `--patch-module`，
  // 否则 JVM 初始化即失败。见 MinecraftLauncher.LaunchOptions.zipfsPatchDir 与 tools/jre26/。
  let zipfsPatchDir = '';
  try {
    const patchDir = jre.runtime.zipfsPatchDir(ctx.filesDir);
    if (fileIo.accessSync(patchDir)) {
      zipfsPatchDir = patchDir;
    }
  } catch (e) {
    zipfsPatchDir = '';
  }
  const argv = buildLaunchArgv({
    gameRoot: gameRoot,
    gameDir: gameDir,
    jsonPath: jsonPath,
    versionId: versionId,
    classpath: `${cpDir}/*`,
    classpathDir: cpDir,
    runDir: runDir,
    nativeLibsDir: jre.runtime.libsDir(ctx.bundleCodeDir), // 选中那套 JRE 的 el1（隔离命名空间）
    craftLibsDir: jre.runtime.libsDir(ctx.bundleCodeDir), // 桥已并入同一个 HSP
    // 账户信息由 ArkTS 直接组进 game 参数 ⇒ 三件套必须传真值。
    authUuid: launchAccount.uuid,
    authAccessToken: launchAccount.accessToken !== undefined ? launchAccount.accessToken : '',
    authXuid: launchAccount.xuid !== undefined ? launchAccount.xuid : '',
    meowHomeDir: meowHome,
    width: width > 0 ? width : WINDOW_DEFAULT_W,
    height: height > 0 ? height : WINDOW_DEFAULT_H,
    activeProcessorCount: settings.cpuCount,
    maxHeapMb: settings.maxHeapMb,
    playerName: launchAccount.name,
    cpuChip: cpuChip,
    rendererLib: renderer.lib,
    // 选了 Vulkan 档时才让 MC 去试（26.2+ 才认这个游戏参数；失败仍回退 GL）。见 RendererPolicy。
    graphicsBackend: vulkanBackendSelected ? renderer.graphicsBackend : undefined,
    jvmArgs: settings.jvmArgs,
    zipfsPatchDir: zipfsPatchDir,
    logsDir: logsDir,
    // 当前 JRE 主版本：喂 MinecraftLauncher「随包 ASM 覆盖」判定（ModLauncher ≥10 且声明 ASM
    // 读不懂**这套 JRE** 的 class 文件时，把 ASM 指向随包 9.9.1）。与选 JRE 同源（jre.runtime）。
    jreMajor: jre.runtime.javaMajor,
  });
  if (argv.length === 0) {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'launch abort: empty argv for %{public}s', versionId);
    return;
  }
  const java = jre.runtime.javaBin(ctx.filesDir);
  const fullCmd = [java, ...argv].join(' ');
  // 先打码再截断；两处长度基准都必须是**打码后**的字符串（否则 token 越长、尾部日志越短，
  // 真 JWT 那种数百字符的 token 会让 CMD_TAIL 变成空串——独立复核发现）。
  const maskedCmd = maskCredentials(fullCmd);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'CMD: %{public}s', maskedCmd.substring(0, 3000));
  hilog.info(LOG_DOMAIN, LOG_TAG, 'CMD_TAIL: %{public}s',
    maskedCmd.substring(Math.max(0, maskedCmd.length - 800)));
  // 线程化渲染（glthread）：**逐版本开关（默认开，可在「编辑版本」里关）**。
  // ★2026-09-26：对**桌面 GL（OpenGLv4）**与 **GL4ES**（core/FPE）**都生效**。更正历史口径——
  // GL4ES 的 GLES 后端同样是 Mesa（`libGLESv3.so`→`libgallium-25.0.1.so`→Zink→Vulkan→Maleoon），
  // 故 `GALLIUM_THREAD` 对 GL4ES 路径同样有效：实测 GL4ES(core) MC 1.20.6 由 **50–60 → 90 FPS**。
  // 拼在用户「额外渲染环境变量」**之前** → 用户可显式覆盖。
  const glthread = instance.glThreadEnabled
    && (renderer.env === RENDERER_ENV || renderer.env === RENDERER_ENV_GL4ES);
  // Mesa glthread 的 tc_texture_subdata staging 竞态/越界读**只对 26.x 实测会崩**；1.16.x（实测模组包）
  // 与 1.17–1.21.x 实测免同步（尤其 1.21.10 主菜单 ~2800 次/秒的小图上传会被「每次同步」拖垮）→
  // 关掉守卫同步（守卫退化为纯透传，glthread 收益照拿）。1.15.x 实测 none 时方块/动物图集贴图大面积
  // 错乱 → 需要同步；guard 的 flush 对 quads 版本用智能预刷（draw 后首次上传前 flush 一次），避免每张
  // 精灵一次 flush 的 ~10 FPS。策略表见 RendererPolicy；1.16.x 裸 vanilla 仍待验。见 notes glthread-GL-guard-方案.md §2。
  // ⚠️ 随包 **GL guard 只挂在桌面 GL 路径**；GL4ES 路径无 guard ⇒ 该行对它是 no-op（无消费者）。
  const guardSyncNone = glthread && renderer.env === RENDERER_ENV && !guardNeedsSync(mcVersion);
  const userRenderEnv = settings.renderEnv;
  // 仅 legacy GLv4 compat + 桌面 GL + compat 时注入 QUADS；日志用它区分 smart flush 与 per-upload flush。
  const quadsInjected = isLegacyGlv4CompatVersion(mcVersion)
    && renderer.env === RENDERER_ENV && renderer.glProfile === 'compat';
  // 仅当实例当前真的激活了 Iris 光影包时，才让 guard 默认启用 GLv4 清屏 skip/defer：
  // 原版/无光影没有可跳过清屏（1.16/1.15 实测 skipped=0），默认开启只会多出上传包装与
  // 状态机开销。显式 MEOW_SKIP_REDUNDANT_CLEAR=1 仍可在 vanilla 上强制 opt-in。
  const perfDefault = quadsInjected && hasActiveShaderpack(gameDir);
  // ★能力屏蔽（通用接口，2026-09-16）：**一份策略 → 两个执行点**。
  // 策略是运行时数据：内置默认（见下），或用户在「额外渲染环境变量」里显式给的
  // `MEOW_MASK_EXTENSIONS=GL_A,GL_B`（用户优先；显式写空 = 关闭屏蔽）。
  //   · Mesa 层  `MESA_EXTENSION_OVERRIDE=-GL_A -GL_B` —— 进程级；决定驱动是否真去创建该能力。
  //   · LWJGL 层 `MEOW_MASK_EXTENSIONS=GL_A,GL_B` —— LWJGL 的能力构造器读它（见
  //     `tools/lwjgl/deltas/overlay/org/lwjgl/opengl/RendererInit.java` 的 filterCapabilities，
  //     由 `gen_glcap.py` 第 5 条改写注入到 `GLCapabilities`）⇒ 模组读到的就是"没有该能力"。
  // 为什么两层都要：**LWJGL 层**让模组走它**设计好的**降级路径（不依赖它捕获异常）；**Mesa 层**保证
  // 任何绕过 LWJGL 直接查 GL 的消费者也拿不到那条会崩的创建路径（只会得到干净的 GL 错误）。
  // 内置默认：现代渲染路径 + 芯片含 Kirin ⇒ 屏蔽 `GL_ARB_compute_shader`（本机 Maleoon 的 Bisheng
  // 编译器在编译**合法** compute SPIR-V 时空指针崩，4 次复现；见 notes
  // `20-design/render/gl-common/1.21.1崩溃-两条链与随包规避-方案.md` §1）。代价 = 本机丢掉 GPU 驱动渲染（纯性能损失）。
  // ⚠️ 实测依据与机制更正（2026-09-16，3/3 复现）：**GL 层**（guard 过滤扩展表）到不了 LWJGL ✗；
  // **Mesa 层**有效 ✓，但它只是把"驱动崩溃"变成"干净的 GL 错误"——LWJGL 的能力集**仍看得到**该扩展，
  // Flywheel 照常去编译 compute 程序，全靠它自己捕获失败后退回 instancing（`fell back from …`）。
  // ⇒ 只做 Mesa 层等于**依赖模组的错误处理**；LWJGL 层那一半才让"门槛真的为假"。两层合起来才完备。
  // 拼接在用户 env **之前** ⇒ 用户可显式覆盖 ✓。
  const defaultMask: string[] = (/Kirin/i.test(cpuChip) && renderer.env === RENDERER_ENV)
    // ★只屏蔽 compute 这一个能力。2026-09-16 曾临时把 `OpenGL46` 也写进来（因为 Flywheel 的
    // `GlCompat.isIndirectSupported()` 有 `if (CAPABILITIES.OpenGL46) return true;` 版本组直通），
    // 但那是**治标**：真正的病根是我们 overlay 曾删掉官方 234 处
    // `if (!ext.contains("...")) return false;` 守卫，导致版本组/扩展在 Mesa 派发表上"恒真" ✗。
    // 根因已修（`gen_glcap.py` 第 2 条改为**运行时条件守卫** + `RendererInit.strictCapabilities()`：
    // 现代路径保留守卫 ⇒ 版本组诚实；gl4es 兼容上下文才放行）⇒ 这里不再需要钉假版本组 ✓。
    // ★逐版本开关「**屏蔽** GL_ARB_compute_shader」（默认**开** = 屏蔽该能力，与 `MEOW_MASK_EXTENSIONS`
    //   的"设/不设"对齐）：用户关掉 = 不屏蔽 ⇒ 模组可用 compute，但本机驱动不稳**可能直接崩** ⇒ 知情承担。
    //   ⚠️ 它只决定**默认清单**：用户若在「额外渲染环境变量」写了 `MEOW_MASK_EXTENSIONS`，下一行会**整份
    //   覆盖**它 ⇒ 开关**影响不到**用户在 env 区设置的任何屏蔽 ✓。将来若默认清单里还有别的能力，
    //   这里要改成"只去掉 compute"（别整体置空 ✗）。
    ? (instance.computeShaderMasked ? ['GL_ARB_compute_shader'] : []) : [];
  // ⚠️ 若将来某设备又出现"门控绕过了本清单"，可在「额外渲染环境变量」里写
  // `MEOW_MASK_EXTENSIONS=GL_X,OpenGL46` 临时兜底（无需重编）✓。
  const maskOverride = parseMaskOverride(userRenderEnv);
  const capMask = maskOverride === null ? defaultMask : maskOverride;
  // Mesa 只认 `GL_*` 扩展名；版本组（`OpenGLxx`）不进 `MESA_EXTENSION_OVERRIDE`。
  const mesaMask = capMask.filter((n: string) => n.startsWith('GL_'));
  const maskEnv = capMask.length > 0
    ? (mesaMask.length > 0
      ? `MESA_EXTENSION_OVERRIDE=${mesaMask.map((n: string) => `-${n}`).join(' ')}\n`
      : '')
      + `MEOW_MASK_EXTENSIONS=${capMask.join(',')}`
    : '';
  const renderEnv = `GALLIUM_THREAD=${glthread ? '1' : '0'}`
    + (guardSyncNone ? '\nMEOW_GUARD_SYNC=none' : '')
    // legacy GLv4 兼容版本（1.15.x/1.16.x）的 GL_QUADS 规避 Zink 四边形错绘（含 Sodium 的
    // shader multi/MDI 路径，见 meowglquads.h）。版本范围只由 RendererPolicy 决定；这里传布尔开关，
    // native guard 不再解析版本号。用户可在额外环境变量中用 MEOW_GL_QUADS=0 关闭。
    + (quadsInjected ? '\nMEOW_GL_QUADS=1' : '')
    + (perfDefault ? '\nMEOW_GL_PERF_DEFAULT=1' : '')
    + (maskEnv.length > 0 ? `\n${maskEnv}` : '')
    + (renderer.extraEnv.length > 0 ? `\n${renderer.extraEnv}` : '')
    // 【F75 env-cleanup】不再注入 MEOW_VK_SHIM：选 Vulkan 由 libname 承载；逃生口仍是用户
    // 「额外渲染环境变量」里的 `MEOW_VK_SHIM=0`（显式写空同理 = 纯透传）。
    + `\n${userRenderEnv}`;
  // 用户「额外渲染环境变量」里若**显式**写 none，会让守卫对"本需要同步的版本"也纯透传（fail-open）——
  // 不改用户语义（用户优先），但记一条 WARN 便于实机排障（见 notes 00-current/运行时环境变量.md 回滚阶梯）。
  if (glthread && renderer.env === RENDERER_ENV && guardNeedsSync(mcVersion)
    && userForcedGuardSyncNone(userRenderEnv)) {
    hilog.warn(LOG_DOMAIN, LOG_TAG,
      'extra render env forces MEOW_GUARD_SYNC=none on a version that needs the guard sync (texture-staging/corruption risk)');
  }
  const guardSyncLog = renderer.env === RENDERER_ENV
    ? (guardSyncNone ? 'none(auto)' : (quadsInjected ? 'flush(smart)' : 'per-call'))
    : '-';
  hilog.info(LOG_DOMAIN, LOG_TAG,
    'glthread=%{public}s guardSync=%{public}s renderer=%{public}s capMask=%{public}s computeShader=%{public}s perfDefault=%{public}s',
    glthread ? 'on' : 'off',
    guardSyncLog, renderer.env,
    capMask.length > 0 ? `on(${capMask.join(',')})` : 'off',
    instance.computeShaderMasked ? 'on(default)' : 'off(user)',
    perfDefault ? 'on' : 'off');
  await startJvm(ctx, [java, ...argv], jre.runtime, renderer.lib, renderer.env, renderer.glProfile,
    renderEnv);
}

/**
 * 实例当前是否激活了 Iris 光影包：读 `<gameDir>/config/iris.properties`，
 * 要求 `enableShaders` 未显式关、`shaderPack` 非空且包文件/目录存在于
 * `<gameDir>/shaderpacks/`（启发式，不验证 Iris 是否真的加载成功）。只读、失败按未激活处理。
 * 只用于决定是否注入 `MEOW_GL_PERF_DEFAULT=1`；不改变 Iris 自身配置。
 */
function hasActiveShaderpack(gameDir: string): boolean {
  try {
    const cfgPath = `${gameDir}/config/iris.properties`;
    if (!fileIo.accessSync(cfgPath)) return false;
    const text = fileIo.readTextSync(cfgPath);
    let enabled = true;
    let pack = '';
    for (const line of text.split(/\r?\n/)) {
      const s = line.trim();
      if (s.length === 0 || s.startsWith('#') || s.startsWith('!')) continue;
      const eq = s.indexOf('=');
      if (eq < 0) continue;
      const key = s.substring(0, eq).trim();
      const val = s.substring(eq + 1).trim();
      if (key === 'enableShaders') enabled = val.toLowerCase() !== 'false';
      else if (key === 'shaderPack') pack = val;
    }
    if (!enabled || pack.length === 0) return false;
    const lower = pack.toLowerCase();
    if (lower === '(internal)' || lower === 'off' || lower === 'none') return false;
    const packPath = `${gameDir}/shaderpacks/${pack}`;
    return fileIo.accessSync(packPath) || fileIo.accessSync(`${packPath}.zip`);
  } catch (e) {
    return false;
  }
}

/** 用户「额外渲染环境变量」里是否要求 `MEOW_GUARD_SYNC=none`（格式 `K=V`，换行或 `;` 分隔；容忍 `=` 两侧空格）。 */
function userForcedGuardSyncNone(env: string): boolean {
  for (const part of env.split(/[\n;]/)) {
    const kv = part.trim().split('=');
    if (kv.length === 2 && kv[0].trim() === 'MEOW_GUARD_SYNC' && kv[1].trim() === 'none') {
      return true;
    }
  }
  return false;
}

/** 读用户「额外渲染环境变量」里的 `MEOW_MASK_EXTENSIONS`（**最后一个生效**，与 native `setenv(…,1)`
 *  的覆盖语义一致）。返回 `null` = 用户没写（用内置默认）；返回 `[]` = 用户显式写空（关闭屏蔽）。 */
function parseMaskOverride(env: string): string[] | null {
  let result: string[] | null = null;
  for (const part of env.split(/[\n\r;]+/)) {
    const kv = part.trim().split('=');
    if (kv.length < 2 || kv[0].trim() !== 'MEOW_MASK_EXTENSIONS') {
      continue;
    }
    result = kv.slice(1).join('=').split(/[\s,]+/).filter((n: string) => n.length > 0);
  }
  return result;
}

/** 读取设备 CPU 芯片型号（deviceInfo.chipType，API 21+）；失败/空返回空串。 */
function readCpuChip(): string {
  try {
    const chip: string = deviceInfo.chipType;
    hilog.info(LOG_DOMAIN, LOG_TAG, 'device chipType=%{public}s', chip.length > 0 ? chip : '(empty)');
    return chip;
  } catch (e) {
    hilog.warn(LOG_DOMAIN, LOG_TAG, 'chipType unavailable: %{public}s', (e as Error).message);
    return '';
  }
}

/**
 * 通知主进程：本（:game）进程刚在启动前续期并写回 accounts.json，请重新装载 AccountState。
 * 事件只发给本应用；负载为空（token 不离开账户文件）。事件是 UI 同步的 best-effort 通道：
 * 发布失败只告警，不影响游戏启动（主进程下次启动预检/卡片重挂载还会以磁盘为准 reload）。
 */
function notifyAccountsChanged(ctx: common.UIAbilityContext): void {
  try {
    const data: commonEventManager.CommonEventPublishData = {
      bundleName: ctx.abilityInfo.bundleName,
    };
    commonEventManager.publish(COMMON_EVENT_ACCOUNTS_CHANGED, data, (err: BusinessError) => {
      if (err) {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'accounts-changed event publish failed: %{public}s',
          JSON.stringify(err));
      }
    });
  } catch (e) {
    hilog.warn(LOG_DOMAIN, LOG_TAG, 'accounts-changed event publish failed: %{public}s',
      (e as Error).message);
  }
}
