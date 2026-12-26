import { common } from '@kit.AbilityKit';
import { SettingsTools } from '../common/data/SettingsTools';
import {
  getInstallerState, InstallerState, LOADER_KIND_FABRIC, LOADER_KIND_FORGE, LOADER_KIND_NEO_FORGE
} from '../common/state/InstallerState';
import {
  DOWNLOAD_CONCURRENCY, DOWNLOAD_CONCURRENCY_MAX, SOURCE_MIRROR, SOURCE_OFFICIAL,
  resolveDownloadConcurrency
} from '../common/constants/DownloadContract';
import { LAYOUT_SPACE, LAYOUT_SPACE_SMALL, OPACITY_SECONDARY } from '../common/constants/Constants';

/**
 * 「下载设置」区块（主页面最下方，与高级选项 / Java 环境平级）。
 *
 * 下载源的唯一入口：版本 / Fabric / Forge / NeoForge 四个源各自二选一（镜像 BMCLAPI / 官方）。
 * 并发下载：单个数字输入框（1–64，默认 16；非法 / 非正回默认），与高级选项数字项同形。
 *
 * 所有值经 SettingsTools 落盘到 `app-settings.json` 的 `global.network`，并同步到共享 InstallerState；
 * 安装 / Fabric 更新按当前值生效。安装进行中禁止修改（与安装面板原来源下拉的禁用口径一致）。
 */
@ComponentV2
export struct DownloadSettingsView {
  @Local versionSource: string = SOURCE_MIRROR;
  @Local fabricSource: string = SOURCE_MIRROR;
  @Local forgeSource: string = SOURCE_MIRROR;
  @Local neoForgeSource: string = SOURCE_MIRROR;
  @Local downloadThreadsText: string = `${DOWNLOAD_CONCURRENCY}`;

  @Local installer: InstallerState = getInstallerState();

  private settings: SettingsTools | undefined = undefined;

  private context(): common.UIAbilityContext {
    return this.getUIContext().getHostContext() as common.UIAbilityContext;
  }

  aboutToAppear(): void {
    this.reloadFromSettings();
  }

  /** 从应用级全局设置刷新本地编辑态，并同步到共享 InstallerState（幂等）。 */
  private reloadFromSettings(): void {
    const s = new SettingsTools(this.context());
    this.settings = s;
    this.versionSource = s.downloadSource();
    this.fabricSource = s.fabricSource();
    this.forgeSource = s.forgeSource();
    this.neoForgeSource = s.neoForgeSource();
    this.downloadThreadsText = `${s.downloadThreads()}`;
    this.installer.source = this.versionSource;
    this.installer.fabricSource = this.fabricSource;
    this.installer.forgeSource = this.forgeSource;
    this.installer.neoForgeSource = this.neoForgeSource;
    this.installer.setDownloadThreads(s.downloadThreads());
  }

  /** 源下拉选项：镜像 / 官方（官方文案按组件区分提供方）。 */
  private sourceOptions(official: Resource): SelectOption[] {
    return [
      { value: $r('app.string.source_mirror') },
      { value: official },
    ];
  }

  private sourceValue(current: string, official: Resource): Resource {
    return current === SOURCE_OFFICIAL ? official : $r('app.string.source_mirror');
  }

  /** 切版本源：持久化 + 清空旧远程清单（等用户到下载面板点「获取版本列表」）；不影响三个 loader 源。 */
  private changeVersionSource(src: string): void {
    if (this.installer.installingId.length > 0 || src === this.versionSource) {
      return;
    }
    this.settings?.setDownloadSource(src);
    this.versionSource = src;
    this.installer.setSource(src);
  }

  /** 切 Fabric 源：持久化 + 作废旧列表；若安装面板正选着 Fabric 且有目标版本（InstallerState.installTargetId），按新源重拉。 */
  private changeFabricSource(src: string): void {
    if (this.installer.installingId.length > 0 || src === this.fabricSource) {
      return;
    }
    this.settings?.setFabricSource(src);
    this.fabricSource = src;
    this.installer.setFabricSource(src);
    if (this.installer.loaderKind === LOADER_KIND_FABRIC) {
      this.installer.refreshFabricLoaders(this.installer.installTargetId);
    }
  }

  /** 切 Forge 源：同 Fabric 的「持久化 + 作废 + 按需重拉」。 */
  private changeForgeSource(src: string): void {
    if (this.installer.installingId.length > 0 || src === this.forgeSource) {
      return;
    }
    this.settings?.setForgeSource(src);
    this.forgeSource = src;
    this.installer.setForgeSource(src);
    if (this.installer.loaderKind === LOADER_KIND_FORGE) {
      this.installer.refreshForgeLoaders(this.installer.installTargetId);
    }
  }

