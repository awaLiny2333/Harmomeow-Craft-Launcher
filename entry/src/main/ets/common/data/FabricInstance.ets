import { fileIo } from '@kit.CoreFileKit';
import { versionDir, versionJsonPath } from '../constants/Paths';
import { GameVersion } from './VersionScanner';
import { LOADER_FABRIC, LOADER_LEGACY_FABRIC } from './VersionResolver';

/**
 * Fabric 实例信息（编辑面板数据源；模组除读取外，可通过 `setFabricModEnabled` 启停）。
 *
 * 参考 HMCL：
 * - Fabric Loader 是「组件补丁」（`patches[id=fabric]`）：本启动器安装/更新都保留顶层扁平清单 +
 *   `patches[game, fabric]`；更新只替换 fabric 补丁的 version/mainClass/libraries，不动原版补丁、
 *   模组目录、存档与实例设置。
 * - 模组信息按实例实际运行目录读取：启用隔离 → `versions/<id>/mods`；未启用 → `<gameRoot>/mods`
 *   （与 HMCL `DefaultGameInstance.getModsDirectory()` 同义）。识别规则对齐 HMCL ModManager：
 *   扩展名 `jar/zip/litemod`；`.disabled` / `.old` 后缀视为禁用，显示名去掉该后缀。
 * - 启停语义对齐 HMCL `ModManager.disableMod/enableMod`：禁用追加 `.disabled`、启用去掉 `.disabled`；
 *   `.old` 旧备份不参与切换（UI 勾选框禁用）。
 */

/** 可识别的模组文件扩展名（对齐 HMCL `ModManager.MOD_EXTENSIONS`）。 */
const MOD_EXTENSIONS: string[] = ['jar', 'zip', 'litemod'];
/** 禁用/旧版模组后缀（对齐 HMCL `DISABLED_EXTENSION` / `OLD_EXTENSION`）。 */
const MOD_DISABLED_SUFFIX: string = '.disabled';
const MOD_OLD_SUFFIX: string = '.old';

const FABRIC_LIB_PREFIX: string = 'net.fabricmc:fabric-loader:';
const LEGACY_FABRIC_LIB_PREFIX: string = 'net.legacyfabric:fabric-loader:';
const FABRIC_PATCH_ID: string = 'fabric';
const LEGACY_FABRIC_PATCH_ID: string = 'legacyfabric';

interface RawFabricLibrary {
  name?: string;
}

interface RawFabricPatch {
  id?: string;
  version?: string;
  libraries?: (RawFabricLibrary | null)[];
}

interface RawFabricManifest {
  patches?: (RawFabricPatch | null)[];
  libraries?: (RawFabricLibrary | null)[];
}

/** 模组文件条目（可勾选启用/禁用；更新模组暂未实现）。 */
export class FabricModInfo {
  /** 显示名：已去掉 `.disabled` / `.old` 后缀，保留 `.jar` 等扩展。 */
  name: string;
  /** 磁盘实际文件名（含 `.disabled` / `.old` 后缀；重命名切换用）。 */
  fileName: string;
  /** 是否启用（`.disabled` / `.old` 均视为禁用）。 */
  enabled: boolean;
  /** 是否 `.old` 旧备份（对齐 HMCL：`.old` 不参与启用/禁用切换，仅展示为灰态）。 */
  old: boolean;

  constructor(name: string, fileName: string, enabled: boolean, old: boolean) {
    this.name = name;
    this.fileName = fileName;
    this.enabled = enabled;
    this.old = old;
  }
}

/** 一个实例的 Fabric / 模组快照（整对象替换驱动 UI 刷新）。 */
export class FabricInstanceInfo {
  /** 实例加载器：'' / 'fabric' / 'legacy_fabric' / ...（来自扫描结果）。 */
  loader: string = '';
  /** 当前 Fabric Loader 版本（补丁 version 优先，库坐标兜底；未知 = 空串）。 */
  fabricVersion: string = '';
  /** 是否可应用内更新：必须是本启动器/HMCL 补丁式清单里的 `fabric` 补丁（带 libraries）。 */
  fabricUpdatable: boolean = false;
  /** 是否为 Legacy Fabric（Only 展示版本，不提供应用内更新）。 */
  fabricLegacy: boolean = false;
  /** 模组条目（按显示名排序；启用/禁用只改勾选与灰态，不重排，避免勾选后行位置跳动）。 */
  mods: FabricModInfo[] = [];
  modsEnabled: number = 0;
  modsDisabled: number = 0;
  modsDir: string = '';

  constructor(loader: string = '') {
    this.loader = loader;
  }
}

