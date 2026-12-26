import { common } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { authorizeDirectory, showInFiles } from '../common/access/FileAccess';
import {
  BORDER_RADIUS,
  DOWNLOAD_CARD_MAX_W, DOWNLOAD_CARD_MIN_W, DOWNLOAD_LIST_HEIGHT,
  LAYOUT_PADDING_SMALL, LAYOUT_SPACE, LAYOUT_SPACE_SMALL, OPACITY_SECONDARY
} from '../common/constants/Constants';
import {
  SOURCE_MIRROR, SOURCE_OFFICIAL, TYPE_OTHER, TYPE_RELEASE, TYPE_SNAPSHOT
} from '../common/constants/DownloadContract';
import {
  RENDERER_AUTO, RENDERER_ENV, RENDERER_ENV_GL4ES,
  RENDERER_BACKEND_VULKAN, RENDERER_BACKEND_GL4ES3, JAVA_ENV_AUTO
} from '../common/constants/LaunchDefaults';
import { rendererForVersion, vulkanBackendRequested } from '../common/data/RendererPolicy';
import { BUNDLED_RUNTIMES } from '../common/data/JavaRuntime';
import { resolveJavaRuntime } from '../common/data/JavaPolicy';
import { runtimeStatus } from '../common/data/JavaEnvScanner';
import { javaRuntimeLabel } from './JavaRuntimeLabel';
import { LOADER_FABRIC, LOADER_LEGACY_FABRIC, LOADER_FORGE, LOADER_NEO_FORGE, VERSION_FORM_VANILLA } from '../common/data/VersionResolver';
import { SettingsTools } from '../common/data/SettingsTools';
import {
  InstanceSettings, RendererOverride, readInstanceSettings, writeInstanceSettings
} from '../common/data/InstanceSettings';
import {
  canWriteDirectory, fetchFabricLoaders, isValidInstanceName, PHASE_FILES, PHASE_ASSETS, PHASE_PROCESS,
  RemoteVersion, updateFabricVersion, versionDirExists, FabricLoaderVersion
} from '../common/data/VersionInstaller';
import { FabricInstanceInfo, FabricModInfo, readFabricInstanceInfo } from '../common/data/FabricInstance';
import { GameVersion, resolveGameRoot, compareVersionIds } from '../common/data/VersionScanner';
import { versionDirUri } from '../common/constants/Paths';
import { deleteVersionDir } from '../common/data/VersionTools';
import {
  launchInMainProcess, LAUNCH_OK, LAUNCH_ERR_NO_ACCOUNT, LAUNCH_ERR_MS_EXPIRED,
  LAUNCH_ERR_JRE_NOT_READY
} from '../common/data/VersionLaunch';
import { getInstallerState, InstallerState, INSTALL_ERR_FORGE_NO_INSTALLER, INSTALL_ERR_INSTALL, INSTALL_ERR_LOADER, INSTALL_ERR_MANIFEST, INSTALL_ERR_NO_WRITE, INSTALL_ERR_NONE, LOADER_KIND_FABRIC, LOADER_KIND_FORGE, LOADER_KIND_NEO_FORGE, LOADER_KIND_VANILLA } from '../common/state/InstallerState';
import { msAuthErrorText, msAuthErrorTitle } from './MsAuthErrorText';
import { promptJreNotReady, JRE_ACTION_INSTALL } from './LaunchJrePrompt';
import { getLauncherState, LauncherState } from '../common/state/LauncherState';
import { AccountState, getAccountState } from '../common/state/AccountState';
import { LengthMetrics } from '@kit.ArkUI';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'GameVersionsView';

/** NeoForge 支持的 MC 版本下界（本工程只做 1.20.2+；见 notes 90-archive/analysis/launch/NeoForge支持-改动方案.md）。 */
const NEO_FORGE_MIN_MC: string = '1.20.2';

/**
 * Forge 支持的 MC 版本段（**1.7–1.20.1**；见 notes 90-archive/analysis/launch/Forge-1.13至1.20.1-安装实施方案.md）。
 * ≤1.12.2 为零 JVM 纯 ArkTS 安装；1.13–1.20.1 的 installer 带 client processor（需外部 JVM）⇒ 数据层
 * 按判型分派到 processor 链。≥1.20.2 交给 NeoForge。
 */
const FORGE_MIN_MC: string = '1.7';
const FORGE_MAX_MC: string = '1.20.1';

/**
 * Forge「安装期需要工具 JVM」的 MC 版本下界（= 新格式安装器世代起点）。
 * 用**版本比较**（`compareVersionIds`）而非字符串判等；`confirmInstall` 据此决定是否要求 JRE 就绪。
 */
const FORGE_JVM_MIN_MC: string = '1.13';

/** 实例名校验结果（UI 据此显示提示 / 是否允许「确认安装」）。 */
const NAME_OK: number = 0;
const NAME_INVALID: number = 1;
const NAME_CONFLICT: number = 2;

/** Fabric 更新进度阶段（UI 文案分支；与 updateFabricVersion 的回调对应）。 */
const FABRIC_UPDATE_PHASE_IDLE: number = 0;
const FABRIC_UPDATE_PHASE_META: number = 1;
const FABRIC_UPDATE_PHASE_DOWNLOAD: number = 2;

/**
 * 游戏版本列表区块（与 GameDirsView 平级，由 Index 挂载）。
 *
 * 职责：展示"当前选中的目录"下识别到的已安装版本，并提供刷新。
 * 三种状态：
 * 1. 未选择目录 → 提示先选择；
 * 2. 已选择但未授权 → 只显示"授权"按钮（未授权读不了目录，不能扫版本）；
 * 3. 已授权 → 版本列表 + 刷新按钮。
 *
 * 数据来源：与 GameDirsView 共享同一个 LauncherState（AppStorageV2）。
 * - 目录区切换选中 / 授权后会调用 state.refreshVersions()，这里直接读 state.versions 展示；
 * - 本组件自身的"刷新"按钮与首次挂载也调用 state.refreshVersions() 兜底。
 */
@ComponentV2
export struct GameVersionsView {
  /** 共享应用状态（与目录选择区同一实例）。 */
  @Local state: LauncherState = getLauncherState();

  /** 当前展开"编辑"面板的版本 id（空串 = 全部收起；同一时刻只展开一个）。 */
  @Local editingId: string = '';

  /** 被编辑的版本对象（面板渲染在列表上方、列表之外，供其取字段；editingId 为空时为占位对象）。 */
  @Local editing: GameVersion = new GameVersion('', '', '', '', 0, '', '', '', '');

  /** 被编辑实例所属的游戏目录（打开时快照）：跨目录切换后仍指向原目录，标题据此标注、删除/相对路径据此刻定目标。 */
  @Local editingDirUri: string = '';
  @Local editingRoot: string = '';
  @Local editingDirName: string = '';

  /** 是否展开"下载新版本"面板（由"下载/收起"按钮切换）。 */
  @Local showDownload: boolean = false;

  /** 正在设置实例名的远程版本 id（空串 = 未展开"设置实例名"安装面板）。 */
  @Local installTargetId: string = '';

  /** 安装面板里的实例名输入（默认 = 版本号）。 */
  @Local installName: string = '';

  /** 安装面板目标远程版本（缓存对象：切下载源/类型导致 visible 重建时仍可确认）。 */
  private installTargetRef: RemoteVersion | null = null;

  /** 被编辑实例的设置快照（打开面板时从 `editingRoot` 的实例文件载入；面板三项读写都锚这份）。 */
  @Local editingSettings: InstanceSettings = InstanceSettings.defaults();

  // ---- 编辑面板「模组管理」区域（参考 HMCL：组件版本/更换 + 模组列表）----
  /** 当前实例的 Fabric / 模组快照；打开面板、切换隔离、更新完成后重读（整对象替换）。 */
  @Local fabricInfo: FabricInstanceInfo = new FabricInstanceInfo();
  /** 更新 Fabric 选择器是否展开。 */
  @Local fabricUpdateOpen: boolean = false;
  /** 可选 Fabric Loader 版本（最新在前，来源同安装器的 `fabricSource`）。 */
  @Local fabricUpdateTargets: FabricLoaderVersion[] = [];
  @Local fabricUpdateTarget: string = '';
  @Local fabricUpdateLoading: boolean = false;
  @Local fabricUpdateLoadError: string = '';
  /** 更新进行中（下载/写清单）；期间禁止关闭面板、再次更新、删除等。 */
  @Local fabricUpdating: boolean = false;
  @Local fabricUpdatePhase: number = FABRIC_UPDATE_PHASE_IDLE;
  @Local fabricUpdateDone: number = 0;
  @Local fabricUpdateTotal: number = 0;
  @Local fabricUpdateError: string = '';
  @Local fabricUpdateSuccess: string = '';
  /** 模组列表是否展开：默认收起（只显示数量摘要），打开编辑面板时复位。 */
  @Local modsExpanded: boolean = false;
  /** 版本列表请求序号：关闭选择器/切版本后丢弃旧响应。 */
  private fabricTargetsSeq: number = 0;

  /** 安装器共享状态（与 InstallerState 同一实例，承载远程清单/单任务进度/错误）。 */
  @Local installer: InstallerState = getInstallerState();

  /** 账户共享状态（与 AccountView 同一实例）：启动前需已选中账户。 */
  @Local accountState: AccountState = getAccountState();

  /** "游戏中"轮询定时器（跨进程探测，UI 常驻时每 2s 刷新一次）。 */
  private pollTimer: number = -1;

  private context(): common.UIAbilityContext {
    return this.getUIContext().getHostContext() as common.UIAbilityContext;
  }

  /** 首次挂载：扫描版本 + 开启"游戏中"轮询。 */
  aboutToAppear(): void {
    this.state.refreshVersions();
    // 账户就绪态（启动门之一）：与 AccountView 共享同一 AccountState，这里兜底重读一次。
    this.accountState.reload(this.context());
    // 逐版本设置（隔离 / 渲染后端 / 线程化渲染）三个镜像均由 refreshVersions() 一次遍历重建。
    this.reloadInstallerSettings();
    this.state.refreshGameRunning();
    this.pollTimer = setInterval(() => {
      this.state.refreshGameRunning();
    }, 2000);
  }

  /**
   * 把应用级全局设置里的下载 / 过滤项载入共享 installer。
   * 全局设置现为**应用级、全局唯一**（`app-settings.json` 的 global 段）：挂载时读一次即可，不随目录变化。
   */
  private reloadInstallerSettings(): void {
    // 版本下载源（持久化）：默认镜像，海外可切官方。
    this.installer.source = new SettingsTools(this.context()).downloadSource();
    // mod loader 下载源（**独立于版本源**，按 loader 各一份）：持久化载入。
    this.installer.fabricSource = new SettingsTools(this.context()).fabricSource();
    this.installer.forgeSource = new SettingsTools(this.context()).forgeSource();
    this.installer.neoForgeSource = new SettingsTools(this.context()).neoForgeSource();
    // 版本类型过滤（持久化）：默认正式版。
    this.installer.setVersionType(new SettingsTools(this.context()).versionType());
  }

  aboutToDisappear(): void {
    if (this.pollTimer >= 0) {
      clearInterval(this.pollTimer);
      this.pollTimer = -1;
    }
  }

  /**
   * 该行是否正被编辑。实例名（`versions/` 下的目录名）只在**单个游戏目录内**唯一，
   * 而编辑面板会跨目录保留（见 toggleEdit），故必须**同时**匹配实例名与其所属游戏目录——
   * 否则另一个游戏目录下的同名实例会误判为"展开中"，状态串到那一行。
   */
  private isEditingIn(v: GameVersion, dirUri: string): boolean {
    return this.editingId === v.id && this.editingDirUri === dirUri;
  }

  /** 编辑按钮文案：该行未展开显示"编辑"，展开中显示"完成"。 */
  private editLabel(v: GameVersion): Resource {
    return this.isEditingIn(v, this.state.selected)
      ? $r('app.string.icon_done')
      : $r('app.string.icon_edit');
  }