  /** 切 NeoForge 源：同 Fabric 的「持久化 + 作废 + 按需重拉」。 */
  private changeNeoForgeSource(src: string): void {
    if (this.installer.installingId.length > 0 || src === this.neoForgeSource) {
      return;
    }
    this.settings?.setNeoForgeSource(src);
    this.neoForgeSource = src;
    this.installer.setNeoForgeSource(src);
    if (this.installer.loaderKind === LOADER_KIND_NEO_FORGE) {
      this.installer.refreshNeoLoaders(this.installer.installTargetId);
    }
  }

  /** 提交并发数：空 / 非正 / 非法 → 默认 16；超出 1–64 → 夹到边界；持久化并回写输入框。 */
  private commitDownloadThreads(): void {
    if (this.installer.installingId.length > 0) {
      this.downloadThreadsText = `${this.installer.downloadThreads}`;
      return;
    }
    const raw = this.downloadThreadsText.trim();
    const parsed = raw.length > 0 ? Number(raw) : 0;
    const next = resolveDownloadConcurrency(Number.isFinite(parsed) ? parsed : 0);
    this.settings?.setDownloadThreads(next);
    this.installer.setDownloadThreads(next);
    this.downloadThreadsText = `${next}`;
  }

  build() {
    Column({ space: LAYOUT_SPACE }) {
      Text($r('app.string.download_settings_title'))
        .fontWeight(FontWeight.Bold);

      // 版本下载源（仅纯原版路径；装 loader 时整条链走该 loader 自己的源）
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.download_settings_version_source'));
          Text($r('app.string.download_settings_version_source_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.sourceOptions($r('app.string.source_official_mojang')))
          .width('auto')
          .selected(this.versionSource === SOURCE_OFFICIAL ? 1 : 0)
          .value(this.sourceValue(this.versionSource, $r('app.string.source_official_mojang')))
          .onSelect((index: number) => {
            this.changeVersionSource(index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'))
          .enabled(this.installer.installingId.length === 0);
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // Fabric 下载源
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.download_settings_fabric_source'));
          Text($r('app.string.download_settings_fabric_source_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.sourceOptions($r('app.string.source_official_fabric')))
          .width('auto')
          .selected(this.fabricSource === SOURCE_OFFICIAL ? 1 : 0)
          .value(this.sourceValue(this.fabricSource, $r('app.string.source_official_fabric')))
          .onSelect((index: number) => {
            this.changeFabricSource(index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'))
          .enabled(this.installer.installingId.length === 0);
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // Forge 下载源
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.download_settings_forge_source'));
          Text($r('app.string.download_settings_forge_source_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.sourceOptions($r('app.string.source_official_forge')))
          .width('auto')
          .selected(this.forgeSource === SOURCE_OFFICIAL ? 1 : 0)
          .value(this.sourceValue(this.forgeSource, $r('app.string.source_official_forge')))
          .onSelect((index: number) => {
            this.changeForgeSource(index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'))
          .enabled(this.installer.installingId.length === 0);
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // NeoForge 下载源
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.download_settings_neoforge_source'));
          Text($r('app.string.download_settings_neoforge_source_hint'))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);
        Select(this.sourceOptions($r('app.string.source_official_neoforge')))
          .width('auto')
          .selected(this.neoForgeSource === SOURCE_OFFICIAL ? 1 : 0)
          .value(this.sourceValue(this.neoForgeSource, $r('app.string.source_official_neoforge')))
          .onSelect((index: number) => {
            this.changeNeoForgeSource(index === 1 ? SOURCE_OFFICIAL : SOURCE_MIRROR);
          })
          .selectedOptionBgColor($r('app.color.brand_bg'))
          .selectedOptionFontColor($r('app.color.brand'))
          .enabled(this.installer.installingId.length === 0);
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);

      // 并发下载：单个数字输入框（与高级选项的 CPU / 最大内存输入同形；回车提交）。
      Row({ space: LAYOUT_SPACE }) {
        Column({ space: LAYOUT_SPACE_SMALL }) {
          Text($r('app.string.download_settings_threads'));
          Text($r('app.string.download_settings_threads_hint',
            DOWNLOAD_CONCURRENCY_MAX, DOWNLOAD_CONCURRENCY))
            .opacity(OPACITY_SECONDARY);
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start);

        TextInput({ text: this.downloadThreadsText, placeholder: `${DOWNLOAD_CONCURRENCY}` })
          .type(InputType.Number)
          .width(120)
          .onChange((v: string) => {
            this.downloadThreadsText = v;
          })
          .onSubmit(() => {
            this.commitDownloadThreads();
          })
          .enabled(this.installer.installingId.length === 0);
      }
      .width('100%')
      .alignItems(VerticalAlign.Center);
    }
    .width('100%')
    .alignItems(HorizontalAlign.Start);
  }
}