function findPatch(patches: (RawFabricPatch | null)[] | undefined, id: string): RawFabricPatch | null {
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

function versionFromLibraries(libs: (RawFabricLibrary | null)[] | undefined, prefix: string): string {
  if (!Array.isArray(libs)) {
    return '';
  }
  for (const l of libs) {
    if (l === null || l === undefined) {
      continue;
    }
    const name = l.name ?? '';
    if (name.startsWith(prefix)) {
      return name.substring(prefix.length);
    }
  }
  return '';
}

function readManifest(jsonPath: string): RawFabricManifest | null {
  try {
    return JSON.parse(fileIo.readTextSync(jsonPath)) as RawFabricManifest;
  } catch {
    return null;
  }
}

/** 读取模组目录；目录不存在/无权限时返回空列表（不是错误）。 */
function readMods(modsDir: string): FabricModInfo[] {
  const out: FabricModInfo[] = [];
  let entries: string[] = [];
  try {
    entries = fileIo.listFileSync(modsDir);
  } catch {
    return out;
  }
  for (const fileName of entries) {
    try {
      if (fileIo.statSync(`${modsDir}/${fileName}`).isDirectory()) {
        continue;
      }
    } catch {
      continue;
    }
    let base = fileName;
    let enabled = true;
    let old = false;
    if (base.endsWith(MOD_DISABLED_SUFFIX)) {
      base = base.substring(0, base.length - MOD_DISABLED_SUFFIX.length);
      enabled = false;
    } else if (base.endsWith(MOD_OLD_SUFFIX)) {
      base = base.substring(0, base.length - MOD_OLD_SUFFIX.length);
      enabled = false;
      old = true;
    }
    const dot = base.lastIndexOf('.');
    if (dot <= 0 || dot === base.length - 1) {
      continue;
    }
    const ext = base.substring(dot + 1).toLowerCase();
    if (!MOD_EXTENSIONS.includes(ext)) {
      continue;
    }
    out.push(new FabricModInfo(base, fileName, enabled, old));
  }
  // 始终按名排序（不再按启用状态分组）：勾选/取消后行不跳动，勾选回调按名称定位也不会错行。
  out.sort((a: FabricModInfo, b: FabricModInfo) => a.name.localeCompare(b.name));
  return out;
}

/**
 * 启用 / 禁用模组：按 HMCL `ModManager` 语义重命名——
 * - 禁用：`<name>` → `<name>.disabled`；
 * - 启用：`<name>.disabled` → `<name>`（只去 `.disabled`）；
 * - `.old` 旧备份不参与切换（调用方应禁用其勾选框；这里兜底返回/抛错）。
 *
 * 同步执行；失败抛 Error（`target-exists` / `missing` / `old-mod` / 底层错误消息），由 UI 回读列表恢复勾选态。
 * 改名不覆盖已存在的目标文件，避免误伤同名模组。
 */
export function setFabricModEnabled(modsDir: string, mod: FabricModInfo, enable: boolean): void {
  if (modsDir.length === 0) {
    throw new Error('missing');
  }
  if (mod.old) {
    throw new Error('old-mod');
  }
  const fromPath = `${modsDir}/${mod.fileName}`;
  let targetFileName = mod.fileName;
  if (enable) {
    if (!mod.fileName.endsWith(MOD_DISABLED_SUFFIX)) {
      return;
    }
    targetFileName = mod.fileName.substring(0, mod.fileName.length - MOD_DISABLED_SUFFIX.length);
  } else {
    if (mod.fileName.endsWith(MOD_DISABLED_SUFFIX)) {
      return;
    }
    targetFileName = `${mod.fileName}${MOD_DISABLED_SUFFIX}`;
  }
  if (targetFileName.length === 0) {
    throw new Error('missing');
  }
  let sourceExists = false;
  try {
    sourceExists = fileIo.accessSync(fromPath);
  } catch {
    sourceExists = false;
  }
  if (!sourceExists) {
    throw new Error('missing');
  }
  const toPath = `${modsDir}/${targetFileName}`;
  let targetExists = false;
  try {
    targetExists = fileIo.accessSync(toPath);
  } catch {
    targetExists = false;
  }
  if (targetExists) {
    throw new Error('target-exists');
  }
  fileIo.renameSync(fromPath, toPath);
}

/**
 * 读取实例的 Fabric / 模组信息（纯读；损坏的 json 不抛异常）。
 *
 * @param isolated 实例是否启用版本隔离（决定 mods 目录：版本目录/游戏根）。
 */
export function readFabricInstanceInfo(gameRoot: string, version: GameVersion,
  isolated: boolean): FabricInstanceInfo {
  const info = new FabricInstanceInfo(version.loader);
  const isFabric = version.loader === LOADER_FABRIC;
  const isLegacy = version.loader === LOADER_LEGACY_FABRIC;
  info.fabricLegacy = isLegacy;

  const manifest = readManifest(versionJsonPath(gameRoot, version.id));
  if (manifest !== null && (isFabric || isLegacy)) {
    const patchId = isLegacy ? LEGACY_FABRIC_PATCH_ID : FABRIC_PATCH_ID;
    const prefix = isLegacy ? LEGACY_FABRIC_LIB_PREFIX : FABRIC_LIB_PREFIX;
    const patch = findPatch(manifest.patches, patchId);
    let versionText = patch?.version ?? '';
    if (versionText.length === 0) {
      versionText = versionFromLibraries(patch?.libraries, prefix);
    }
    if (versionText.length === 0) {
      versionText = versionFromLibraries(manifest.libraries, prefix);
    }
    info.fabricVersion = versionText;
    // 应用内更新只支持本启动器/HMCL 的补丁式 Fabric 清单（fabric 补丁带 libraries）；
    // 官方 Fabric 安装器的 inheritsFrom 形态只能展示版本，避免错误改写非自管清单。
    info.fabricUpdatable = isFabric && patch !== null && Array.isArray(patch.libraries);
  }

  info.modsDir = isolated
    ? `${versionDir(gameRoot, version.id)}/mods`
    : `${gameRoot}/mods`;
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
