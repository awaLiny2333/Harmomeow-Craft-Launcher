import { fileIo } from '@kit.CoreFileKit';
import { versionDir } from '../constants/Paths';

/**
 * 模组文件层（loader 无关）：读取 `mods/`、按 HMCL `ModManager` 语义启用/禁用。
 *
 * 识别规则对齐 HMCL：扩展名 `jar/zip/litemod`；`.disabled` / `.old` 后缀视为禁用，
 * 显示名去掉该后缀；始终按显示名排序（启用/禁用不重排，避免行跳动）。
 * 启停只改文件名：禁用追加 `.disabled`；启用只去掉 `.disabled`；`.old` 旧备份不参与切换；
 * 目标名已存在时拒绝（不覆盖同名模组）。
 */

/** 可识别的模组文件扩展名（对齐 HMCL `ModManager.MOD_EXTENSIONS`）。 */
const MOD_EXTENSIONS: string[] = ['jar', 'zip', 'litemod'];
/** 禁用/旧版模组后缀（对齐 HMCL `DISABLED_EXTENSION` / `OLD_EXTENSION`）。 */
const MOD_DISABLED_SUFFIX: string = '.disabled';
const MOD_OLD_SUFFIX: string = '.old';

/** 模组文件条目（可勾选启用/禁用）。 */
export class ModInfo {
  /** 显示名：已去掉 `.disabled` / `.old` 后缀，保留 `.jar` 等扩展。 */
  name: string;
  /** 磁盘实际文件名（含 `.disabled` / `.old` 后缀；重命名切换用）。 */
  fileName: string;
  /** 是否启用（`.disabled` / `.old` 均视为禁用）。 */
  enabled: boolean;
  /** 是否 `.old` 旧备份（对齐 HMCL：不参与启用/禁用切换，仅展示为灰态）。 */
  old: boolean;

  constructor(name: string, fileName: string, enabled: boolean, old: boolean) {
    this.name = name;
    this.fileName = fileName;
    this.enabled = enabled;
    this.old = old;
  }
}

/**
 * 模组目录（对齐 HMCL `DefaultGameInstance.getModsDirectory()`）：
 * 启用隔离 → `<gameRoot>/versions/<id>/mods`；未启用 → `<gameRoot>/mods`。
 */
export function modsDirFor(gameRoot: string, instanceId: string, isolated: boolean): string {
  return isolated ? `${versionDir(gameRoot, instanceId)}/mods` : `${gameRoot}/mods`;
}

/** 读取模组目录；目录不存在/无权限时返回空列表（不是错误）。 */
export function readMods(modsDir: string): ModInfo[] {
  const out: ModInfo[] = [];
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
    out.push(new ModInfo(base, fileName, enabled, old));
  }
  out.sort((a: ModInfo, b: ModInfo) => a.name.localeCompare(b.name));
  return out;
}

/**
 * 启用 / 禁用模组：按 HMCL `ModManager` 语义重命名——
 * - 禁用：`<name>` → `<name>.disabled`；
 * - 启用：`<name>.disabled` → `<name>`（只去 `.disabled`）；
 * - `.old` 旧备份不参与切换（调用方应禁用其勾选框；这里兜底抛错）。
 *
 * 同步执行；失败抛 Error（`target-exists` / `missing` / `old-mod` / 底层错误消息），由 UI 回读列表恢复勾选态。
 */
export function setModEnabled(modsDir: string, mod: ModInfo, enable: boolean): void {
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