  /**
   * 展开 / 收起某版本的编辑面板（同一时刻只展开一个）。面板渲染在版本列表**上方**（列表之外），
   * 故同时缓存被编辑的 GameVersion 对象。
   */
  private toggleEdit(v: GameVersion): void {
    // 更新 Fabric 期间锁住面板（更新完成后才允许关闭/切换/删除），避免在途写入与面板状态交叉。
    if (this.fabricUpdating) {
      return;
    }
    if (this.isEditingIn(v, this.state.selected)) {
      this.editingId = '';
      this.editingSettings = InstanceSettings.defaults();
      this.resetFabricArea();
      return;
    }
    this.editingId = v.id;
    this.editing = v;
    // 快照"该实例所属的游戏目录"：面板跨目录切换后仍指向它（标题标注 + 删除/相对路径据此刻定目标）。
    this.editingDirUri = this.state.selected;
    this.editingRoot = resolveGameRoot(this.state.selected);
    const dir = this.state.dirs.find((d) => d.uri === this.state.selected);
    this.editingDirName = dir !== undefined ? dir.name : '';
    // 面板三项设置锚 `editingRoot`（不是当前 selected 目录的镜像），打开时从该实例文件载入一份快照。
    this.editingSettings = readInstanceSettings(this.editingRoot, v.id);
    // 新区域：读该实例的 Fabric / 模组信息（纯读；不阻塞面板展开）。
    this.resetFabricArea();
    this.refreshFabricInfo();
  }

  /** 写失败时从磁盘重读面板设置，把 UI 恢复成真实值（不"撒谎"）。 */
  private reloadEditingSettings(): void {
    if (this.editingId.length === 0) {
      return;
    }
    this.editingSettings = readInstanceSettings(this.editingRoot, this.editingId);
  }

  /**
   * 面板写成功后：仅当面板目录仍是当前选中目录时，才顺带刷新 state 的三个镜像
   * （否则不动——免得把别的目录的镜像改错）。
   */
  private syncStateMirrors(): void {
    if (this.editingDirUri !== this.state.selected) {
      return;
    }
    const id = this.editing.id;
    this.state.isolatedIds = this.editingSettings.isolation
      ? (this.state.isolatedIds.includes(id)
        ? this.state.isolatedIds : this.state.isolatedIds.concat(id))
      : this.state.isolatedIds.filter((v: string) => v !== id);
    const kept = this.state.overrides.filter((o: RendererOverride) => o.id !== id);
    if (this.editingSettings.rendererBackend !== RENDERER_AUTO) {
      kept.push({ id: id, backend: this.editingSettings.rendererBackend });
    }
    this.state.overrides = kept;
    const off = this.state.glThreadOffIds.filter((v: string) => v !== id);
    if (!this.editingSettings.glThreadEnabled) {
      off.push(id);
    }
    this.state.glThreadOffIds = off;
  }

  // ---- 编辑面板「模组管理」区域 ----

  /** 收起编辑面板/切换到别的版本时，清空 Fabric 区域的全部瞬时状态（在途请求由序号作废）。 */
  private resetFabricArea(): void {
    this.fabricTargetsSeq++;
    this.fabricInfo = new FabricInstanceInfo();
    this.fabricUpdateOpen = false;
    this.fabricUpdateTargets = [];
    this.fabricUpdateTarget = '';
    this.fabricUpdateLoading = false;
    this.fabricUpdateLoadError = '';
    this.fabricUpdatePhase = FABRIC_UPDATE_PHASE_IDLE;
    this.fabricUpdateDone = 0;
    this.fabricUpdateTotal = 0;
    this.fabricUpdateError = '';
    this.fabricUpdateSuccess = '';
    this.modsExpanded = false;
  }

