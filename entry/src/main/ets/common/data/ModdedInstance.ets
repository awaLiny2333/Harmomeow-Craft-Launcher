import { fileIo } from '@kit.CoreFileKit';
import { versionJsonPath } from '../constants/Paths';
import { GameVersion } from './VersionScanner';
import {
  LOADER_FABRIC, LOADER_FORGE, LOADER_LEGACY_FABRIC, LOADER_NEO_FORGE,
  resolveVersion
} from './VersionResolver';
import { ModInfo, modsDirFor, readMods } from './ModFiles';
import { isForgeSupported, isNeoForgeSupported } from './LoaderSupport';

/**
 * 模组化实例信息（编辑面板「加载器 + 模组管理」数据源；loader 无关）。
 *
 * 支持四类加载器：Fabric / Legacy Fabric / Forge / NeoForge。共同点：
 * - 模组目录按实例实际运行目录读取：启用隔离 → `versions/<id>/mods`，否则 `<gameRoot>/mods`
 *   （见 `ModFiles.modsDirFor`，对齐 HMCL `DefaultGameInstance.getModsDirectory()`）；
 * - 模组启用/禁用/刷新与 loader 无关，统一走 `ModFiles`；
 * - 加载器版本：补丁 `patches[id=<loader>].version` 优先（HMCL 补丁式清单），缺失时从库坐标
 *   （`net.fabricmc:fabric-loader` / `net.minecraftforge:forge|fmlloader` / `net.neoforged:neoforge`）兜底，
 *   兼容外部 `inheritsFrom` 形态（解析后的有效清单）只读展示。
 *
 * 应用内更新（对齐 HMCL `UpdateInstallerWizardProvider`：只替换 loader 组件补丁，保留其它补丁/模组/存档）：
 * - Fabric：直接替换 `fabric` 补丁（`updateFabricVersion`）；
 * - Forge（1.7–1.20.1）/ NeoForge（≥1.20.2）：必须是本启动器补丁式清单里的 `forge`/`neoforge` 补丁，
 *   更新编排见 `LoaderUpdate.ets`（复用安装链 + 补丁回植）。
 * - Legacy Fabric / 外部 inheritsFrom / 版本范围外：只展示与管模组，不提供更新。
 */

const PATCH_ID_FABRIC: string = 'fabric';
const PATCH_ID_LEGACY_FABRIC: string = 'legacyfabric';
const PATCH_ID_FORGE: string = 'forge';
const PATCH_ID_NEO_FORGE: string = 'neoforge';

const FABRIC_LIB_PREFIX: string = 'net.fabricmc:fabric-loader:';
const LEGACY_FABRIC_LIB_PREFIX: string = 'net.legacyfabric:fabric-loader:';
/** Forge 主制品/加载器库组；`forge` 在前（`fmlloader` 只是老/新版本兜底）。 */
const FORGE_LIB_PREFIXES: string[] = ['net.minecraftforge:forge:', 'net.minecraftforge:fmlloader:'];
/** NeoForge 主制品坐标（FML 自身版本号不是 NeoForge 版本号，不拿来当兜底）。 */
const NEO_FORGE_LIB_PREFIX: string = 'net.neoforged:neoforge:';

interface RawLibrary {
  name?: string;
}

interface RawPatch {
  id?: string;
  version?: string;
  libraries?: (RawLibrary | null)[];
}

interface RawManifest {
  inheritsFrom?: string;
  patches?: (RawPatch | null)[];
  libraries?: (RawLibrary | null)[];
}

/** 模组化实例快照（整对象替换驱动 UI 刷新）。 */
export class ModdedInstanceInfo {
  /** 加载器：'' / 'fabric' / 'legacy_fabric' / 'forge' / 'neoforge'（来自扫描结果）。 */
  loader: string = '';
  /** 当前加载器版本（补丁 version 优先，库坐标兜底；未知 = 空串）。 */
  loaderVersion: string = '';
  /** 是否可应用内更新：本启动器/HMCL 补丁式清单里的对应 loader 补丁，且版本在安装链支持范围。 */
  loaderUpdatable: boolean = false;
  /** 模组条目（按显示名排序；启用/禁用只改勾选与灰态，不重排，避免勾选后行位置跳动）。 */
  mods: ModInfo[] = [];
  modsEnabled: number = 0;
  modsDisabled: number = 0;
  modsDir: string = '';

  constructor(loader: string = '') {
    this.loader = loader;
  }
}

function findPatch(patches: (RawPatch | null)[] | undefined, id: string): RawPatch | null {
  if (!Array.isArray(patches)) {
    return null;
  }
  for (const p of patches) {
    if (p !== null && p !== undefined && p.id === id) {
      return p;
    }
  }
  return null;
}

function readManifest(jsonPath: string): RawManifest | null {
  try {
    return JSON.parse(fileIo.readTextSync(jsonPath)) as RawManifest;
  } catch {
    return null;
  }
}

