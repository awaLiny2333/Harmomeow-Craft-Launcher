import { common } from '@kit.AbilityKit';
import { fileIo } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { LOADER_UPDATE_STAGING_PREFIX, versionDir, versionJarPath, versionJsonPath } from '../constants/Paths';
import { LOADER_FABRIC, LOADER_FORGE, LOADER_NEO_FORGE } from './VersionResolver';
import {
  ArgumentsJson, ForgeInstallerUnavailableError, LibraryJson, PatchJson, RemoteVersion, VersionJson,
  PHASE_PROCESS, PHASE_WRITE, cleanupStagingInstances, concatArgs, concatLibs, fetchFabricLoaders,
  fetchForgeVersions, fetchManifest, installForgeVersion, installNeoForgeVersion, isValidInstanceName,
  mergeLibsByCoordinate, removeStagingInstance, updateFabricVersion
} from './VersionInstaller';
import { fetchNeoForgeVersions } from './NeoForgeVersionList';
import { commitManifestText } from './ManifestFile';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'LoaderUpdate';

/** 更新进度阶段（UI 文案分支；Fabric 只用 META/DOWNLOAD，Forge/NeoForge 还走 PROCESS/WRITE）。 */
export const LOADER_UPDATE_PHASE_IDLE: number = 0;
export const LOADER_UPDATE_PHASE_META: number = 1;
export const LOADER_UPDATE_PHASE_DOWNLOAD: number = 2;
export const LOADER_UPDATE_PHASE_PROCESS: number = 3;
export const LOADER_UPDATE_PHASE_WRITE: number = 4;

/** 可选加载器版本（统一 Fabric / Forge / NeoForge 列表项）。 */
export interface LoaderUpdateTarget {
  version: string;
  /** Fabric meta 的稳定标记；Forge/NeoForge 列表无此概念（false）。 */
  stable: boolean;
}

/** 一次加载器更新的输入（所有路径/源显式传入，数据层不读全局设置）。 */
export interface ModdedLoaderUpdateRequest {
  ctx: common.UIAbilityContext;
  gameRoot: string;
  /** 游戏目录的 Picker URI（Forge/NeoForge processor 载体需要）。 */
  gameRootUri: string;
  instanceId: string;
  /** fabric / forge / neoforge（由 `ModdedInstanceInfo.loader` 判定）。 */
  loader: string;
  mcVersion: string;
  targetVersion: string;
  fabricSource: string;
  forgeSource: string;
  neoForgeSource: string;
  /** 拉取 vanilla 版本清单用的版本源（下载设置里的版本源）。 */
  versionSource: string;
  cacheDir: string;
  /** 工具 JVM 用的 JRE id（仅 Forge ≥1.13 / NeoForge 需要；由 UI 按与安装/启动同源解析）。 */
  jreId: string;
  concurrency: number;
}

/** 更新过程回调（与安装器同形，供 UI 显示阶段/计数/当前项/字节）。 */
export interface LoaderUpdateCallbacks {
  onPhase: (phase: number) => void;
  onCount: (done: number, total: number) => void;
  onCurrent: (label: string) => void;
  onBytes: (done: number, total: number) => void;
}

/**
 * 拉取当前加载器可更新的版本列表。
 * 源与安装同源：Fabric→fabricSource，Forge→forgeSource，NeoForge→neoForgeSource。
 * 列表为空且存在失败摘要时抛错（区分「拉取失败」与「该 MC 版本没有可用版本」）。
 */
