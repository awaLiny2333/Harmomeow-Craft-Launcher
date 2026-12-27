import { common, Want } from '@kit.AbilityKit';
import { bundleManager } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { display } from '@kit.ArkUI';
import { GameLaunchParams } from './GameLaunchParams';
import { ENTRY_MODULE, GAME_ABILITY } from '../constants/LaunchContract';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'WindowHolder';

/**
 * 应用窗口/游戏窗口单例持有者。
 *
 * 为什么：PC 自由窗口设备上"独立系统窗口（带装饰、可拖动、可缩放）"应通过
 * startAbility 启动另一个 UIAbility（第二个窗口），而不是 createSubWindow——
 * 子窗口是悬浮窗形态：无系统顶栏、拖动需手势自实现、布局跟随主窗。
 *
 * UIAbilityContext 只在 Ability 生命周期内稳定，因此 EntryAbility 启动时注入本单例，
 * 首页组件点击"打开游戏窗口"时直接调用。
 *
 * 窗口形态：不显式指定 windowMode（无 FLOATING 枚举），而是用 supportWindowModes
 * 声明 FLOATING+FULL_SCREEN，2in1 上按该声明默认以自由悬浮窗打开（带系统顶栏）。
 */
class WindowHolder {
  private context: common.UIAbilityContext | null = null;
  /** 下一次打开游戏窗口的目标 display；默认 0（主屏）。由 EntryAbility 的 want 参数设置。 */
  private targetDisplayId: number = 0;

  /** EntryAbility.onCreate 注入。 */
  init(context: common.UIAbilityContext): void {
    this.context = context;
  }

  /** 设置下一次打开游戏窗口的显示器；不存在的 display 忽略并保留原值。 */
  setTargetDisplayId(displayId: number): void {
    if (!Number.isFinite(displayId) || Math.floor(displayId) !== displayId || displayId < 0) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'ignore invalid target displayId=%{public}s', String(displayId));
      return;
    }
    try {
      display.getDisplayByIdSync(displayId);
      this.targetDisplayId = displayId;
      hilog.info(LOG_DOMAIN, LOG_TAG, 'target game display set to %{public}d', displayId);
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'target display %{public}d not found; keep %{public}d',
        displayId, this.targetDisplayId);
    }
  }

  getTargetDisplayId(): number {
    return this.targetDisplayId;
  }

  /**
   * 启动独立游戏窗口（第二个 UIAbility GameAbility），自由窗口模式并指定初始位置/尺寸。
   * 游戏启动参数经 want.parameters 传给 GameAbility（跨 Ability 传递）。
   */
  async openGameWindow(left: number, top: number, width: number, height: number,
    parameters?: GameLaunchParams): Promise<boolean> {
    const ctx = this.context;
    if (ctx === null) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'UIAbilityContext not initialized');
      return false;
    }
    let displayId: number = this.targetDisplayId;
    try {
      display.getDisplayByIdSync(displayId);
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'target display %{public}d unavailable; fallback 0', displayId);
      displayId = 0;
    }
    // 初始窗口矩形：尺寸来自高级选项（px，含标题栏）；按目标屏可用范围夹取，避免超出屏幕。
    let winLeft = left;
    let winTop = top;
    let winWidth = width;
    let winHeight = height;
    try {
      const d = display.getDisplayByIdSync(displayId);
      if (d.width > 0 && d.height > 0) {
        winWidth = Math.min(winWidth, d.width);
        winHeight = Math.min(winHeight, d.height);
        winLeft = Math.min(winLeft, Math.max(0, d.width - winWidth));
        winTop = Math.min(winTop, Math.max(0, d.height - winHeight));
        hilog.info(LOG_DOMAIN, LOG_TAG,
          'game window rect requested=(%{public}d,%{public}d %{public}dx%{public}d) -> applied=(%{public}d,%{public}d %{public}dx%{public}d) display=%{public}dx%{public}d',
          left, top, width, height, winLeft, winTop, winWidth, winHeight, d.width, d.height);
      }
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'display clamp failed: %{public}s', (e as Error).message);
    }
    const want: Want = {
      bundleName: ctx.abilityInfo.bundleName,
      moduleName: ENTRY_MODULE,
      abilityName: GAME_ABILITY,
      parameters: {
        gameRoot: parameters?.gameRoot ?? '',
        jsonPath: parameters?.jsonPath ?? '',
        versionId: parameters?.versionId ?? '',
      },
    };
    try {
      await ctx.startAbility(want, {
        displayId: displayId,
        windowLeft: winLeft,
        windowTop: winTop,
        windowWidth: winWidth,
        windowHeight: winHeight,
        supportWindowModes: [
          bundleManager.SupportWindowMode.FLOATING,
          bundleManager.SupportWindowMode.FULL_SCREEN,
        ],
      });
      hilog.info(LOG_DOMAIN, LOG_TAG, 'GameAbility started (independent window, display=%{public}d)', displayId);
      return true;
    } catch (e) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'startAbility failed: %{public}s', JSON.stringify(e));
      return false;
    }
  }
}

/** 全局单例。 */
export const windowHolder = new WindowHolder();
