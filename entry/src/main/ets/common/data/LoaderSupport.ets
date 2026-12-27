import { compareVersionIds } from './VersionScanner';

/**
 * 加载器支持边界与判定（唯一来源；ModdedInstance 更新资格、GameVersionsView 安装门控/更新 JRE 预检共用）。
 *
 * 版本段来自既有安装链支持边界（notes/20-design/install/安装链-总览.md）：
 * - Forge 安装 1.7–1.20.1（1.7–1.12.2 零 JVM；1.13–1.20.1 需工具 JVM）；1.20.2+ 交给 NeoForge；
 * - NeoForge 仅 1.20.2+；
 * - MC 版本边界用 `compareVersionIds` 比较；**加载器版本**（Forge/NeoForge/Fabric 构建号）
 *   统一用本文件的 `compareLoaderVersions` 比较（含预发布后缀/数字嵌入段；见该函数注释）。
 */
export const FORGE_MIN_MC: string = '1.7';
export const FORGE_MAX_MC: string = '1.20.1';
/** Forge「安装/更新期需要工具 JVM」的 MC 下界（= 新格式安装器世代起点）。 */
export const FORGE_JVM_MIN_MC: string = '1.13';
export const NEO_FORGE_MIN_MC: string = '1.20.2';

function inRange(mcVersion: string, min: string, max: string): boolean {
  return mcVersion.length > 0
    && compareVersionIds(mcVersion, min) >= 0
    && compareVersionIds(mcVersion, max) <= 0;
}

/** Forge 安装/更新支持范围（1.7–1.20.1）。 */
export function isForgeSupported(mcVersion: string): boolean {
  return inRange(mcVersion, FORGE_MIN_MC, FORGE_MAX_MC);
}

/** NeoForge 安装/更新支持范围（≥1.20.2）。 */
export function isNeoForgeSupported(mcVersion: string): boolean {
  return mcVersion.length > 0 && compareVersionIds(mcVersion, NEO_FORGE_MIN_MC) >= 0;
}

/** Forge 该 MC 版本是否需要工具 JVM（1.13+；≤1.12.2 为零 JVM 纯 ArkTS 安装/暂存）。 */
export function forgeNeedsToolJvm(mcVersion: string): boolean {
  return mcVersion.length > 0 && compareVersionIds(mcVersion, FORGE_JVM_MIN_MC) >= 0;
}

/** ASCII 数字字符判断（不用正则，避免热路径分配）。 */
function isAsciiDigit(code: number): boolean {
  return code >= 48 && code <= 57;
}

/** 段尾预发布后缀判定（`-beta` / `-alpha` / `-rc` / `-pre` / `-snapshot`）：同数字时预发布应低于正式版。 */
function isPrereleaseRemainder(rem: string): boolean {
  const t = rem.toLowerCase();
  if (t.length === 0 || t.charCodeAt(0) !== 45) {
    return false;
  }
  return t.includes('alpha') || t.includes('beta') || t.includes('rc') || t.includes('pre')
    || t.includes('snapshot');
}

/**
 * 单个点分段内的自然比较：数字串按数值、字母串按字典序（忽略大小写），数字 token > 非数字 token。
 * 这样能正确处理「数字嵌入预发布后缀」的段：`119` vs `35-beta` → 119 > 35；
 * `1566-1` vs `1614-1` → 1566 < 1614；`35-beta` vs `35` → 预发布低于正式版。
 */
function compareVersionSegment(a: string, b: string): number {
  let ia = 0;
  let ib = 0;
  while (ia < a.length && ib < b.length) {
    const da = isAsciiDigit(a.charCodeAt(ia));
    const db = isAsciiDigit(b.charCodeAt(ib));
    if (da && db) {
      let ja = ia;
      while (ja < a.length && isAsciiDigit(a.charCodeAt(ja))) {
        ja++;
      }
      let jb = ib;
      while (jb < b.length && isAsciiDigit(b.charCodeAt(jb))) {
        jb++;
      }
      const na = parseInt(a.substring(ia, ja), 10);
      const nb = parseInt(b.substring(ib, jb), 10);
      if (na !== nb) {
        return na < nb ? -1 : 1;
      }
      ia = ja;
      ib = jb;
    } else if (da !== db) {
      return da ? 1 : -1;
    } else {
      let ja = ia;
      while (ja < a.length && !isAsciiDigit(a.charCodeAt(ja))) {
        ja++;
      }
      let jb = ib;
      while (jb < b.length && !isAsciiDigit(b.charCodeAt(jb))) {
        jb++;
      }
      const sa = a.substring(ia, ja).toLowerCase();
      const sb = b.substring(ib, jb).toLowerCase();
      if (sa !== sb) {
        return sa < sb ? -1 : 1;
      }
      ia = ja;
      ib = jb;
    }
  }
  if (ia < a.length || ib < b.length) {
    if (ia >= a.length) {
      return isPrereleaseRemainder(b.substring(ib)) ? 1 : -1;
    }
    return isPrereleaseRemainder(a.substring(ia)) ? -1 : 1;
  }
  return 0;
}

/**
 * 加载器版本比较（Forge / NeoForge / Fabric 统一）：按 `.` 分段，逐段自然比较（见
 * `compareVersionSegment`）；前缀相等时以剩余段比较（短者 < 长者，预发布后缀低于同号正式版）。
 *
 * 关键例：`26.3.0.35-beta < 26.3.0.119`（build 119 > 35；不能把 `119` 与 `35-beta` 直接
 * 字符串比较，否则 `'119' < '35-beta'` 会把新版误判成旧版）；`26.3.0.75-beta < 26.3.0.76`；
 * `10.13.4.1566-1.7.10 < 10.13.4.1614-1.7.10`；`0.19.5 < 0.20.1`。
 */
export function compareLoaderVersions(a: string, b: string): number {
  const pa = a.split('.');
  const pb = b.split('.');
  const n = Math.max(pa.length, pb.length);
  for (let i = 0; i < n; i++) {
    const ta = i < pa.length ? pa[i] : '';
    const tb = i < pb.length ? pb[i] : '';
    const c = compareVersionSegment(ta, tb);
    if (c !== 0) {
      return c;
    }
  }
  return 0;
}