export async function fetchLoaderUpdateTargets(loader: string, mcVersion: string,
  fabricSource: string, forgeSource: string, neoForgeSource: string): Promise<LoaderUpdateTarget[]> {
  if (loader === LOADER_FABRIC) {
    const list = await fetchFabricLoaders(mcVersion, fabricSource);
    const out: LoaderUpdateTarget[] = [];
    for (const v of list) {
      out.push({ version: v.version, stable: v.stable });
    }
    return out;
  }
  if (loader === LOADER_FORGE) {
    const result = await fetchForgeVersions(mcVersion, forgeSource);
    if (result.versions.length === 0 && result.errors.length > 0) {
      throw new Error(result.errors);
    }
    const out: LoaderUpdateTarget[] = [];
    for (const v of result.versions) {
      out.push({ version: v, stable: false });
    }
    return out;
  }
  if (loader === LOADER_NEO_FORGE) {
    const result = await fetchNeoForgeVersions(mcVersion, neoForgeSource);
    if (result.versions.length === 0 && result.errors.length > 0) {
      throw new Error(result.errors);
    }
    const out: LoaderUpdateTarget[] = [];
    for (const v of result.versions) {
      out.push({ version: v.loaderVersion, stable: false });
    }
    return out;
  }
  return [];
}

/**
 * 应用内更新加载器：只替换 loader 组件补丁，保留原版补丁、其它补丁、模组/存档/设置。
 *
 * - Fabric：直接替换 fabric 补丁（`updateFabricVersion`，只下新 loader 库）。
 * - Forge / NeoForge：参照 HMCL `UpdateInstallerWizardProvider` 的组件更新语义——
 *   用安装链把目标加载器装到**临时暂存实例**（复用现有 Forge/NeoForge 安装与 processor 链，
 *   不重写第二条安装实现），成功后把新 loader 补丁回植到原清单并重建顶层启动字段，
 *   原子替换原清单，再删除暂存实例；失败只清暂存、原实例不动。
 */
export async function updateModdedLoader(req: ModdedLoaderUpdateRequest,
  cb: LoaderUpdateCallbacks): Promise<void> {
  hilog.info(LOG_DOMAIN, LOG_TAG,
    'loader update start: instance=%{public}s loader=%{public}s target=%{public}s',
    req.instanceId, req.loader, req.targetVersion);
  try {
    cb.onPhase(LOADER_UPDATE_PHASE_META);
    if (req.loader === LOADER_FABRIC) {
      await updateFabricVersion(req.gameRoot, req.instanceId, req.mcVersion, req.targetVersion, req.fabricSource,
        (done: number, total: number) => {
          cb.onPhase(LOADER_UPDATE_PHASE_DOWNLOAD);
          cb.onCount(done, total);
        },
        cb.onCurrent, cb.onBytes, req.concurrency);
      hilog.info(LOG_DOMAIN, LOG_TAG,
        'loader update done: instance=%{public}s loader=fabric target=%{public}s',
        req.instanceId, req.targetVersion);
      return;
    }
    if (req.loader === LOADER_FORGE || req.loader === LOADER_NEO_FORGE) {
      await updateForgeNeoLoader(req, cb, req.loader === LOADER_NEO_FORGE);
      return;
    }
    throw new Error('loader update unsupported');
  } catch (e) {
    const msg = (e as Error).message ?? '';
    hilog.error(LOG_DOMAIN, LOG_TAG,
      'loader update failed: instance=%{public}s loader=%{public}s target=%{public}s error=%{public}s',
      req.instanceId, req.loader, req.targetVersion, msg);
    throw e as Error;
  }
}