  /**
   * 从磁盘重读当前编辑实例的 Fabric/模组信息（同步纯读）。
   * 调用时机：打开面板、切换隔离（mods 目录变化）、Fabric 更新成功后。
   */
  private refreshFabricInfo(): void {
    if (this.editingId.length === 0 || this.editingRoot.length === 0) {
      return;
    }
    try {
      this.fabricInfo = readFabricInstanceInfo(this.editingRoot, this.editing, this.editingSettings.isolation);
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'read Fabric/mod info failed for %{public}s: %{public}s',
        this.editing.id, (e as Error).message ?? '');
      this.fabricInfo = new FabricInstanceInfo(this.editing.loader);
    }
  }

  /** Fabric 行主文案：当前 loader 版本 / 非 Fabric / Legacy（无嵌套 Resource 参数）。 */
  private fabricVersionText(): Resource {
    if (this.fabricInfo.loader === LOADER_FABRIC) {
      return this.fabricInfo.fabricVersion.length > 0
        ? $r('app.string.version_edit_fabric_current', this.fabricInfo.fabricVersion)
        : $r('app.string.version_edit_fabric_current_unknown');
    }
    if (this.fabricInfo.loader === LOADER_LEGACY_FABRIC) {
      return this.fabricInfo.fabricVersion.length > 0
        ? $r('app.string.version_edit_fabric_legacy_current', this.fabricInfo.fabricVersion)
        : $r('app.string.version_edit_fabric_legacy_unknown');
    }
    return $r('app.string.version_edit_fabric_current_unknown');
  }

  /** 「模组管理」区域是否展示：目前只对 Fabric 系实例开放；原版 / Forge / NeoForge 等整块不显示。 */
  private showAddonsSection(): boolean {
    return this.fabricInfo.loader === LOADER_FABRIC || this.fabricInfo.loader === LOADER_LEGACY_FABRIC;
  }

  private fabricTargetOptions(): SelectOption[] {
    const out: SelectOption[] = [];
    for (const v of this.fabricUpdateTargets) {
      out.push({ value: v.version });
    }
    return out;
  }

  private fabricTargetIndex(): number {
    for (let i = 0; i < this.fabricUpdateTargets.length; i++) {
      if (this.fabricUpdateTargets[i].version === this.fabricUpdateTarget) {
        return i;
      }
    }
    return 0;
  }

  /**
   * 默认目标：优先最新**稳定** loader（Fabric meta 的 stable 标记），否则列表第一项。
   * 若当前已是该版本，UI 会提示「已是最新稳定版」并允许用户从下拉选择其它版本切换。
   */
  private defaultFabricTarget(versions: FabricLoaderVersion[]): string {
    if (versions.length === 0) {
      return '';
    }
    for (const v of versions) {
      if (v.stable) {
        return v.version;
      }
    }
    return versions[0].version;
  }

  /** 展开/收起「更新 Fabric」选择器；展开时按当前 Fabric 下载源拉取可用 loader 版本。 */
  private toggleFabricUpdate(): void {
    if (this.fabricUpdating || !this.fabricInfo.fabricUpdatable) {
      return;
    }
    if (this.fabricUpdateOpen) {
      this.fabricTargetsSeq++;
      this.fabricUpdateOpen = false;
      this.fabricUpdateLoading = false;
      this.fabricUpdateLoadError = '';
      this.fabricUpdateError = '';
      this.fabricUpdateTarget = '';
      this.fabricUpdateTargets = [];
      return;
    }
    this.fabricUpdateOpen = true;
    this.fabricUpdateLoadError = '';
    this.fabricUpdateError = '';
    this.fabricUpdateSuccess = '';
    this.loadFabricTargets();
  }

  /** 拉取 Fabric 版本列表（源同安装器 fabricSource）；关闭选择器/切版本后的迟到响应丢弃。 */
  private async loadFabricTargets(): Promise<void> {
    const seq = ++this.fabricTargetsSeq;
    const id = this.editing.id;
    const dirUri = this.editingDirUri;
    const mcVersion = this.editing.mcVersion;
    const source = new SettingsTools(this.context()).fabricSource();
    this.fabricUpdateLoading = true;
    this.fabricUpdateLoadError = '';
    this.fabricUpdateError = '';
    this.fabricUpdateTargets = [];
    this.fabricUpdateTarget = '';
    try {
      const versions = await fetchFabricLoaders(mcVersion, source);
      if (seq !== this.fabricTargetsSeq || !this.fabricUpdateOpen
        || this.editingId !== id || this.editingDirUri !== dirUri) {
        return;
      }
      this.fabricUpdateTargets = versions;
      this.fabricUpdateTarget = this.defaultFabricTarget(versions);
    } catch (e) {
      if (seq !== this.fabricTargetsSeq || !this.fabricUpdateOpen) {
        return;
      }
      this.fabricUpdateLoadError = (e as Error).message ?? '';
    } finally {
      if (seq === this.fabricTargetsSeq) {
        this.fabricUpdateLoading = false;
      }
    }
  }

  /** 是否可确认更新：非更新中、非游戏运行、已选目标且与当前版本不同。 */
  private canConfirmFabricUpdate(): boolean {
    return !this.fabricUpdating && !this.state.gameRunning
      && this.fabricUpdateTarget.length > 0
      && this.fabricUpdateTarget !== this.fabricInfo.fabricVersion;
  }

  /** 更新前确认（对齐 HMCL `install.change_version.confirm`：明确 old → new，仅换组件）。 */
  private confirmFabricUpdate(): void {
    if (!this.canConfirmFabricUpdate()) {
      return;
    }
    const current = this.fabricInfo.fabricVersion;
    const target = this.fabricUpdateTarget;
    this.getUIContext().showAlertDialog({
      title: $r('app.string.version_edit_fabric_update_confirm_title'),
      message: current.length > 0
        ? $r('app.string.version_edit_fabric_update_confirm_message', current, target)
        : $r('app.string.version_edit_fabric_update_confirm_message_unknown', target),
      primaryButton: {
        value: $r('app.string.common_cancel'),
        action: () => {
        },
        fontColor: $r('sys.color.white'),
        backgroundColor: $r('app.color.brand')
      },
      secondaryButton: {
        value: $r('app.string.version_edit_fabric_update_confirm'),
        action: () => {
          this.runFabricUpdate();
        },
        fontColor: $r('sys.color.white'),
        backgroundColor: $r('app.color.brand')
      },
    });
  }

  /**
   * 执行 Fabric 更新：只替换 fabric 组件补丁（保留模组/存档/设置/原版清单），
   * 成功后重读信息与版本列表；失败保留原清单并在面板内展示错误（可重试/取消）。
   */
  private async runFabricUpdate(): Promise<void> {
    if (!this.canConfirmFabricUpdate()) {
      return;
    }
    const root = this.editingRoot;
    const id = this.editing.id;
    const dirUri = this.editingDirUri;
    const mcVersion = this.editing.mcVersion;
    const target = this.fabricUpdateTarget;
    const source = new SettingsTools(this.context()).fabricSource();
    this.fabricUpdating = true;
    this.fabricUpdateError = '';
    this.fabricUpdateSuccess = '';
    this.fabricUpdatePhase = FABRIC_UPDATE_PHASE_META;
    this.fabricUpdateDone = 0;
    this.fabricUpdateTotal = 0;
    try {
      await updateFabricVersion(root, id, mcVersion, target, source,
        (done: number, total: number) => {
          this.fabricUpdatePhase = FABRIC_UPDATE_PHASE_DOWNLOAD;
          this.fabricUpdateDone = done;
          this.fabricUpdateTotal = total;
        },
        (label: string) => {
          // 当前文件名暂不单列（库数量少）；保留回调与安装器下载层同形。
          if (label.length > 0) {
            this.fabricUpdatePhase = FABRIC_UPDATE_PHASE_DOWNLOAD;
          }
        },
        (done: number, total: number) => {
          // 字节进度不展示（Fabric 库较小）；保留回调签名。
        });
      if (this.editingId === id && this.editingDirUri === dirUri) {
        this.refreshFabricInfo();
        this.fabricUpdateSuccess = target;
        this.fabricTargetsSeq++;
        this.fabricUpdateOpen = false;
        this.fabricUpdateTargets = [];
        this.fabricUpdateTarget = '';
      }
      if (dirUri === this.state.selected) {
        this.state.refreshVersions();
        const updated = this.state.versions.find((v: GameVersion) => v.id === id);
        if (updated !== undefined && this.editingId === id && this.editingDirUri === dirUri) {
          this.editing = updated;
        }
      }
    } catch (e) {
      if (this.editingId === id && this.editingDirUri === dirUri) {
        const msg = (e as Error).message ?? '';
        this.fabricUpdateError = msg.length > 0 ? msg : 'unknown error';
      }
    } finally {
      this.fabricUpdating = false;
      this.fabricUpdatePhase = FABRIC_UPDATE_PHASE_IDLE;
    }
  }

  /** 更新进度行文案（阶段 + 下载计数；不依赖非观察态）。 */
  private fabricUpdateProgressText(): Resource {
    if (this.fabricUpdatePhase === FABRIC_UPDATE_PHASE_META) {
      return $r('app.string.version_edit_fabric_update_progress_meta');
    }
    if (this.fabricUpdateTotal > 0) {
      return $r('app.string.version_edit_fabric_update_progress_download',
        this.fabricUpdateDone, this.fabricUpdateTotal);
    }
    return $r('app.string.version_edit_fabric_update_progress_download_plain');
  }

  /** 模组列表高度上限：按最多 6 行（默认字号行高 ~30vp + 行间 LAYOUT_SPACE_SMALL）计，超出在区域内滚动。 */
  private modListHeight(): number {
    const rows = Math.min(Math.max(this.fabricInfo.mods.length, 1), 6);
    return rows * 30 + rows * LAYOUT_SPACE_SMALL + LAYOUT_SPACE_SMALL;
  }

  /** 发行日期显示：releaseTime 为 ISO 串（如 2024-06-13T15:00:00+00:00），只取日期部分。 */
  private fmtReleaseDate(raw: string): string {
    if (raw.length <= 0) {
      return '/';
    }
    return raw.length >= 10 ? raw.substring(0, 10) : raw;
  }

  /**
   * 版本类型展示：原版 / Forge / NeoForge / Fabric / Legacy Fabric / 未知。
   * 「未知」= 有继承/补丁形态但加载器识别不出（Quilt / 整合包等我们暂不点名的 loader）。
   */
  private versionTypeLabel(v: GameVersion): Resource {
    if (v.loader === LOADER_LEGACY_FABRIC) {
      return $r('app.string.version_type_legacy_fabric');
    }
    if (v.loader === LOADER_FORGE) {
      return $r('app.string.version_type_forge');
    }
    if (v.loader === LOADER_NEO_FORGE) {
      return $r('app.string.version_type_neoforge');
    }
    if (v.loader === LOADER_FABRIC) {
      return $r('app.string.version_type_fabric');
    }
    if (v.form === VERSION_FORM_VANILLA) {
      return $r('app.string.version_type_vanilla');
    }
    return $r('app.string.version_type_unknown');
  }

  /** 编辑面板标题：`编辑版本 - <游戏目录昵称> - <实例名>`（无目录昵称时省略中段）。 */
  private editTitle(v: GameVersion): Resource {
    return this.editingDirName.length > 0
      ? $r('app.string.version_edit_title', this.editingDirName, v.id)
      : $r('app.string.version_edit_title_nofolder', v.id);
  }

  /**
   * JSON 路径显示：截去游戏根前缀，只显示游戏目录内的相对路径（如 `versions/<id>/<id>.json`）；
   * 不在根内（异常）时退回绝对路径。
   */
  private relJsonPath(v: GameVersion): string {
    const root = this.editingRoot;
    const path = v.jsonPath;
    if (root.length > 0 && path.startsWith(root)) {
      let rel = path.substring(root.length);
      if (rel.startsWith('/')) {
        rel = rel.substring(1);
      }
      if (rel.length > 0) {
        return rel;
      }
    }
    return path;
  }

  /**
   * 切换某版本的版本隔离：写 `editingRoot` 下该实例的 .hmmcraft 文件 → 更新 `editingSettings`；
   * 仅当面板目录仍是当前选中目录时顺带刷 state 镜像。写失败则从磁盘重读恢复 UI（不撒谎）。
   */
  private setIsolation(versionId: string, on: boolean): void {
    if (this.fabricUpdating) {
      return;
    }
    const root = this.editingRoot;
    if (root.length === 0) {
      return;
    }
    const next = new InstanceSettings(on, this.editingSettings.rendererBackend,
      this.editingSettings.glThreadEnabled, this.editingSettings.computeShaderMasked,
      this.editingSettings.javaEnv);
    if (!writeInstanceSettings(root, versionId, next)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write isolation failed for %{public}s', versionId);
      this.reloadEditingSettings();
      return;
    }
    this.editingSettings = next;
    this.syncStateMirrors();
    // 隔离开关直接改变运行目录 ⇒ mods 目录随之变化（版本目录/游戏根），重读模组信息。
    this.refreshFabricInfo();
    hilog.info(LOG_DOMAIN, LOG_TAG, 'isolation %{public}s = %{public}s',
      versionId, on ? 'on' : 'off');
  }

  /** 删除版本入口：二次确认（已启用隔离时额外告警存档/选项会一并删除）后再执行。 */
  private confirmDelete(v: GameVersion): void {
    if (this.fabricUpdating) {
      return;
    }
    // v 恒为面板实例 → 隔离态与面板同源（editingSettings），不再查 selected 目录的镜像。
    const isolated = this.editingSettings.isolation;
    this.getUIContext().showAlertDialog({
      title: $r('app.string.version_edit_delete'),
      message: isolated
        ? $r('app.string.version_edit_delete_message_isolated', v.id)
        : $r('app.string.version_edit_delete_message', v.id, v.id),
      primaryButton: {
        value: $r('app.string.common_cancel'),
        action: () => {
        },
        fontColor: $r('sys.color.white'),
        backgroundColor: $r('app.color.brand')
      },
      secondaryButton: {
        value: $r('app.string.common_delete'),
        action: () => {
          this.deleteVersion(v);
        },
        fontColor: $r('sys.color.white'),
        backgroundColor: $r('app.color.danger')
      },
    });
  }

  /**
   * 删除该版本：递归删 <gameRoot>/versions/<id>/（隔离时含存档/选项/日志，见确认文案），
   * 清理其持久化设置，收起编辑面板并刷新列表。assets/libraries 共享池不动。
   */
  private deleteVersion(v: GameVersion): void {
    // 兜底复检：按钮已按 gameRunning 禁用，但轮询有 ~2s 延迟，这里再实时判一次。
    if (this.state.gameRunning) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'delete abort: game running');
      return;
    }
    const root = this.editingRoot;
    if (root.length === 0) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'delete abort: no game root');
      return;
    }
    if (!deleteVersionDir(root, v.id)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'delete failed: %{public}s', v.id);
      this.getUIContext().showAlertDialog({
        message: $r('app.string.version_edit_delete_failed'),
      });
      return;
    }
    const settings = new SettingsTools(this.context());
    // 逐版本设置随实例目录一起删除（存 <gameRoot>/versions/<id>/.hmmcraft/），天然无孤儿键，
    // 也无需再判断"别的根是否还有同名实例"（旧全局按 id 存才会有那个撞键问题）。
    // 若"上次启动"正是这个版本，一并清理记录（否则"继续上次"会指向已删版本）。
    settings.clearLastLaunchIf(this.editingDirUri, v.id);
    this.state.refreshLastLaunch(this.context());
    // 面板目标实例已删 → 收起面板。用面板快照的目录比对（面板可能停在别的目录）。
    if (this.isEditingIn(v, this.editingDirUri)) {
      this.editingId = '';
      this.editingSettings = InstanceSettings.defaults();
    }
    this.state.refreshVersions();
    hilog.info(LOG_DOMAIN, LOG_TAG, 'deleted version %{public}s', v.id);
  }

  /** 渲染后端 Select 选项：推荐 / OpenGLv4（现代 / 桌面级）/ GL4ES（低版本 / 兼容，按版本自动）/ Vulkan（26.2+ / 实验）。 */
  private rendererOptions(): SelectOption[] {
    return [
      { value: $r('app.string.renderer_auto') },
      { value: $r('app.string.renderer_openglv4') },
      { value: $r('app.string.renderer_gl4es') },
      { value: $r('app.string.renderer_vulkan') },
    ];
  }

  /** 某版本当前渲染后端（auto/openglv4/gl4es）；无覆盖 = auto。读 state 镜像（行 key 用）。 */
  private rendererBackend(versionId: string): string {
    for (const o of this.state.overrides) {
      if (o.id === versionId) {
        return o.backend;
      }
    }
    return RENDERER_AUTO;
  }

  /** 面板渲染后端下拉索引（锚 `editingSettings`，不查 selected 目录镜像）。 */
  private editingRendererIndex(): number {
    const b = this.editingSettings.rendererBackend;
    if (b === RENDERER_ENV) {
      return 1;
    }
    if (b === RENDERER_ENV_GL4ES || b === RENDERER_BACKEND_GL4ES3) {
      return 2;
    }
    if (b === RENDERER_BACKEND_VULKAN) {
      return 3;
    }
    return 0;
  }

  private editingRendererValue(): Resource {
    const i = this.editingRendererIndex();
    if (i === 1) {
      return $r('app.string.renderer_openglv4');
    }
    if (i === 2) {
      return $r('app.string.renderer_gl4es');
    }
    if (i === 3) {
      return $r('app.string.renderer_vulkan');
    }
    return $r('app.string.renderer_auto');
  }

  /**
   * 该实例**实际会**用的渲染后端简称 —— 与 `GameLauncher` **同一套决策代码 + 同源入参**
   * （`rendererForVersion` 定 GL 侧；`vulkanBackendRequested` 定 Vulkan 是否真会被要求），
   * 故不必猜"自动"选了什么，也不会出现"选了 Vulkan 却显示 OpenGLv4"。
   */
  private editingRendererEffective(): Resource {
    const backend = this.editingSettings.rendererBackend;
    if (vulkanBackendRequested(this.editing.mcVersion, backend)) {
      return $r('app.string.renderer_vulkan_short');
    }
    return rendererForVersion(this.editing.mcVersion, backend).env === RENDERER_ENV_GL4ES
      ? $r('app.string.renderer_gl4es_short')
      : $r('app.string.renderer_openglv4_short');
  }

  // ---- 逐实例「Java 环境」下拉（与「渲染后端」同构；**选项由数据表生成** ⇒ 加第三套 JRE 不用改 UI） ----

  /** Java 环境 Select 选项：自动（推荐）+ 每一套**随包** JRE（[`BUNDLED_RUNTIMES`]）。 */
  private javaEnvOptions(): SelectOption[] {
    const opts: SelectOption[] = [{ value: $r('app.string.java_env_auto') }];
    for (const rt of BUNDLED_RUNTIMES) {
      opts.push({ value: javaRuntimeLabel(rt.id) });
    }
    return opts;
  }

  /** 面板 Java 环境下拉索引（0 = 自动；1.. = `BUNDLED_RUNTIMES` 顺序）。 */
  private editingJavaEnvIndex(): number {
    const id = this.editingSettings.javaEnv;
    for (let i = 0; i < BUNDLED_RUNTIMES.length; i++) {
      if (BUNDLED_RUNTIMES[i].id === id) {
        return i + 1;
      }
    }
    return 0;
  }

  private editingJavaEnvValue(): ResourceStr {
    const i = this.editingJavaEnvIndex();
    return i === 0 ? $r('app.string.java_env_auto') : javaRuntimeLabel(BUNDLED_RUNTIMES[i - 1].id);
  }

  /**
   * 该实例**实际会**用哪套 JRE —— 与 `GameLauncher` 的启动日志**同源**
   * （同一个 `resolveJavaRuntime`）⇒ 显示的主版本与启动日志一致。
   * 副行由两段拼成：`Java <主版本> · ` + **静态**提示 `java_env_mismatch_caveat`；
   * 逐段/逐选择依据不进 UI，只经 `reasonDiag` 进日志（见 `JavaPolicy` 段→依据台账）。
   */
  private editingJavaMajor(v: GameVersion): number {
    return resolveJavaRuntime(v.mcVersion, v.loader, this.editingSettings.javaEnv).runtime.javaMajor;
  }

  /** 切换某版本的 Java 环境（`auto` 或某套 JRE id）；写盘失败从磁盘重读（不撒谎）。 */
  private setJavaEnv(versionId: string, index: number): void {
    const javaEnv = index === 0 ? JAVA_ENV_AUTO : BUNDLED_RUNTIMES[index - 1].id;
    const root = this.editingRoot;
    if (root.length === 0) {
      return;
    }
    const next = new InstanceSettings(this.editingSettings.isolation,
      this.editingSettings.rendererBackend, this.editingSettings.glThreadEnabled,
      this.editingSettings.computeShaderMasked, javaEnv);
    if (!writeInstanceSettings(root, versionId, next)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write javaEnv failed for %{public}s', versionId);
      this.reloadEditingSettings();
      return;
    }
    this.editingSettings = next;
    hilog.info(LOG_DOMAIN, LOG_TAG, 'javaEnv %{public}s = %{public}s', versionId, javaEnv);
  }

  /**
   * 切换某版本的渲染后端：写 `editingRoot` 下该实例的 .hmmcraft 文件 → 更新 `editingSettings`；
   * 仅当面板目录仍是当前选中目录时顺带刷 state 镜像。写失败则从磁盘重读恢复 UI（不撒谎）。
   */
  private setRenderer(versionId: string, index: number): void {
    const backend = index === 1 ? RENDERER_ENV
      : (index === 2 ? RENDERER_BACKEND_GL4ES3
        : (index === 3 ? RENDERER_BACKEND_VULKAN : RENDERER_AUTO));
    const root = this.editingRoot;
    if (root.length === 0) {
      return;
    }
    const next = new InstanceSettings(this.editingSettings.isolation, backend,
      this.editingSettings.glThreadEnabled, this.editingSettings.computeShaderMasked,
      this.editingSettings.javaEnv);
    if (!writeInstanceSettings(root, versionId, next)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write renderer failed for %{public}s', versionId);
      this.reloadEditingSettings();
      return;
    }
    this.editingSettings = next;
    this.syncStateMirrors();
    hilog.info(LOG_DOMAIN, LOG_TAG, 'renderer %{public}s = %{public}s', versionId, backend);
  }

  /** 该版本的「线程化渲染」是否可用：**OpenGLv4（桌面 GL）与 GL4ES** 后端有效，其余后端灰化。 */
  private glThreadSupported(v: GameVersion): boolean {
    const env = rendererForVersion(v.mcVersion, this.editingSettings.rendererBackend).env;
    return env === RENDERER_ENV || env === RENDERER_ENV_GL4ES;
  }

  /** 切换「屏蔽 GL_ARB_compute_shader」（默认**开** = 屏蔽；关掉 = 用户知情承担崩溃风险）。 */
  private setComputeShader(versionId: string, on: boolean): void {
    const root = this.editingRoot;
    if (root.length === 0) {
      return;
    }
    const next = new InstanceSettings(this.editingSettings.isolation,
      this.editingSettings.rendererBackend, this.editingSettings.glThreadEnabled, on,
      this.editingSettings.javaEnv);
    if (!writeInstanceSettings(root, versionId, next)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write compute-shader failed for %{public}s', versionId);
      this.reloadEditingSettings();
      return;
    }
    this.editingSettings = next;
    this.syncStateMirrors();
    hilog.info(LOG_DOMAIN, LOG_TAG, 'compute-shader mask %{public}s = %{public}s',
      versionId, on ? 'on' : 'off');
  }

  /**
   * 切换某版本的「线程化渲染」：写 `editingRoot` 下该实例的 .hmmcraft 文件 → 更新 `editingSettings`；
   * 仅当面板目录仍是当前选中目录时顺带刷 state 镜像。写失败则从磁盘重读恢复 UI（不撒谎）。
   */
  private setGlThread(versionId: string, on: boolean): void {
    const root = this.editingRoot;
    if (root.length === 0) {
      return;
    }
    const next = new InstanceSettings(this.editingSettings.isolation,
      this.editingSettings.rendererBackend, on, this.editingSettings.computeShaderMasked,
      this.editingSettings.javaEnv);
    if (!writeInstanceSettings(root, versionId, next)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write glthread failed for %{public}s', versionId);
      this.reloadEditingSettings();
      return;
    }
    this.editingSettings = next;
    this.syncStateMirrors();
    hilog.info(LOG_DOMAIN, LOG_TAG, 'glthread %{public}s = %{public}s', versionId, on ? 'on' : 'off');
  }

  /** 授权当前选中目录：成功后刷新版本扫描。 */
  async authorizeSelected(): Promise<void> {
    const uri = this.state.selected;
    const ok = await authorizeDirectory(this.context(), uri);
    if (ok && !this.state.activated.includes(uri)) {
      this.state.activated = this.state.activated.concat(uri);
      this.state.refreshVersions();
    }
  }

  /** 启动门：需已选中账户（JRE 是否就绪不在预置门里，改在点启动后检查）。 */
  private accountReady(): boolean {
    return this.accountState.selectedId.length > 0;
  }

  /**
   * 启动选中版本：由 jsonPath 反推 .minecraft 根 → 弹独立游戏窗口 → 窗口内起 JVM。
   * jsonPath 形如 <root>/versions/<id>/<id>.json。
   *
   * 「该实例要用的那套 JRE 是否就绪」是**启动前**在 launchInMainProcess 里判的（不再是预置门）：
   * 未就绪时返回 LAUNCH_ERR_JRE_NOT_READY → 这里弹对话框（沿用既有解压入口）。
   */
  async launch(v: GameVersion): Promise<void> {
    const out = await launchInMainProcess(this.context(), v);
    if (out.code === LAUNCH_ERR_NO_ACCOUNT) {
      this.getUIContext().showAlertDialog({ message: $r('app.string.launch_precond_need_account') });
      return;
    }
    if (out.code === LAUNCH_ERR_JRE_NOT_READY) {
      promptJreNotReady(this.getUIContext(), out.jreRuntimeId, out.jreJavaMajor, out.jreNeedsUpgrade);
      return;
    }
    if (out.code === LAUNCH_ERR_MS_EXPIRED) {
      this.getUIContext().showAlertDialog({
        title: msAuthErrorTitle(out.msError),
        message: msAuthErrorText(out.msError),
      });
      return;
    }
    if (out.code !== LAUNCH_OK) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'launch aborted for %{public}s (code %{public}d)', v.id, out.code);
      this.getUIContext().showAlertDialog({ message: $r('app.string.launch_failed') });
      return;
    }
    // 记录"上次启动"，供"继续上次"按钮一键启动。
    new SettingsTools(this.context()).setLastLaunch(this.state.selected, v.id, v.jsonPath);
    this.state.refreshLastLaunch(this.context());
    hilog.info(LOG_DOMAIN, LOG_TAG, 'open game window for %{public}s', v.id);
  }

  /** 切换下载面板；不再自动拉清单（由用户选源后点「获取版本列表」）。 */
  private toggleDownload(): void {
    this.showDownload = !this.showDownload;
  }

  /** 安装阶段文案。 */
  private phaseText(): Resource {
    if (this.installer.phase === PHASE_FILES) {
      return $r('app.string.download_phase_files');
    }
    if (this.installer.phase === PHASE_ASSETS) {
      return $r('app.string.download_phase_assets');
    }
    if (this.installer.phase === PHASE_PROCESS) {
      return $r('app.string.download_phase_process');
    }
    return $r('app.string.download_phase_write');
  }

  /** 错误文案（按错误种类选资源）。 */
  private errorText(): Resource {
    if (this.installer.errorKind === INSTALL_ERR_NO_WRITE) {
      return $r('app.string.download_error_no_write');
    }
    if (this.installer.errorKind === INSTALL_ERR_FORGE_NO_INSTALLER) {
      // 逐构建的可操作文案：errorDetail 里放的就是构建名（见 InstallerState.installForge 的失败分支）。
      return $r('app.string.install_forge_no_installer', this.installer.errorDetail);
    }
    if (this.installer.errorKind === INSTALL_ERR_MANIFEST) {
      return $r('app.string.common_list_error');
    }
    return $r('app.string.download_error_install');
  }

  /** 下载源 Select 选项（镜像 / 官方）。 */
  private sourceOptions(): SelectOption[] {
    return [
      { value: $r('app.string.source_mirror') },
      { value: $r('app.string.source_official_mojang') },
    ];
  }

  /** 切换下载源：仅持久化并清空旧清单（不立即拉取，等用户点按钮）。 */
  private setDownloadSource(source: string): void {
    new SettingsTools(this.context()).setDownloadSource(source);
    this.installer.setSource(source);
  }

  /** 版本类型 Select 选项（正式版 / 快照 / 其他）。 */
  private typeOptions(): SelectOption[] {
    return [
      { value: $r('app.string.download_type_release') },
      { value: $r('app.string.download_type_snapshot') },
      { value: $r('app.string.download_type_other') },
    ];
  }

  private selectedTypeIndex(): number {
    if (this.installer.versionType === TYPE_SNAPSHOT) {
      return 1;
    }
    if (this.installer.versionType === TYPE_OTHER) {
      return 2;
    }
    return 0;
  }

  private typeValue(): Resource {
    const i = this.selectedTypeIndex();
    if (i === 1) {
      return $r('app.string.download_type_snapshot');
    }
    if (i === 2) {
      return $r('app.string.download_type_other');
    }
    return $r('app.string.download_type_release');
  }

  /** 切换版本类型：持久化 + 对已加载清单即时过滤（不重新拉取）。 */
  private setVersionType(index: number): void {
    const t = index === 1 ? TYPE_SNAPSHOT : (index === 2 ? TYPE_OTHER : TYPE_RELEASE);
    new SettingsTools(this.context()).setVersionType(t);
    this.installer.setVersionType(t);
  }

  // ---- mod loader 选择（原版 / Fabric / NeoForge / Forge）----

  /** 加载器 Select 选项（原版 / Fabric / NeoForge / Forge）。 */
  private loaderOptions(): SelectOption[] {
    return [
      { value: $r('app.string.version_type_vanilla') },
      { value: $r('app.string.version_type_fabric') },
      { value: $r('app.string.version_type_neoforge') },
      { value: $r('app.string.version_type_forge') },
    ];
  }

  private loaderIndex(): number {
    if (this.installer.loaderKind === LOADER_KIND_FABRIC) {
      return 1;
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      return 2;
    }
    return this.installer.loaderKind === LOADER_KIND_FORGE ? 3 : 0;
  }

  private loaderValue(): Resource {
    if (this.installer.loaderKind === LOADER_KIND_FABRIC) {
      return $r('app.string.version_type_fabric');
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      return $r('app.string.version_type_neoforge');
    }
    return this.installer.loaderKind === LOADER_KIND_FORGE
      ? $r('app.string.version_type_forge')
      : $r('app.string.version_type_vanilla');
  }

  /** NeoForge 的版本门槛：仅 1.20.2+（低于则不给拉列表/不提供安装）。 */
  private neoForgeSupported(): boolean {
    return compareVersionIds(this.installTargetId, NEO_FORGE_MIN_MC) >= 0;
  }

  /** Forge 的版本门槛：1.7–1.20.1（≤1.12.2 零 JVM；1.13–1.20.1 走 processor 链，见 installForgeVersion）。 */
  private forgeSupported(): boolean {
    return compareVersionIds(this.installTargetId, FORGE_MIN_MC) >= 0
      && compareVersionIds(this.installTargetId, FORGE_MAX_MC) <= 0;
  }

  /** 切换 mod loader 种类；切到某 loader 时拉取该游戏版本的列表（未拉过才拉）。 */
  private setLoaderKind(index: number): void {
    const kind = index === 1 ? LOADER_KIND_FABRIC
      : (index === 2 ? LOADER_KIND_NEO_FORGE : (index === 3 ? LOADER_KIND_FORGE : LOADER_KIND_VANILLA));
    this.installer.loaderKind = kind;
    if (kind === LOADER_KIND_FABRIC && this.installer.fabricLoadersGame !== this.installTargetId) {
      this.installer.refreshFabricLoaders(this.installTargetId);
    }
    if (kind === LOADER_KIND_NEO_FORGE && this.neoForgeSupported()
      && this.installer.neoLoadersGame !== this.installTargetId) {
      this.installer.refreshNeoLoaders(this.installTargetId);
    }
    if (kind === LOADER_KIND_FORGE && this.forgeSupported()
      && this.installer.forgeLoadersGame !== this.installTargetId) {
      this.installer.refreshForgeLoaders(this.installTargetId);
    }
  }

  /** 切换 Fabric 下载源（独立于版本源）：持久化 + 清列表 + 重拉。 */
  private setFabricSource(index: number): void {
    const src = index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR;
    new SettingsTools(this.context()).setFabricSource(src);
    this.installer.setFabricSource(src);
    this.installer.refreshFabricLoaders(this.installTargetId);
  }

  /**
   * 切换 Forge 下载源（独立于版本源；**Forge 制品来自 MinecraftForge，非 Mojang**）：持久化 + 清列表 + 重拉。
   * 与 setFabricSource 对称（同一套"改源 = 作废重拉"节奏）。
   */
  private setForgeSource(index: number): void {
    const src = index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR;
    new SettingsTools(this.context()).setForgeSource(src);
    this.installer.setForgeSource(src);
    this.installer.refreshForgeLoaders(this.installTargetId);
  }

  /**
   * 切换 NeoForge 下载源（独立于版本源；**NeoForge 制品来自 NeoForged，非 Mojang**）：持久化 + 清列表 + 重拉。
   * 与 setFabricSource / setForgeSource 对称。
   */
  private setNeoForgeSource(index: number): void {
    const src = index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR;
    new SettingsTools(this.context()).setNeoForgeSource(src);
    this.installer.setNeoForgeSource(src);
    this.installer.refreshNeoLoaders(this.installTargetId);
  }

  // 注：源/版本文案按 **loader 维度**组织（资源名以 loader 结尾），便于日后新增 loader。
  /** 当前 loader 的下载源（Forge = forgeSource；NeoForge = neoForgeSource；其余 = fabricSource；均独立于版本源）。 */
  private loaderSourceIndex(): number {
    return this.loaderSource() === SOURCE_OFFICIAL ? 1 : 0;
  }

  /** 当前 loader 自己的下载源字符串（= 其下拉应展示的值）。 */
  private loaderSource(): string {
    if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      return this.installer.forgeSource;
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      return this.installer.neoForgeSource;
    }
    return this.installer.fabricSource;
  }

  /**
   * 当前 loader 的「官方」源文案（按 loader 区分：Fabric=官方（FabricMC）/ Forge=官方（MinecraftForge）/
   * NeoForge=官方（NeoForged））——三家制品分别来自 FabricMC / MinecraftForge / NeoForged，都不是 Mojang。
   */
  private loaderOfficialSourceLabel(): Resource {
    if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      return $r('app.string.source_official_forge');
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      return $r('app.string.source_official_neoforge');
    }
    return $r('app.string.source_official_fabric');
  }

  /** 该 loader 的下载源下拉项（镜像 / 官方）。 */
  private loaderSourceOptions(): SelectOption[] {
    return [
      { value: $r('app.string.source_mirror') },
      { value: this.loaderOfficialSourceLabel() },
    ];
  }

  private loaderSourceValue(): Resource {
    return this.loaderSourceIndex() === 1
      ? this.loaderOfficialSourceLabel()
      : $r('app.string.source_mirror');
  }

  /** 该 loader 的版本号数组（Fabric = loader 版本；NeoForge = loader 版本；Forge = Forge 构建号）。 */
  private loaderVersionIds(): string[] {
    const out: string[] = [];
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      for (const l of this.installer.neoLoaders) {
        out.push(l.loaderVersion);
      }
    } else if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      for (const v of this.installer.forgeLoaders) {
        out.push(v);
      }
    } else {
      for (const l of this.installer.fabricLoaders) {
        out.push(l.version);
      }
    }
    return out;
  }

  /** 当前选中的 loader 版本号（空串 = 未选）。 */
  private selectedLoaderVersion(): string {
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      return this.installer.neoLoader;
    }
    return this.installer.loaderKind === LOADER_KIND_FORGE
      ? this.installer.forgeLoader
      : this.installer.fabricLoader;
  }

  /** loader 版本下拉项（全部版本进一个下拉，省空间）。 */
  private loaderVersionOptions(): SelectOption[] {
    const out: SelectOption[] = [];
    for (const v of this.loaderVersionIds()) {
      out.push({ value: v });
    }
    return out;
  }

  private loaderVersionIndex(): number {
    const list = this.loaderVersionIds();
    const sel = this.selectedLoaderVersion();
    for (let i = 0; i < list.length; i++) {
      if (list[i] === sel) {
        return i;
      }
    }
    return 0;
  }

  /** 选择某 loader 版本（按下拉索引）；按当前 loader 种类写回对应字段。 */
  private selectLoaderVersionByIndex(index: number): void {
    const list = this.loaderVersionIds();
    if (index < 0 || index >= list.length) {
      return;
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      this.installer.neoLoader = list[index];
    } else if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      this.installer.forgeLoader = list[index];
    } else {
      this.installer.fabricLoader = list[index];
    }
  }

  /** 「确认安装」是否可点：空闲 + 未运行 + 名合法 + （Fabric/NeoForge/Forge 时）已选 loader 版本。 */
  private canConfirmInstall(): boolean {
    if (this.installer.installingId.length > 0 || this.state.gameRunning) {
      return false;
    }
    if (this.instanceNameErrorKind() !== NAME_OK) {
      return false;
    }
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      // 门槛 + 已选 loader 版本（NeoForge 的安装执行 = processor 链，见 VersionInstaller）。
      return this.neoForgeSupported() && this.installer.neoLoader.length > 0;
    }
    if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      // 门槛 + 已选构建号（≤1.12.2 零 JVM 纯 ArkTS；1.13–1.20.1 走 processor 链，见 VersionInstaller）。
      return this.forgeSupported() && this.installer.forgeLoader.length > 0;
    }
    if (this.installer.loaderKind === LOADER_KIND_FABRIC && this.installer.fabricLoader.length === 0) {
      return false;
    }
    return true;
  }

  /** 字节数格式化（进度显示用；动态数据，非 UI 文案）。 */
  private fmtSize(bytes: number): string {
    if (bytes <= 0) {
      return '0 B';
    }
    const kb = 1024;
    const mb = kb * 1024;
    if (bytes < kb) {
      return `${bytes} B`;
    }
    if (bytes < mb) {
      return `${(bytes / kb).toFixed(1)} KB`;
    }
    return `${(bytes / mb).toFixed(1)} MB`;
  }

  /** 打开某远程版本的"设置实例名"安装面板（默认名 = 版本号）。 */
  private openInstallPanel(remote: RemoteVersion): void {
    this.installTargetRef = remote;
    this.installTargetId = remote.id;
    this.installName = remote.id;
    // 每次打开重置为原版；Fabric 源持久化，loader 列表按需重拉。
    // reset*Loaders 同时作废在途请求，避免上一个版本的在途响应污染本面板。
    this.installer.loaderKind = LOADER_KIND_VANILLA;
    this.installer.resetFabricLoaders();
    this.installer.resetNeoLoaders();
    this.installer.resetForgeLoaders();
    this.installer.errorKind = INSTALL_ERR_NONE;
    this.installer.errorDetail = '';
  }

  /** 关闭"设置实例名"安装面板。 */
  private closeInstallPanel(): void {
    this.installTargetRef = null;
    this.installTargetId = '';
  }

  /** 实例名校验结果：NAME_OK / NAME_INVALID / NAME_CONFLICT（`versions/<名>` 已存在）。 */
  private instanceNameErrorKind(): number {
    const name = this.installName.trim();
    if (!isValidInstanceName(name)) {
      return NAME_INVALID;
    }
    const root = resolveGameRoot(this.state.selected);
    if (root.length > 0 && versionDirExists(root, name)) {
      return NAME_CONFLICT;
    }
    return NAME_OK;
  }

  /** 确认安装：名称合法且不冲突、游戏未运行；**需工具 JVM 的形态**（NeoForge / Forge ≥1.13）其 JRE 已就绪才真正安装。 */
  private async confirmInstall(): Promise<void> {
    const remote = this.installTargetRef;
    if (remote === null || !this.canConfirmInstall()) {
      return;
    }
    const kind = this.installer.loaderKind;
    const name = this.installName.trim();
    // NeoForge / Forge ≥1.13 安装期会起**工具 JVM**（`:neoinstall` 独立进程，无 UI ⇒ 对话框只能在这里弹）。
    // ★ 工具 JVM 用**哪套 JRE = 与启动路径同一处解析**：`JavaPolicy.resolveJavaRuntime(MC 版本, loader, 覆盖)`
    //   （`GameLauncher.resolveLaunchRuntime` / `checkLaunchJre` 内部也调它；目标实例尚未创建 ⇒ 无实例覆盖，
    //   传 AUTO）。故安装器与将来启动该实例跑的是**同一套**，不存在"第二事实源"。
    //   目标 (mcVersion, loader) 取自**安装面板当前选择**：`remote.id`（选中的 MC 版本）+ 对应 loader。
    // 就绪判据 = 同一处 `runtimeStatus`（与「Java 环境」区、启动前检查同源）。未就绪 ⇒ 弹与启动同一个
    // 对话框并**保留安装面板**（准备完成后用户再点一次「确认安装」即可，见 LaunchJrePrompt.prepareJre）。
    // Forge ≤1.12.2 是**零 JVM**（纯 ArkTS）⇒ 不加 JRE 前置；只有 Forge ≥1.13 才要求（用版本比较，不写死字符串）。
    let toolRuntimeId = '';
    const needsToolJvm = kind === LOADER_KIND_NEO_FORGE
      || (kind === LOADER_KIND_FORGE && compareVersionIds(remote.id, FORGE_JVM_MIN_MC) >= 0);
    if (needsToolJvm) {
      const loaderForJre = kind === LOADER_KIND_NEO_FORGE ? LOADER_NEO_FORGE : LOADER_FORGE;
      const toolRuntime = resolveJavaRuntime(remote.id, loaderForJre, JAVA_ENV_AUTO).runtime;
      const toolJre = runtimeStatus(this.context().filesDir, toolRuntime);
      if (!toolJre.installed) {
        promptJreNotReady(this.getUIContext(), toolRuntime.id, toolRuntime.javaMajor,
          toolJre.needsUpgrade, JRE_ACTION_INSTALL);
        return;
      }
      toolRuntimeId = toolRuntime.id;
    }
    this.closeInstallPanel();
    if (kind === LOADER_KIND_NEO_FORGE) {
      await this.installNeoForgeRemote(remote, name, toolRuntimeId);
    } else if (kind === LOADER_KIND_FORGE) {
      await this.installForgeRemote(remote, name, toolRuntimeId);
    } else if (kind === LOADER_KIND_FABRIC) {
      await this.installFabricRemote(remote, name);
    } else {
      await this.installRemote(remote, name);
    }
  }

  /**
   * 把某远程版本安装为实例 `versions/<instanceName>/`；完成后刷新版本列表。
   * 安装前校验目录写权限（授权失效时不能写，UI 明确提示）。
   */
  async installRemote(remote: RemoteVersion, instanceName: string): Promise<void> {
    const root = resolveGameRoot(this.state.selected);
    if (root.length === 0) {
      // 兜底：解析不出目录时给出可见错误，而不是静默无反应。
      this.installer.errorKind = INSTALL_ERR_INSTALL;
      this.installer.errorDetail = '';
      return;
    }
    if (!canWriteDirectory(root)) {
      this.installer.errorKind = INSTALL_ERR_NO_WRITE;
      this.installer.errorDetail = '';
      return;
    }
    const ok = await this.installer.install(root, remote, instanceName);
    if (ok) {
      // 与 HMCL 一致（enableIsolation）：新装实例默认开启版本隔离（游戏数据落 versions/<id>/）。
      // 写进实例自己的 .hmmcraft 文件；隔离镜像由随后的 refreshVersions() 重建。
      const s = InstanceSettings.defaults();
      s.isolation = true;
      if (!writeInstanceSettings(root, instanceName, s)) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'write default isolation failed for %{public}s', instanceName);
      }
    }
    this.state.refreshVersions();
  }

  /**
   * 安装 Fabric 实例（**单实例、HMCL 补丁式**）：版本资产按版本源、Fabric 资产按 loader 源（独立）。
   * 安装前同样校验目录写权限；成功后默认开启隔离并刷新列表。
   */
  async installFabricRemote(remote: RemoteVersion, instanceName: string): Promise<void> {
    const root = resolveGameRoot(this.state.selected);
    if (root.length === 0) {
      this.installer.errorKind = INSTALL_ERR_INSTALL;
      this.installer.errorDetail = '';
      return;
    }
    if (!canWriteDirectory(root)) {
      this.installer.errorKind = INSTALL_ERR_NO_WRITE;
      this.installer.errorDetail = '';
      return;
    }
    const ok = await this.installer.installFabric(root, remote, instanceName);
    if (ok) {
      // 与 HMCL 一致（enableIsolation）：新装实例默认开启版本隔离；写实例自己的 .hmmcraft 文件。
      const s = InstanceSettings.defaults();
      s.isolation = true;
      if (!writeInstanceSettings(root, instanceName, s)) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'write default isolation failed for %{public}s', instanceName);
      }
    }
    this.state.refreshVersions();
  }

  /**
   * 安装 NeoForge 实例（**仅 1.20.2+**；installer 只作数据容器、processor 链见 VersionInstaller）。
   * 安装前校验写权限；成功后默认开启隔离并刷新列表。
   * `jreId` = `confirmInstall` 按 (MC 版本 × NeoForge) 解析出的**工具 JVM 那套 JRE id**，一路传到
   * `:neoinstall`（见 `NeoInstallAbility`）⇒ 安装期与启动期同源，不写死现代套。
   */
  async installNeoForgeRemote(remote: RemoteVersion, instanceName: string, jreId: string): Promise<void> {
    const root = resolveGameRoot(this.state.selected);
    if (root.length === 0) {
      this.installer.errorKind = INSTALL_ERR_INSTALL;
      this.installer.errorDetail = '';
      return;
    }
    if (!canWriteDirectory(root)) {
      this.installer.errorKind = INSTALL_ERR_NO_WRITE;
      this.installer.errorDetail = '';
      return;
    }
    const ok = await this.installer.installNeoForge(this.context(), root, this.state.selected, remote,
      instanceName, jreId);
    if (ok) {
      // 与 HMCL 一致：新装实例默认开启版本隔离。
      const s = InstanceSettings.defaults();
      s.isolation = true;
      if (!writeInstanceSettings(root, instanceName, s)) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'write default isolation failed for %{public}s', instanceName);
      }
    }
    this.state.refreshVersions();
  }

  /**
   * 安装 Forge 实例（**MC 1.7–1.20.1**；installer jar 只作数据容器）。
   * ≤1.12.2 全程在 ArkTS 内完成（不起工具 JVM）；1.13–1.20.1 走 processor 链（工具 JVM），
   * `jreId` = `confirmInstall` 按 (MC 版本 × Forge) 解析出的那套 JRE（≥1.13 时非空，一路传到 `:neoinstall`）。
   * 安装前校验写权限；成功后默认开启隔离并刷新列表（与其它 loader 同）。
   */
  async installForgeRemote(remote: RemoteVersion, instanceName: string, jreId: string): Promise<void> {
    const root = resolveGameRoot(this.state.selected);
    if (root.length === 0) {
      this.installer.errorKind = INSTALL_ERR_INSTALL;
      this.installer.errorDetail = '';
      return;
    }
    if (!canWriteDirectory(root)) {
      this.installer.errorKind = INSTALL_ERR_NO_WRITE;
      this.installer.errorDetail = '';
      return;
    }
    const ok = await this.installer.installForge(this.context(), root, this.state.selected, remote,
      instanceName, jreId);
    if (ok) {
      // 与 HMCL 一致：新装实例默认开启版本隔离。
      const s = InstanceSettings.defaults();
      s.isolation = true;
      if (!writeInstanceSettings(root, instanceName, s)) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'write default isolation failed for %{public}s', instanceName);
      }
    }
    this.state.refreshVersions();
  }

  /**
   * 版本「编辑」面板（渲染在版本列表**上方**、列表之外；同一时刻只展开一个）。
   * 字段：版本类型 / JSON / 发行日期 / 渲染后端 / 版本隔离 / 删除版本。不含改名。
   */
  @Builder
  editPanel() {
    Column({ space: LAYOUT_SPACE_SMALL }) {
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text(this.editTitle(this.editing));
          // 次要元信息
          Flex({
            space: { cross: LengthMetrics.vp(LAYOUT_SPACE_SMALL), main: LengthMetrics.vp(LAYOUT_SPACE_SMALL) },
            wrap: FlexWrap.Wrap
          }) {
            Text(this.versionTypeLabel(this.editing));
            Text($r('app.string.versions_jre_major', this.editing.javaVersion));
            Text(this.fmtReleaseDate(this.editing.releaseTime));
            Text(this.relJsonPath(this.editing));
          }
          .width('100%')
          .opacity(OPACITY_SECONDARY);
        }
        .alignItems(HorizontalAlign.Start)
        .layoutWeight(1);
        Button($r('app.string.icon_done'))
          .enabled(!this.fabricUpdating)
          .onClick(() => {
            if (!this.fabricUpdating) {
              this.editingId = '';
              this.resetFabricArea();
            }
          });
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      Divider().padding({ top: LAYOUT_SPACE_SMALL });

      // 版本隔离（标题 + 说明放进一个 Column，与右侧开关并列）
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_isolation_label'));
          Text($r('app.string.version_edit_isolation_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Toggle({ type: ToggleType.Switch, isOn: this.editingSettings.isolation })
          .onChange((isOn: boolean) => {
            this.setIsolation(this.editing.id, isOn);
          });
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // 渲染后端（逐版本）：推荐 / OpenGLv4 / GL4ES（低版本 / 兼容）
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_renderer_label'));
          // 副行 = **生效后端** · 原提示（与启动日志同源、同一个 rendererForVersion）
          Text() {
            Span(this.editingRendererEffective());
            Span($r('app.string.common_sep_dot'));
            Span($r('app.string.version_edit_renderer_hint'));
          }
          .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.rendererOptions())
          .width('auto')
          .selected(this.editingRendererIndex())
          .value(this.editingRendererValue())
          .onSelect((index: number) => {
            this.setRenderer(this.editing.id, index);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'));
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // Java 环境（逐版本）：自动（推荐：交给 JavaPolicy 按 MC 版本 × 加载器选）/ 指定某套 JRE。
      // 副行显示**实际会用的那套**（与启动日志同源、同一个 resolveJavaRuntime）⇒ 不必猜"自动"选了什么；提示句为静态。
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_java_label'));
          Text() {
            Span($r('app.string.java_policy_effective_fmt', this.editingJavaMajor(this.editing)));
            Span($r('app.string.java_env_mismatch_caveat'));
          }
          .opacity(OPACITY_SECONDARY)
          .maxLines(2);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.javaEnvOptions())
          .width('auto')
          .selected(this.editingJavaEnvIndex())
          .value(this.editingJavaEnvValue())
          .onSelect((index: number) => {
            this.setJavaEnv(this.editing.id, index);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'));
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // 线程化渲染（逐版本）：**对 OpenGLv4（桌面 GL）与 GL4ES 后端生效** —— 其它后端**灰化提示**
      // （仍可编辑，值照存；只是启动时不会生效，见 GameLauncher 的 renderer.env 门控）。
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_glthread_label'))
            .opacity(this.glThreadSupported(this.editing) ? 1 : OPACITY_SECONDARY);
          Text($r('app.string.version_edit_glthread_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Toggle({ type: ToggleType.Switch, isOn: this.editingSettings.glThreadEnabled })
          .onChange((isOn: boolean) => {
            this.setGlThread(this.editing.id, isOn);
          });
      }
      .opacity(this.glThreadSupported(this.editing) ? 1 : OPACITY_SECONDARY)
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // 屏蔽 GL_ARB_compute_shader（逐版本）：**默认开 = 屏蔽该能力**（本机驱动编译 compute 着色器不稳，
      // 见 notes 20-design/render/gl-common/1.21.1崩溃-两条链与随包规避-方案.md §1 与 `GL能力屏蔽-规范.md`）。关掉 = 不屏蔽（两层都不下发），
      // 模组可用 compute，但本机可能直接崩 ⇒ 用户知情承担。开关状态与 `MEOW_MASK_EXTENSIONS` 的"设/不设"
      // 一致；仅在"本该屏蔽"的场景（Kirin + 现代渲染路径）有区别，其它场景值照存、不生效（与上面 glthread
      // 同一种"灰化提示不禁用"的处理方式）。
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_compute_label'));
          Text($r('app.string.version_edit_compute_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Toggle({ type: ToggleType.Switch, isOn: this.editingSettings.computeShaderMasked })
          .onChange((isOn: boolean) => {
            this.setComputeShader(this.editing.id, isOn);
          });
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // 模组管理（参考 HMCL：组件版本/更换 + 模组列表）。
      // 仅 Fabric 系实例展示；原版 / Forge / NeoForge 等目前不支持的实例整块不显示。
      // 位于底部「打开文件夹 / 删除版本」操作行分隔线的上方。
      if (this.showAddonsSection()) {
        Divider().padding({ top: LAYOUT_SPACE_SMALL });

        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.version_edit_mods_title'))
            .fontWeight(FontWeight.Bold);

          // Fabric Loader 行：当前版本 + 更新入口。
          Row({ space: LAYOUT_SPACE }) {
            Column({ space: LAYOUT_SPACE_SMALL }) {
              Text($r('app.string.version_edit_fabric_label'));
              // 当前版本 · 运行中提示 · 更新完成提示：同一行（分隔符同上方渲染/Java 行，用 common_sep_dot）。
              Text() {
                Span(this.fabricVersionText());
                if (this.fabricInfo.fabricUpdatable && this.state.gameRunning) {
                  Span($r('app.string.common_sep_dot'));
                  Span($r('app.string.version_edit_fabric_update_running'));
                }
                if (this.fabricUpdateSuccess.length > 0 && !this.fabricUpdateOpen) {
                  Span($r('app.string.common_sep_dot'));
                  Span($r('app.string.version_edit_fabric_update_success'));
                }
              }
              .opacity(OPACITY_SECONDARY)
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis });
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start);
            if (this.fabricInfo.fabricUpdatable) {
              Button(this.fabricUpdateOpen
                ? $r('app.string.version_edit_fabric_update_close')
                : $r('app.string.version_edit_fabric_update_button'))
                .enabled(!this.fabricUpdating && !this.state.gameRunning)
                .onClick(() => this.toggleFabricUpdate());
            }
          }
          .width('100%')
          .alignItems(VerticalAlign.Center);

          // 更新 Fabric 选择器：取 Fabric meta 版本列表 → 选目标 → 确认 old→new → 下载并替换组件补丁。
          if (this.fabricInfo.fabricUpdatable && this.fabricUpdateOpen) {
            Column({ space: LAYOUT_SPACE_SMALL }) {
              if (this.fabricUpdateLoading) {
                Text($r('app.string.version_edit_fabric_update_loading'))
                  .opacity(OPACITY_SECONDARY);
              } else if (this.fabricUpdateLoadError.length > 0) {
                Row({ space: LAYOUT_SPACE_SMALL }) {
                  Text($r('app.string.version_edit_fabric_update_load_failed', this.fabricUpdateLoadError))
                    .fontColor($r('app.color.danger'))
                    .layoutWeight(1)
                    .maxLines(2)
                    .textOverflow({ overflow: TextOverflow.Ellipsis });
                  Button($r('app.string.version_edit_fabric_update_retry'))
                    .enabled(!this.fabricUpdateLoading)
                    .onClick(() => {
                      this.loadFabricTargets();
                    });
                }
                .width('100%')
                .alignItems(VerticalAlign.Center);
              } else if (this.fabricUpdateTargets.length === 0) {
                Text($r('app.string.version_edit_fabric_update_versions_empty'))
                  .opacity(OPACITY_SECONDARY);
              } else {
                // 目标版本区：仿照上方游戏选项行（左侧「标签 + 说明」纵向一组，右侧下拉）。
                Row({ space: LAYOUT_SPACE }) {
                  Column({ space: LAYOUT_SPACE_SMALL }) {
                    Text($r('app.string.version_edit_fabric_update_target'));
                    if (this.fabricUpdating) {
                      Text(this.fabricUpdateProgressText())
                        .opacity(OPACITY_SECONDARY);
                    } else if (this.fabricUpdateTarget === this.fabricInfo.fabricVersion) {
                      Text($r('app.string.version_edit_fabric_update_latest_hint'))
                        .opacity(OPACITY_SECONDARY);
                    } else if (this.fabricUpdateTarget.length > 0) {
                      Text(this.fabricInfo.fabricVersion.length > 0
                        ? $r('app.string.version_edit_fabric_update_choose',
                          this.fabricInfo.fabricVersion, this.fabricUpdateTarget)
                        : $r('app.string.version_edit_fabric_update_choose_unknown', this.fabricUpdateTarget))
                        .opacity(OPACITY_SECONDARY);
                    }
                  }
                  .layoutWeight(1)
                  .alignItems(HorizontalAlign.Start);
                  Select(this.fabricTargetOptions())
                    .width('auto')
                    .selected(this.fabricTargetIndex())
                    .value(this.fabricUpdateTarget)
                    .enabled(!this.fabricUpdating)
                    .onSelect((index: number) => {
                      if (!this.fabricUpdating && index >= 0 && index < this.fabricUpdateTargets.length) {
                        this.fabricUpdateTarget = this.fabricUpdateTargets[index].version;
                        this.fabricUpdateError = '';
                      }
                    })
                    .selectedOptionBgColor($r('app.color.brand_bg'))
                    .selectedOptionFontColor($r('app.color.brand'));
                }
                .width('100%')
                .alignItems(VerticalAlign.Center);

                if (!this.fabricUpdating) {
                  Row({ space: LAYOUT_SPACE_SMALL }) {
                    Button($r('app.string.common_cancel'))
                      .onClick(() => this.toggleFabricUpdate());
                    Button($r('app.string.version_edit_fabric_update_confirm'))
                      .enabled(this.canConfirmFabricUpdate())
                      .onClick(() => this.confirmFabricUpdate());
                  }
                  .width('100%')
                  .justifyContent(FlexAlign.End);
                }
                if (this.fabricUpdateError.length > 0) {
                  Text($r('app.string.version_edit_fabric_update_failed', this.fabricUpdateError))
                    .fontColor($r('app.color.danger'))
                    .maxLines(2)
                    .textOverflow({ overflow: TextOverflow.Ellipsis });
                }
              }
            }
            .width('100%')
            .alignItems(HorizontalAlign.Start);
          }

          // 模组信息（只读展示）：左侧「模组 + 数量摘要」，右侧展开/收起；列表默认收起。
          Row({ space: LAYOUT_SPACE }) {
            Column({ space: LAYOUT_SPACE_SMALL }) {
              Text($r('app.string.version_edit_mods_label'));
              if (this.fabricInfo.mods.length > 0) {
                Text($r('app.string.version_edit_mods_summary',
                  this.fabricInfo.mods.length, this.fabricInfo.modsEnabled, this.fabricInfo.modsDisabled))
                  .opacity(OPACITY_SECONDARY);
              } else {
                Text($r('app.string.version_edit_mods_empty'))
                  .opacity(OPACITY_SECONDARY);
              }
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start);
            if (this.fabricInfo.mods.length > 0) {
              Button(this.modsExpanded
                ? $r('app.string.version_edit_mods_collapse')
                : $r('app.string.version_edit_mods_expand'))
                .onClick(() => {
                  this.modsExpanded = !this.modsExpanded;
                });
            }
          }
          .width('100%')
          .alignItems(VerticalAlign.Center);

          if (this.modsExpanded && this.fabricInfo.mods.length > 0) {
            Scroll() {
              // 行间留 LAYOUT_SPACE_SMALL（与项目内文字组间距一致），避免模组名一行行贴在一起。
              Column({ space: LAYOUT_SPACE_SMALL }) {
                Repeat<FabricModInfo>(this.fabricInfo.mods)
                  .each((obj: RepeatItem<FabricModInfo>) => {
                    Row({ space: LAYOUT_SPACE_SMALL }) {
                      Text(obj.item.name)
                        .maxLines(1)
                        .textOverflow({ overflow: TextOverflow.Ellipsis })
                        .layoutWeight(1)
                        .opacity(obj.item.enabled ? 1 : OPACITY_SECONDARY);
                      if (!obj.item.enabled) {
                        Text($r('app.string.version_edit_mods_disabled_tag'))
                          .opacity(OPACITY_SECONDARY);
                      }
                    }
                    .width('100%')
                    .alignItems(VerticalAlign.Center);
                  })
                  .key((m: FabricModInfo) => `${m.enabled ? 'e' : 'd'}:${m.name}`);
              }
              .width('100%');
            }
            .width('100%')
            .height(this.modListHeight());
          }
        }
        .width('100%')
        .alignItems(HorizontalAlign.Start);
      }

      Divider().padding({ top: LAYOUT_SPACE_SMALL, bottom: LAYOUT_SPACE_SMALL });

      // 操作行：左「打开文件夹」（在系统文件管理器中打开该实例目录） / 右「删除版本」（危险）
      Row({ space: LAYOUT_SPACE }) {
        Button($r('app.string.icon_open_folder'))
          .onClick(() => {
            // 目标目录用「已授权目录 URI + 相对子路径」拼出（文件管理器认 URI 命名空间）。
            showInFiles(versionDirUri(this.editingDirUri, this.editing.id), this.context());
          });
        Button($r('app.string.version_edit_delete'))
          .backgroundColor($r('app.color.danger'))
          .enabled(!this.state.gameRunning && !this.fabricUpdating)
          .onClick(() => this.confirmDelete(this.editing));
      }
      .width('100%')
      .justifyContent(FlexAlign.SpaceBetween);
    }
    .padding(LAYOUT_PADDING_SMALL)
    .backgroundColor($r('app.color.brand_bg'))
    .borderRadius(BORDER_RADIUS)
    .width('100%')
    .alignItems(HorizontalAlign.Start);
  }

  build() {
    Column({ space: LAYOUT_SPACE }) {
      Text($r('app.string.versions_title'))
        .fontWeight(FontWeight.Bold);

      if (this.state.selected.length === 0) {
        // 未选目录：无法确定扫描目标
        Text($r('app.string.versions_need_select'));
      } else if (!this.state.isSelectedActivated()) {
        // 已选但未授权：读不了目录，只给授权入口
        Text($r('app.string.versions_need_authorize'));
        Button($r('app.string.common_activate'))
          .onClick(() => this.authorizeSelected());
      } else {
        // 已授权：版本列表 + 刷新按钮
        if (this.state.versions.length === 0) {
          Text($r('app.string.versions_empty'));
        }
        if (!this.accountReady()) {
          Text($r('app.string.launch_precond_need_account'))
            .opacity(OPACITY_SECONDARY)
            .width('100%');
        }
        if (this.state.gameRunning) {
          Text($r('app.string.launch_precond_game_running'))
            .opacity(OPACITY_SECONDARY)
            .width('100%');
        }
        // 版本「编辑」面板：渲染在版本列表**上方**（列表之外），同一时刻只展开一个。
        if (this.editingId.length > 0) {
          this.editPanel();
        }
        // 多列布局：版本卡片按断点自适应 1~4 列（宽窗口一行显示多个，提升空间利用率）。
        // 用 GridRow/GridCol（非滚动、高度自适应）而非 WaterFlow：本页在 Index 的外层 Scroll 内，
        // WaterFlow 自身是滚动容器，嵌套会与其抢手势/需固定高，故取栅格方案。
        // 断点参照物必须用 ComponentSize（按本容器宽度）：宽屏时账户区左移为侧栏，主区变窄，
        // 若按 WindowSize（窗口）算会误判为"宽"→ 列数偏多 → 卡片被压到省略号。
        GridRow({
          columns: 12,
          gutter: { x: LAYOUT_SPACE, y: LAYOUT_SPACE },
          breakpoints: { value: ['520vp', '840vp', '1280vp'], reference: BreakpointsReference.ComponentSize }
        }) {
          Repeat<GameVersion>(this.state.versions)
            .each((obj: RepeatItem<GameVersion>) => {
              // span 相对 12 列：窄 1 列 / 中 2 列 / 宽 3 列 / 更宽 4 列
              GridCol({ span: { xs: 12, sm: 6, md: 4, lg: 3 } }) {
                Column({ space: LAYOUT_SPACE_SMALL }) {
                  Row({ space: LAYOUT_SPACE }) {
                    Column() {
                      // 版本 id 独占主行
                      Text(obj.item.id)
                        .width('100%')
                        .maxLines(1)
                        .textOverflow({ overflow: TextOverflow.Ellipsis });
                      // 副行：游戏类型（原版 / Fabric / 未知…）；不再显示 JRE 大版本（用户 2026-09-29 要求去掉）
                      Text(this.versionTypeLabel(obj.item))
                        .width('100%')
                        .opacity(OPACITY_SECONDARY);
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start);
                    // 行内操作：编辑 / 完成（展开该版本的编辑面板）
                    Button(this.editLabel(obj.item))
                      .onClick(() => {
                        this.toggleEdit(obj.item);
                      });
                    // 启动：无账户 / 游戏已在运行时禁用，避免空启动/重复开。
                    // JRE 就绪**不再**在这里预置（改在点启动后检查，未就绪弹对话框，见 launch）。
                    Button($r('app.string.icon_launch'))
                      .enabled(this.accountReady() && !this.state.gameRunning)
                      .onClick(() => {
                        this.launch(obj.item);
                      });
                  }
                  .width('100%')
                  .alignItems(VerticalAlign.Center);
                  // 编辑面板已移至版本列表上方（见同文件的 editPanel @Builder），卡片内不再内联展开。
                }
                .padding(LAYOUT_PADDING_SMALL)
                .backgroundColor($r('app.color.brand_bg'))
                .borderRadius(BORDER_RADIUS)
                .width('100%')
                .alignItems(HorizontalAlign.Start);
              };
            })
            // key 里带上所属游戏目录与"本行是否编辑中"：Repeat 按同 key 复用行时不重跑 item builder，
            // 展开/收起（以及切换展开目标、切换游戏目录）必须让该行重建，才会重新求值按钮文案与面板的 if。
            .key((v: GameVersion) => `${this.state.selected}:${v.id}:${this.state.versionEpoch}:${this.isEditingIn(v, this.state.selected) ? 'edit' : ''}:${this.rendererBackend(v.id)}`);
        }
        .width('100%')
        .alignItems(ItemAlign.Start);
        Row({ space: LAYOUT_SPACE }) {
          Button($r('app.string.common_refresh'))
            .onClick(() => this.state.refreshVersions());
          // 下载面板开关：与版本行"编辑/完成"同款的显隐按钮
          Button(this.showDownload
            ? $r('app.string.download_close')
            : $r('app.string.common_download'))
            .onClick(() => this.toggleDownload());
        }
        .width('100%')
        .alignItems(VerticalAlign.Center);
        // 下载面板：列出远程版本，逐个安装（同一时刻只允许一个安装任务）
        if (this.showDownload) {
          Column({ space: LAYOUT_SPACE }) {
            Column({ space: LAYOUT_SPACE }) {
              Text($r('app.string.download_panel_title'))
                .fontWeight(FontWeight.Bold);
              // 下载源 + 手动拉取：先选源，点「获取版本列表」再拉（海外可先切官方）
              Row({ space: LAYOUT_SPACE }) {
                Select(this.sourceOptions())
                  .selected(this.installer.source === SOURCE_OFFICIAL ? 1 : 0)
                  .value(this.installer.source === SOURCE_OFFICIAL
                    ? $r('app.string.source_official_mojang')
                    : $r('app.string.source_mirror'))
                  .onSelect((index: number) => {
                    this.setDownloadSource(index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR);
                  })
                  .selectedOptionBgColor($r('app.color.brand_bg'))
                  .selectedOptionFontColor($r('app.color.brand'))
                  .enabled(this.installer.installingId.length === 0)
                  .layoutWeight(1);
                Button($r('app.string.common_list_fetch'))
                  .enabled(this.installer.installingId.length === 0
                    && !this.installer.manifestLoading)
                  .onClick(() => this.installer.refreshManifest());
                // 版本类型：正式版 / 快照 / 其他（对已拉清单即时过滤）
                Select(this.typeOptions())
                  .selected(this.selectedTypeIndex())
                  .value(this.typeValue())
                  .onSelect((index: number) => {
                    this.setVersionType(index);
                  })
                  .selectedOptionBgColor($r('app.color.brand_bg'))
                  .selectedOptionFontColor($r('app.color.brand'))
                  .enabled(this.installer.installingId.length === 0)
                  .layoutWeight(1);
              }
              .width('100%')
              .alignItems(VerticalAlign.Center);
            }
            .padding(LAYOUT_PADDING_SMALL)
            .backgroundColor($r('app.color.brand_bg'))
            .borderRadius(BORDER_RADIUS)
            .width('100%')
            .alignItems(HorizontalAlign.Start);
            // 「设置实例名」安装面板（对齐 HMCL：安装时给实例起名，名称即 versions/<名> 目录名）
            if (this.installTargetId.length > 0) {
              Column({ space: LAYOUT_SPACE }) {
                // Confirm & Cancel
                Row({ space: LAYOUT_SPACE }) {
                  Column({ space: LAYOUT_SPACE_SMALL }) {
                    Text($r('app.string.download_instance_settings'));
                    Text($r('app.string.download_instance_for', this.installTargetId))
                      .opacity(OPACITY_SECONDARY);
                  }
                  .alignItems(HorizontalAlign.Start)
                  .layoutWeight(1);
                  Button($r('app.string.download_confirm_install'))
                    .enabled(this.canConfirmInstall())
                    .onClick(() => this.confirmInstall());
                  Button($r('app.string.common_cancel'))
                    .onClick(() => this.closeInstallPanel());
                }
                .width('100%');
                Row({ space: LAYOUT_SPACE }) {
                  TextInput({
                    text: this.installName,
                    placeholder: $r('app.string.download_instance_placeholder')
                  })
                    .layoutWeight(1)
                    .onChange((v: string) => {
                      this.installName = v;
                    })
                    .onSubmit(() => this.confirmInstall());
                  // mod loader 选择（原版 / Fabric / NeoForge / Forge）
                  Select(this.loaderOptions())
                    .width('auto')
                    .selected(this.loaderIndex())
                    .value(this.loaderValue())
                    .onSelect((index: number) => {
                      this.setLoaderKind(index);
                    })
                    .selectedOptionBgColor($r('app.color.brand_bg'))
                    .selectedOptionFontColor($r('app.color.brand'))
                    .enabled(this.installer.installingId.length === 0);
                }
                .width('100%')
                .alignItems(VerticalAlign.Center);
                if (this.instanceNameErrorKind() === NAME_INVALID) {
                  Text($r('app.string.download_instance_name_invalid'))
                    .opacity(OPACITY_SECONDARY)
                    .width('100%');
                } else if (this.instanceNameErrorKind() === NAME_CONFLICT) {
                  Text($r('app.string.download_instance_name_conflict'))
                    .opacity(OPACITY_SECONDARY)
                    .width('100%');
                }
                // Fabric：loader 子面板（该 loader 的下载源 + loader 版本，均收进下拉省空间）
                if (this.installer.loaderKind === LOADER_KIND_FABRIC) {
                  Row({ space: LAYOUT_SPACE }) {
                    Column({ space: LAYOUT_SPACE_SMALL }) {
                      Text($r('app.string.loader_source_label'));
                      Text($r('app.string.loader_source_hint'))
                        .opacity(OPACITY_SECONDARY);
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start);
                    Select(this.loaderSourceOptions())
                      .width('auto')
                      .selected(this.loaderSourceIndex())
                      .value(this.loaderSourceValue())
                      .onSelect((index: number) => {
                        this.setFabricSource(index);
                      })
                      .selectedOptionBgColor($r('app.color.brand_bg'))
                      .selectedOptionFontColor($r('app.color.brand'))
                      .enabled(this.installer.installingId.length === 0);
                  }
                  .width('100%')
                  .alignItems(VerticalAlign.Center);
                  if (this.installer.fabricLoadersLoading) {
                    Text($r('app.string.common_list_loading'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                  } else if (this.installer.errorKind === INSTALL_ERR_LOADER) {
                    Text($r('app.string.common_list_error'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                    Button($r('app.string.common_retry'))
                      .onClick(() => this.installer.refreshFabricLoaders(this.installTargetId));
                  } else if (!this.installer.fabricLoadersLoaded) {
                    Text($r('app.string.common_list_loading'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                  } else if (this.installer.fabricLoaders.length === 0) {
                    Text($r('app.string.loader_empty'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                  } else {
                    Row({ space: LAYOUT_SPACE }) {
                      Column({ space: LAYOUT_SPACE_SMALL }) {
                        Text($r('app.string.loader_version_label'));
                        Text($r('app.string.loader_version_hint'))
                          .opacity(OPACITY_SECONDARY);
                      }
                      .layoutWeight(1)
                      .alignItems(HorizontalAlign.Start);
                      Select(this.loaderVersionOptions())
                        .width('auto')
                        .selected(this.loaderVersionIndex())
                        .value(this.selectedLoaderVersion())
                        .onSelect((index: number) => {
                          this.selectLoaderVersionByIndex(index);
                        })
                        .selectedOptionBgColor($r('app.color.brand_bg'))
                        .selectedOptionFontColor($r('app.color.brand'))
                        .enabled(this.installer.installingId.length === 0);
                    }
                    .width('100%')
                    .alignItems(VerticalAlign.Center);
                  }
                }
                // NeoForge：loader 子面板（该 loader 的下载源 + loader 版本，均收进下拉省空间）
                if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
                  // 下载源（镜像 / 官方（NeoForged））：与 Fabric / Forge 子面板同形——NeoForge 制品来自
                  // NeoForged（maven.neoforged.net，**不是 Mojang**），故设 **NeoForge 自己的源**
                  // （neoForgeSource），不复用版本源。
                  Row({ space: LAYOUT_SPACE }) {
                    Column({ space: LAYOUT_SPACE_SMALL }) {
                      Text($r('app.string.loader_source_label'));
                      Text($r('app.string.loader_source_hint'))
                        .opacity(OPACITY_SECONDARY);
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start);
                    Select(this.loaderSourceOptions())
                      .width('auto')
                      .selected(this.loaderSourceIndex())
                      .value(this.loaderSourceValue())
                      .onSelect((index: number) => {
                        this.setNeoForgeSource(index);
                      })
                      .selectedOptionBgColor($r('app.color.brand_bg'))
                      .selectedOptionFontColor($r('app.color.brand'))
                      .enabled(this.installer.installingId.length === 0);
                  }
                  .width('100%')
                  .alignItems(VerticalAlign.Center);
                  if (!this.neoForgeSupported()) {
                    Text($r('app.string.loader_neoforge_unsupported'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                  } else {
                    if (this.installer.neoLoadersLoading) {
                      Text($r('app.string.common_list_loading'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                    } else if (this.installer.errorKind === INSTALL_ERR_LOADER) {
                      Text($r('app.string.common_list_error'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                      Button($r('app.string.common_retry'))
                        .onClick(() => this.installer.refreshNeoLoaders(this.installTargetId));
                    } else if (!this.installer.neoLoadersLoaded) {
                      Button($r('app.string.common_list_fetch'))
                        .onClick(() => this.installer.refreshNeoLoaders(this.installTargetId));
                    } else if (this.installer.neoLoaders.length === 0) {
                      Text($r('app.string.loader_neoforge_empty'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                    } else {
                      Row({ space: LAYOUT_SPACE }) {
                        Column({ space: LAYOUT_SPACE_SMALL }) {
                          Text($r('app.string.loader_version_label'));
                          Text($r('app.string.loader_version_hint'))
                            .opacity(OPACITY_SECONDARY);
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start);
                        Select(this.loaderVersionOptions())
                          .width('auto')
                          .selected(this.loaderVersionIndex())
                          .value(this.selectedLoaderVersion())
                          .onSelect((index: number) => {
                            this.selectLoaderVersionByIndex(index);
                          })
                          .selectedOptionBgColor($r('app.color.brand_bg'))
                          .selectedOptionFontColor($r('app.color.brand'))
                          .enabled(this.installer.installingId.length === 0);
                      }
                      .width('100%')
                      .alignItems(VerticalAlign.Center);
                    }
                  }
                }
                // Forge：loader 子面板（该 loader 的下载源 + 构建号，均收进下拉省空间）
                if (this.installer.loaderKind === LOADER_KIND_FORGE) {
                  // 下载源（镜像 / 官方（MinecraftForge））：与 Fabric 子面板同形——Forge 制品来自
                  // MinecraftForge（非 Mojang），故设 **Forge 自己的源**（forgeSource），不复用版本源。
                  Row({ space: LAYOUT_SPACE }) {
                    Column({ space: LAYOUT_SPACE_SMALL }) {
                      Text($r('app.string.loader_source_label'));
                      Text($r('app.string.loader_source_hint'))
                        .opacity(OPACITY_SECONDARY);
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start);
                    Select(this.loaderSourceOptions())
                      .width('auto')
                      .selected(this.loaderSourceIndex())
                      .value(this.loaderSourceValue())
                      .onSelect((index: number) => {
                        this.setForgeSource(index);
                      })
                      .selectedOptionBgColor($r('app.color.brand_bg'))
                      .selectedOptionFontColor($r('app.color.brand'))
                      .enabled(this.installer.installingId.length === 0);
                  }
                  .width('100%')
                  .alignItems(VerticalAlign.Center);
                  // 版本门槛（**仅 1.7–1.12.2**，零 JVM 安装）+ 构建号下拉
                  if (!this.forgeSupported()) {
                    Text($r('app.string.loader_forge_unsupported'))
                      .opacity(OPACITY_SECONDARY)
                      .width('100%');
                  } else {
                    if (this.installer.forgeLoadersLoading) {
                      Text($r('app.string.common_list_loading'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                    } else if (this.installer.errorKind === INSTALL_ERR_LOADER) {
                      Text($r('app.string.common_list_error'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                      Button($r('app.string.common_retry'))
                        .onClick(() => this.installer.refreshForgeLoaders(this.installTargetId));
                    } else if (!this.installer.forgeLoadersLoaded) {
                      Button($r('app.string.common_list_fetch'))
                        .onClick(() => this.installer.refreshForgeLoaders(this.installTargetId));
                    } else if (this.installer.forgeLoaders.length === 0) {
                      Text($r('app.string.loader_forge_empty'))
                        .opacity(OPACITY_SECONDARY)
                        .width('100%');
                    } else {
                      Row({ space: LAYOUT_SPACE }) {
                        Column({ space: LAYOUT_SPACE_SMALL }) {
                          Text($r('app.string.loader_version_label'));
                          Text($r('app.string.loader_version_hint'))
                            .opacity(OPACITY_SECONDARY);
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start);
                        Select(this.loaderVersionOptions())
                          .width('auto')
                          .selected(this.loaderVersionIndex())
                          .value(this.selectedLoaderVersion())
                          .onSelect((index: number) => {
                            this.selectLoaderVersionByIndex(index);
                          })
                          .selectedOptionBgColor($r('app.color.brand_bg'))
                          .selectedOptionFontColor($r('app.color.brand'))
                          .enabled(this.installer.installingId.length === 0);
                      }
                      .width('100%')
                      .alignItems(VerticalAlign.Center);
                    }
                  }
                }
              }
              .padding(LAYOUT_PADDING_SMALL)
              .backgroundColor($r('app.color.brand_bg'))
              .borderRadius(BORDER_RADIUS)
              .width('100%')
              .alignItems(HorizontalAlign.Start);
            }
            if (this.installer.manifestLoading) {
              Text($r('app.string.common_list_loading'))
                .opacity(OPACITY_SECONDARY);
            } else if (this.installer.errorKind === INSTALL_ERR_MANIFEST) {
              Text(this.errorText())
                .opacity(OPACITY_SECONDARY);
              Button($r('app.string.common_retry'))
                .onClick(() => this.installer.refreshManifest());
            } else if (!this.installer.manifestLoaded) {
              Text($r('app.string.download_fetch_hint'))
                .opacity(OPACITY_SECONDARY);
            } else if (this.installer.visible.length === 0) {
              Text($r('app.string.download_empty'))
                .opacity(OPACITY_SECONDARY);
            } else {
              // 安装中 / 出错时的状态行
              if (this.installer.installingId.length > 0) {
                Text(this.phaseText())
                  .opacity(OPACITY_SECONDARY);
                Text($r('app.string.download_progress', this.installer.done, this.installer.total))
                  .opacity(OPACITY_SECONDARY);
                // 本批字节进度（bytesTotal > 0 才有意义；全未知大小批次整段不渲染）
                if (this.installer.bytesTotal > 0) {
                  Text($r('app.string.download_file_progress',
                    this.fmtSize(this.installer.bytesDone),
                    this.fmtSize(this.installer.bytesTotal)))
                    .opacity(OPACITY_SECONDARY);
                  Progress({
                    value: Math.min(this.installer.bytesDone, this.installer.bytesTotal),
                    total: this.installer.bytesTotal,
                    type: ProgressType.Linear
                  })
                    .width('100%');
                }
                Text(this.installer.current)
                  .opacity(OPACITY_SECONDARY)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis });
              } else if (this.installer.errorKind === INSTALL_ERR_FORGE_NO_INSTALLER) {
                // 构建名已由 $r 的 %s 参数带出，不再额外渲染 errorDetail（避免重复显示裸构建名）。
                Text(this.errorText())
                  .opacity(OPACITY_SECONDARY);
              } else if (this.installer.errorKind === INSTALL_ERR_INSTALL
                || this.installer.errorKind === INSTALL_ERR_NO_WRITE) {
                Text(this.errorText())
                  .opacity(OPACITY_SECONDARY);
                if (this.installer.errorDetail.length > 0) {
                  Text(this.installer.errorDetail)
                    .opacity(OPACITY_SECONDARY)
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis });
                }
              }
              // 远程版本可能有几百个：用 List + Repeat.virtualScroll 懒加载，只渲染可见区域，
              // 避免一次性铺满整个界面（列表需定高，见 DOWNLOAD_LIST_HEIGHT）。
              // 多列：List.lanes 按可用宽度自适应列数（单卡列宽 [MIN,MAX] vp），宽窗口一行显示多个。
              List({ space: LAYOUT_SPACE }) {
                Repeat<RemoteVersion>(this.installer.visible)
                  .each((obj: RepeatItem<RemoteVersion>) => {
                    ListItem() {
                      Row({ space: LAYOUT_SPACE }) {
                        Column({ space: LAYOUT_SPACE_SMALL }) {
                          Text(obj.item.id)
                            .width('100%')
                            .maxLines(1)
                            .textOverflow({ overflow: TextOverflow.Ellipsis });
                          // 副行：type · 发布日期（releaseTime 为完整 ISO 串，只取日期避免多列卡片里被截成省略号）
                          Text(`${obj.item.type}${obj.item.releaseTime.length > 0 ? ' · ' + this.fmtReleaseDate(obj.item.releaseTime) : ''}`)
                            .width('100%')
                            .opacity(OPACITY_SECONDARY)
                            .maxLines(1)
                            .textOverflow({ overflow: TextOverflow.Ellipsis });
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start);
                        Button($r('app.string.icon_install'))
                          .enabled(this.installer.installingId.length === 0
                            && !this.state.gameRunning)
                          .onClick(() => this.openInstallPanel(obj.item));
                      }
                      .padding(LAYOUT_PADDING_SMALL)
                      .backgroundColor($r('app.color.brand_bg'))
                      .borderRadius(BORDER_RADIUS)
                      .width('100%')
                      .alignItems(VerticalAlign.Center);
                    };
                  })
                  .key((v: RemoteVersion) => v.id)
                  .virtualScroll();
              }
              // 自适应列数 + 列间距（行间距由 List 的 space 控制）；仍保持 Repeat.virtualScroll 懒加载
              .lanes({ minLength: DOWNLOAD_CARD_MIN_W, maxLength: DOWNLOAD_CARD_MAX_W }, LAYOUT_SPACE)
              .height(DOWNLOAD_LIST_HEIGHT)
              .width('100%');
            }

          }
          .width('100%')
          .alignItems(HorizontalAlign.Start);
        }
      }
    }
    .width('100%')
    .alignItems(HorizontalAlign.Start);
  }
}