/** 从库表里按坐标前缀找版本；Forge 制品版本带 `<mc>-` 前缀时剥掉（1.12.2-14.23.5.2864 → 14.23.5.2864）。 */
function versionFromLibraries(libs: (RawLibrary | null)[] | undefined, prefixes: string[],
  mcVersion: string): string {
  if (!Array.isArray(libs)) {
    return '';
  }
  for (const prefix of prefixes) {
    for (const l of libs) {
      if (l === null || l === undefined) {
        continue;
      }
      const name = l.name ?? '';
      if (!name.startsWith(prefix)) {
        continue;
      }
      let version = name.substring(prefix.length);
      // Forge 制品版本带 `<mc>-` 前缀（如 `1.20.1-47.4.23`）；剥掉后与 patch version / 更新目标列表一致。
      // 1.7.10/1.8.9 的 Forge 版本名本身带 `-<mc>` 尾缀（如 `10.13.4.1614-1.7.10`），保留尾缀以匹配目标列表。
      const mcPrefix = `${mcVersion}-`;
      if (version.startsWith(mcPrefix)) {
        version = version.substring(mcPrefix.length);
      }
      if (version.length > 0) {
        return version;
      }
    }
  }
  return '';
}

interface LoaderSpec {
  patchId: string;
  /** 补丁 id 对应的加载器常量（用于版本范围判断）。 */
  loader: string;
  libPrefixes: string[];
}

function specFor(loader: string): LoaderSpec | null {
  if (loader === LOADER_FABRIC) {
    return { patchId: PATCH_ID_FABRIC, loader: LOADER_FABRIC, libPrefixes: [FABRIC_LIB_PREFIX] };
  }
  if (loader === LOADER_LEGACY_FABRIC) {
    return { patchId: PATCH_ID_LEGACY_FABRIC, loader: LOADER_LEGACY_FABRIC, libPrefixes: [LEGACY_FABRIC_LIB_PREFIX] };
  }
  if (loader === LOADER_FORGE) {
    return { patchId: PATCH_ID_FORGE, loader: LOADER_FORGE, libPrefixes: FORGE_LIB_PREFIXES };
  }
  if (loader === LOADER_NEO_FORGE) {
    return { patchId: PATCH_ID_NEO_FORGE, loader: LOADER_NEO_FORGE, libPrefixes: [NEO_FORGE_LIB_PREFIX] };
  }
  return null;
}

/** 加载器版本是否允许应用内更新（按版本范围与补丁形态；Fabric 无范围门）。 */
function loaderUpdateAllowed(spec: LoaderSpec, mcVersion: string, patch: RawPatch | null): boolean {
  if (patch === null || !Array.isArray(patch.libraries)) {
    return false;
  }
  if (spec.loader === LOADER_FABRIC) {
    return true;
  }
  if (spec.loader === LOADER_LEGACY_FABRIC) {
    return false;
  }
  if (mcVersion.length === 0) {
    return false;
  }
  if (spec.loader === LOADER_FORGE) {
    return isForgeSupported(mcVersion);
  }
  if (spec.loader === LOADER_NEO_FORGE) {
    return isNeoForgeSupported(mcVersion);
  }
  return false;
}

/** 读取实例的加载器 + 模组信息（纯读；损坏的 json 不抛异常）。 */
export function readModdedInstanceInfo(gameRoot: string, version: GameVersion,
  isolated: boolean): ModdedInstanceInfo {
  const info = new ModdedInstanceInfo(version.loader);
  const spec = specFor(version.loader);
  const jsonPath = versionJsonPath(gameRoot, version.id);
  const manifest = readManifest(jsonPath);

  if (spec !== null) {
    let patch: RawPatch | null = null;
    let loaderVersion = '';
    if (manifest !== null) {
      patch = findPatch(manifest.patches, spec.patchId);
      loaderVersion = patch?.version ?? '';
      if (loaderVersion.length === 0) {
        loaderVersion = versionFromLibraries(patch?.libraries, spec.libPrefixes, version.mcVersion);
      }
      if (loaderVersion.length === 0) {
        loaderVersion = versionFromLibraries(manifest.libraries, spec.libPrefixes, version.mcVersion);
      }
    }
    // 外部 inheritsFrom 形态：补丁不存在，从解析后的有效库表兜底读版本（只读展示，不更新）。
    if (loaderVersion.length === 0) {
      const resolved = resolveVersion(gameRoot, jsonPath);
      if (resolved !== null) {
        loaderVersion = versionFromLibraries(resolved.json.libraries, spec.libPrefixes, version.mcVersion);
      }
    }
    info.loaderVersion = loaderVersion;
    // 仅本启动器/HMCL 的补丁式清单（补丁带 libraries、无 inheritsFrom）可应用内更新，避免误改非自管清单。
    const patchForm = manifest !== null
      && (manifest.inheritsFrom === undefined || manifest.inheritsFrom.length === 0);
    info.loaderUpdatable = patchForm && loaderUpdateAllowed(spec, version.mcVersion, patch);
  }

  info.modsDir = modsDirFor(gameRoot, version.id, isolated);
  info.mods = readMods(info.modsDir);
  for (const m of info.mods) {
    if (m.enabled) {
      info.modsEnabled++;
    } else {
      info.modsDisabled++;
    }
  }
  return info;
}