async function updateForgeNeoLoader(req: ModdedLoaderUpdateRequest, cb: LoaderUpdateCallbacks,
  neo: boolean): Promise<void> {
  const loaderId = neo ? 'neoforge' : 'forge';
  const jsonPath = versionJsonPath(req.gameRoot, req.instanceId);
  let originalText = '';
  let original: VersionJson = {};
  try {
    originalText = fileIo.readTextSync(jsonPath);
    original = JSON.parse(originalText) as VersionJson;
  } catch {
    throw new Error('manifest-read-failed');
  }
  const patches: PatchJson[] = Array.isArray(original.patches) ? original.patches : [];
  let oldVersion = '';
  let hasLoaderPatch = false;
  for (const p of patches) {
    if (p !== null && p !== undefined && p.id === loaderId) {
      hasLoaderPatch = true;
      oldVersion = p.version ?? '';
      break;
    }
  }
  if (!hasLoaderPatch) {
    throw new Error(`not a patch-form ${loaderId} instance`);
  }

  // vanilla 版本清单（下载设置里的版本源）：安装链需要 RemoteVersion 的 json url。
  const vanillaList = await fetchManifest(req.versionSource);
  const gameRemote = vanillaList.find((v: RemoteVersion) => v.id === req.mcVersion);
  if (gameRemote === undefined) {
    throw new Error(`vanilla version not found: ${req.mcVersion}`);
  }

  // 清理崩溃/中断残留的暂存实例（仅 loader-update-* 前缀；正常更新窗口内不会有其它更新在跑）。
  cleanupStagingInstances(req.gameRoot);
  const tempName = makeStagingName(req.gameRoot, neo);
  const tempDir = versionDir(req.gameRoot, tempName);
  const cleanup = (): void => {
    try {
      removeStagingInstance(req.gameRoot, tempName);
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'staging cleanup failed: path=%{public}s error=%{public}s',
        tempDir, (e as Error).message ?? '');
    }
  };
  hilog.info(LOG_DOMAIN, LOG_TAG,
    'loader update staging: instance=%{public}s loader=%{public}s old=%{public}s target=%{public}s staging=%{public}s',
    req.instanceId, loaderId, oldVersion, req.targetVersion, tempName);

  try {
    // 复用已下载的原版 client jar 作为暂存实例的 <名>.jar（大小/校验仍由下载层把关），减少重复下载。
    const existingJar = versionJarPath(req.gameRoot, req.instanceId);
    const stagingJar = versionJarPath(req.gameRoot, tempName);
    try {
      if (fileIo.accessSync(existingJar)) {
        fileIo.mkdirSync(tempDir, true);
        fileIo.copyFileSync(existingJar, stagingJar);
      }
    } catch {
      // 复用失败不影响正确性：安装链会按需重新下载
    }

    const onInstallPhase = (phase: number): void => {
      if (phase === PHASE_PROCESS) {
        cb.onPhase(LOADER_UPDATE_PHASE_PROCESS);
      } else if (phase === PHASE_WRITE) {
        cb.onPhase(LOADER_UPDATE_PHASE_WRITE);
      } else {
        cb.onPhase(LOADER_UPDATE_PHASE_DOWNLOAD);
      }
    };
    // 安装链按自身 loaderSource 下 installer / 库 / 资源；版本清单/原版文件同源。
    try {
      if (neo) {
        await installNeoForgeVersion(req.ctx, req.gameRoot, req.gameRootUri, gameRemote, req.targetVersion,
          tempName, req.neoForgeSource, req.cacheDir, req.jreId,
          onInstallPhase, cb.onCount, cb.onCurrent, cb.onBytes, req.concurrency);
      } else {
        await installForgeVersion(req.ctx, req.gameRoot, req.gameRootUri, gameRemote, req.targetVersion,
          tempName, req.forgeSource, req.cacheDir, req.jreId,
          onInstallPhase, cb.onCount, cb.onCurrent, cb.onBytes, req.concurrency);
      }
    } catch (e) {
      if (!neo && e instanceof ForgeInstallerUnavailableError) {
        hilog.warn(LOG_DOMAIN, LOG_TAG,
          'forge installer unavailable during update: instance=%{public}s target=%{public}s build=%{public}s',
          req.instanceId, req.targetVersion, e.buildId);
        throw new Error('forge-no-installer');
      }
      throw e as Error;
    }

    // 从安装好的暂存清单取新 loader 补丁，回植到原清单（原清单在更新期间被外部改动则放弃）。
    const tempText = fileIo.readTextSync(versionJsonPath(req.gameRoot, tempName));
    const tempManifest = JSON.parse(tempText) as VersionJson;
    const tempPatches: PatchJson[] = Array.isArray(tempManifest.patches) ? tempManifest.patches : [];
    const newPatch = tempPatches.find((p: PatchJson) => p !== null && p !== undefined && p.id === loaderId);
    if (newPatch === undefined) {
      throw new Error(`updated ${loaderId} patch missing from staged manifest`);
    }
    if (newPatch.version !== req.targetVersion) {
      hilog.warn(LOG_DOMAIN, LOG_TAG,
        'staged loader version mismatch: instance=%{public}s loader=%{public}s expected=%{public}s actual=%{public}s',
        req.instanceId, loaderId, req.targetVersion, newPatch.version ?? '');
      throw new Error('target-mismatch');
    }
    if (!Array.isArray(newPatch.libraries)) {
      throw new Error(`staged ${loaderId} patch has no libraries`);
    }
    let currentText = '';
    try {
      currentText = fileIo.readTextSync(jsonPath);
    } catch {
      throw new Error('manifest-read-failed');
    }
    if (currentText !== originalText) {
      throw new Error('manifest-changed');
    }
    cb.onPhase(LOADER_UPDATE_PHASE_WRITE);
    // 顶层启动字段（libraries/mainClass/arguments/minecraftArguments）由全部 patches 重建：
    // 与 HMCL addPatch+reconstructByPatches 语义一致，避免额外补丁（OptiFine 等）下顶层残留旧 loader 参数，
    // 也避免增量减库在「旧 loader 遮蔽原版/其它补丁坐标、新 loader 不再声明」时丢库。
    // 非启动元数据（time/releaseTime/logging/javaVersion/assets/downloads 等）保留原值。
    const next = replaceLoaderPatch(original, loaderId, newPatch, !neo);
    commitManifestText(jsonPath, originalText, JSON.stringify(next));
    hilog.info(LOG_DOMAIN, LOG_TAG,
      'loader update committed: instance=%{public}s loader=%{public}s old=%{public}s new=%{public}s',
      req.instanceId, loaderId, oldVersion, req.targetVersion);
  } finally {
    cleanup();
  }
}

