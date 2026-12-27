import { fileIo } from '@kit.CoreFileKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { hilog } from '@kit.PerformanceAnalysisKit';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'ManifestFile';

/**
 * 版本清单原子替换（loader 更新共用）。
 *
 * 先写 `<json>.tmp`（新内容）与 `<json>.old`（原内容备份），再 rename 覆盖：
 * - 成功：清理 `.tmp` / `.old`；
 * - 平台不允许 rename 覆盖时：删原文件再 rename；仍失败则优先用备份恢复原文（写回失败再尝试 `.old` 复制），
 *   恢复成功清理临时文件并抛 `replace version manifest failed`；恢复失败保留 `.old`/`.tmp` 供人工恢复并抛
 *   `restore version manifest failed`（不静默丢清单）。
 * 任何路径抛出时，调用方看到的是"原清单保持可用"或"故障显式且保留备份"。
 */
export function commitManifestText(jsonPath: string, originalText: string, nextText: string): void {
  const tmpPath = `${jsonPath}.tmp`;
  const oldPath = `${jsonPath}.old`;
  try {
    writeManifestText(tmpPath, nextText);
    writeManifestText(oldPath, originalText);
  } catch {
    safeUnlink(tmpPath);
    safeUnlink(oldPath);
    throw new Error('write version manifest failed');
  }

  let renamed = false;
  try {
    fileIo.renameSync(tmpPath, jsonPath);
    renamed = true;
  } catch {
    // 平台不允许 rename 覆盖时：删原文件再 rename；失败则用备份恢复原清单。
    try {
      fileIo.unlinkSync(jsonPath);
      fileIo.renameSync(tmpPath, jsonPath);
      renamed = true;
    } catch {
      const restored = restoreOriginal(jsonPath, oldPath, originalText);
      if (restored) {
        safeUnlink(tmpPath);
        safeUnlink(oldPath);
        throw new Error('replace version manifest failed');
      }
      // 恢复失败：保留 .old/.tmp 供人工恢复，明确报错。
      hilog.error(LOG_DOMAIN, LOG_TAG,
        'manifest replace failed and restore failed: json=%{public}s old=%{public}s tmp=%{public}s',
        jsonPath, oldPath, tmpPath);
      throw new Error('restore version manifest failed');
    }
  }
  if (renamed) {
    safeUnlink(tmpPath);
    safeUnlink(oldPath);
  }
}

/** 恢复原清单：优先写回内存中的原文，再退化为从 `.old` 复制。返回是否恢复成功。 */
function restoreOriginal(jsonPath: string, oldPath: string, originalText: string): boolean {
  try {
    writeManifestText(jsonPath, originalText);
    return true;
  } catch {
    // 写回失败：尝试用 .old 备份复制恢复
  }
  try {
    fileIo.copyFileSync(oldPath, jsonPath);
    return true;
  } catch {
    return false;
  }
}

function safeUnlink(path: string): void {
  try {
    fileIo.unlinkSync(path);
  } catch {
    // 临时文件可能不存在/被占用；清理失败不掩盖主流程结论
  }
}

function writeManifestText(path: string, text: string): void {
  let file: fileIo.File | null = null;
  try {
    file = fileIo.openSync(path,
      fileIo.OpenMode.CREATE | fileIo.OpenMode.READ_WRITE | fileIo.OpenMode.TRUNC);
  } catch (error) {
    throw new Error(`write open failed: ${(error as BusinessError).message ?? ''}`);
  }
  if (file === null) {
    throw new Error('write open failed: null file');
  }
  try {
    const written = fileIo.writeSync(file.fd, text);
    if (text.length > 0 && written <= 0) {
      throw new Error('write failed');
    }
  } catch {
    throw new Error('write failed');
  } finally {
    try {
      fileIo.closeSync(file);
    } catch {
      // 忽略关闭异常
    }
  }
}