/** 生成短小、合法、唯一的暂存实例名（保留 `loader-update-` 前缀；不含原实例名，避免长度/字符问题）。 */
function makeStagingName(gameRoot: string, neo: boolean): string {
  const base = `${LOADER_UPDATE_STAGING_PREFIX}${neo ? 'neoforge' : 'forge'}`;
  const stamp = Date.now().toString(36);
  let name = `${base}-${stamp}`;
  let suffix = 0;
  while (stagingDirExists(gameRoot, name)) {
    suffix++;
    name = `${base}-${stamp}-${suffix}`;
  }
  if (!isValidInstanceName(name)) {
    throw new Error('stage-name-failed');
  }
  return name;
}

function stagingDirExists(gameRoot: string, name: string): boolean {
  try {
    return fileIo.accessSync(versionDir(gameRoot, name));
  } catch {
    return false;
  }
}

/**
 * 替换清单中的 loader 补丁并重建顶层启动字段（对齐 HMCL `removeComponent` + `addPatch` + `reconstructByPatches`）。
 *
 * 仅替换 loader 一个组件：其它补丁原样保留；顶层 `libraries` / `mainClass` / `arguments` /
 * `minecraftArguments` 由全部 patches 按 priority 升序折叠重算：
 * - Forge：逐补丁 `mergeLibsByCoordinate(patch, eff)`（高优先整份在前、按坐标去重，同 composeForgeManifest）；
 * - NeoForge：逐补丁 `concatLibs(eff, patch)`（game ++ 更高优先补丁，同 composeNeoForgeManifest）；
 * - arguments 追加；mainClass / minecraftArguments 后应用的非空补丁覆盖；
 * - 旧 loader 曾遮蔽的原版/其它补丁库会按 patches 重新出现（不再依赖顶层相减）。
 *
 * 兼容例外：若存在额外补丁且原顶层是 **legacy 扁平参数**（`minecraftArguments` 非空，如 1.12.2
 * Forge+OptiFine 顶层带 `FMLTweaker + OptiFineForgeTweaker`），保留原顶层 `minecraftArguments` 与
 * `arguments`——这类额外 tweaker 组合不在 patches 里可无损重建，且 legacy 的 loader 版本不编码在
 * 这些参数中；现代 Forge（1.13+）/ NeoForge 仍按 patches 重建（带 `--fml.forgeVersion` 等版本参数）。
 * 非启动元数据（time/releaseTime/logging/javaVersion/assets/downloads 等）保留原值。
 */
function replaceLoaderPatch(original: VersionJson, loaderId: string,
  newPatch: PatchJson, dedupeLibraries: boolean): VersionJson {
  const out = JSON.parse(JSON.stringify(original)) as VersionJson;
  const oldPatches: PatchJson[] = Array.isArray(original.patches) ? original.patches : [];
  let hasExtraPatches = false;
  const nextPatches: PatchJson[] = [];
  for (const p of oldPatches) {
    if (p === null || p === undefined) {
      continue;
    }
    if (p.id === loaderId) {
      continue;
    }
    if (p.id !== 'game') {
      hasExtraPatches = true;
    }
    nextPatches.push(p);
  }
  nextPatches.push(newPatch);
  out.patches = nextPatches;

  const launch = reconstructLaunchFields(nextPatches, dedupeLibraries);
  out.libraries = launch.libraries;
  if (launch.mainClass.length > 0) {
    out.mainClass = launch.mainClass;
  }
  const legacyFlatArgs = original.minecraftArguments !== undefined && original.minecraftArguments.length > 0;
  if (hasExtraPatches && legacyFlatArgs) {
    out.minecraftArguments = original.minecraftArguments;
    out.arguments = original.arguments;
  } else {
    out.minecraftArguments = launch.minecraftArguments;
    out.arguments = launch.arguments;
  }
  return out;
}

interface LaunchFields {
  mainClass: string;
  minecraftArguments: string | undefined;
  arguments: ArgumentsJson | undefined;
  libraries: LibraryJson[] | undefined;
}

/** 按 priority 升序折叠全部合法补丁的启动字段（与 VersionResolver.mergePatch 同序；库规则按 loader 分派）。 */
function reconstructLaunchFields(patches: PatchJson[], dedupeLibraries: boolean): LaunchFields {
  const sorted = patches.slice().sort((a: PatchJson, b: PatchJson): number => {
    const pa = a.priority ?? Number.MIN_SAFE_INTEGER;
    const pb = b.priority ?? Number.MIN_SAFE_INTEGER;
    return pa - pb;
  });
  let mainClass = '';
  let minecraftArguments: string | undefined = undefined;
  let args: ArgumentsJson | undefined = undefined;
  let libs: LibraryJson[] | undefined = undefined;
  for (const p of sorted) {
    if (p === null || p === undefined) {
      continue;
    }
    if (p.mainClass !== undefined && p.mainClass.length > 0) {
      mainClass = p.mainClass;
    }
    if (p.minecraftArguments !== undefined) {
      minecraftArguments = p.minecraftArguments;
    }
    if (p.arguments !== undefined) {
      args = concatArgs(args, p.arguments);
    }
    if (p.libraries !== undefined) {
      const merged: LibraryJson[] | undefined = dedupeLibraries
        ? mergeLibsByCoordinate(p.libraries, libs)
        : concatLibs(libs, p.libraries);
      if (merged !== undefined) {
        libs = merged;
      }
    }
  }
  return {
    mainClass: mainClass,
    minecraftArguments: minecraftArguments,
    arguments: args,
    libraries: libs
  };
}
