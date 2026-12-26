/*
 * Copyright (c) 2026 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError, commonEventManager } from '@kit.BasicServicesKit';
import { display, window } from '@kit.ArkUI';
import {
  COMMON_EVENT_MOVE_GAME_DISPLAY, IMMERSIVE_STATE, LOG_DOMAIN
} from '../common/constants/Constants';
import { WINDOW_DEFAULT_X, WINDOW_DEFAULT_Y } from '../common/constants/LaunchDefaults';
import { gameLaunchParams, setGameLaunchParams } from '../common/state/GameLaunchParams';
import { notifyWindowActive } from '../common/state/JvmLauncher';
import { GAME_ROUTE } from '../common/constants/LaunchContract';

const LOG_TAG = 'GameAbility';

/**
 * 游戏独立窗口 Ability。
 *
 * 在 PC 自由窗口设备上，应用内"另一个系统窗口"的正解是 startAbility 启动第二个
 * UIAbility（带系统装饰、可拖动/缩放），而非 createSubWindow（悬浮窗形态、无顶栏）。
 * 本 Ability 加载游戏渲染页 pages/GameWindow（承载 XComponent 画面 + 启动 JVM），
 * 即"点启动 → 独立游戏窗口"。启动参数经 want.parameters 进入 GameLaunchParams。
 */
export default class GameAbility extends UIAbility {
  /** GameAbility 自己的主窗：焦点是窗口粒度，窗口级事件挂在它上面。 */
  private mainWindow: window.Window | null = null;
  /** 诊断日志去重：记录上一次打印的事件 type（首见 / 变化才打，低频不刷屏）。 */
  private lastLoggedWinEvent: number = -1;
  /** 跨屏移动事件订阅（主进程 want → common event → 本进程移动游戏窗）。 */
  private moveDisplaySubscriber: commonEventManager.CommonEventSubscriber | null = null;

  /** 窗口级获焦/失焦回调（保存引用，供销毁时 off 使用）。 */
  private winEventCb: (ev: window.WindowEventType) => void = (ev: window.WindowEventType): void => {
    this.onWindowEvent(ev);
  };

  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'GameAbility onCreate params=%{public}s',
      JSON.stringify(want.parameters ?? {}));
    // 透传启动参数给 GameWindow 页。
    const p = want.parameters as Record<string, string> | undefined;
    if (p !== undefined) {
      setGameLaunchParams({
        gameRoot: p.gameRoot ?? '',
        jsonPath: p.jsonPath ?? '',
        versionId: p.versionId ?? '',
      });
    }
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'GameAbility onWindowStageCreate');

    // 记住窗口位置尺寸，下次打开按记忆恢复（2in1/PC 生效）
    windowStage.setWindowRectAutoSave(true).catch((err: BusinessError) => {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setWindowRectAutoSave failed code=%{public}s msg=%{public}s',
        err.code, err.message);
    });

    windowStage.loadContent(GAME_ROUTE, (err) => {
      if (err.code) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'GameAbility loadContent failed. Cause: %{public}s',
          JSON.stringify(err));
        return;
      }
      
      // Set immersive
      try {
        const mainWindow = windowStage.getMainWindowSync();
        // mainWindow.setWindowDecorHeight(WINDOW_DECOR_HEIGHT);
        mainWindow.setImmersiveModeEnabledState(IMMERSIVE_STATE);
        // mainWindow.setWindowDecorVisible(!IMMERSIVE_STATE);
        mainWindow.setWindowSystemBarEnable([]).catch((err: BusinessError) => {
          hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to setWindowSystemBarEnable. code: %{public}s, message: %{public}s',
            err.code, err.message);
        });
      } catch (err) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to set immersive. Cause: %{public}s', JSON.stringify(err));
      }
      
      hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'GameAbility content loaded');
      // 顶栏标题设为该版本 id（"游戏窗口显示自己的版本号"）。
      this.applyWindowTitle(windowStage);
      // 焦点是窗口粒度：按官方推荐在窗口级监听。详见 IMPL-window-event.md。
      this.registerFocus(windowStage);
      this.subscribeMoveDisplay();
    });
  }

  /** 订阅"把运行中的游戏窗口移到指定 display"的应用内事件；发送方见 EntryAbility.onNewWant。 */
  private subscribeMoveDisplay(): void {
    try {
      const info: commonEventManager.CommonEventSubscribeInfo = {
        events: [COMMON_EVENT_MOVE_GAME_DISPLAY],
        publisherBundleName: this.context.abilityInfo.bundleName,
      };
      const subscriber = commonEventManager.createSubscriberSync(info);
      commonEventManager.subscribe(subscriber,
        (err: BusinessError, data: commonEventManager.CommonEventData) => {
          if (err) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display event err: %{public}s', JSON.stringify(err));
            return;
          }
          const params: Record<string, Object> | undefined =
            data.parameters as Record<string, Object> | undefined;
          const raw: Object | undefined = params?.displayId;
          const target = Number(raw);
          if (!Number.isFinite(target)) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display event invalid payload: %{public}s',
              JSON.stringify(data.parameters ?? {}));
            return;
          }
          this.moveToDisplay(Math.trunc(target));
        });
      this.moveDisplaySubscriber = subscriber;
      hilog.info(LOG_DOMAIN, LOG_TAG, 'move-display event subscribed');
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display subscribe failed: %{public}s',
        (e as Error).message);
    }
  }

  /** 在自由窗口（非最大化/全屏）下把游戏窗口移到目标 display；坐标相对目标屏左上角。 */
  private moveToDisplay(displayId: number): void {
    const win: window.Window | null = this.mainWindow;
    if (win === null) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display ignored: main window not ready yet');
      return;
    }
    try {
      display.getDisplayByIdSync(displayId);
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display ignored: display %{public}d not found', displayId);
      return;
    }
    try {
      const config: window.MoveConfiguration = { displayId: displayId };
      win.moveWindowToAsync(WINDOW_DEFAULT_X, WINDOW_DEFAULT_Y, config)
        .then(() => {
          try {
            const props = win.getWindowProperties();
            hilog.info(LOG_DOMAIN, LOG_TAG, 'moved game window -> display=%{public}d (%{public}d,%{public}d)',
              props.displayId ?? -1, props.windowRect.left, props.windowRect.top);
          } catch (e) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'moved game window, props read failed: %{public}s',
              (e as Error).message);
          }
        })
        .catch((e: BusinessError) => {
          hilog.warn(LOG_DOMAIN, LOG_TAG, 'moveToDisplay(%{public}d) failed: %{public}s',
            displayId, JSON.stringify(e));
        });
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'moveToDisplay(%{public}d) threw: %{public}s',
        displayId, (e as Error).message);
    }
  }

  /**
   * 注册获焦/失焦监听。
   *
   * 官方 window-focus-guide / window-lifecycle 推荐：焦点是"窗口粒度"，用
   * getMainWindowSync() 取主窗后 on('windowEvent') 监听（windowStageEvent 是
   * stage 级语义，悬浮小窗下不再重发 ACTIVE，故不再使用）。
   */
  private registerFocus(windowStage: window.WindowStage): void {
    try {
      const win: window.Window = windowStage.getMainWindowSync();
      this.mainWindow = win;
      win.on('windowEvent', this.winEventCb);
      hilog.info(LOG_DOMAIN, LOG_TAG, '[focus] windowEvent subscribed (window-level)');
    } catch (e) {
      // 注册失败：不写状态，共享块保持零值 = 获焦（安全默认，与既有 ABI 语义一致）。
      hilog.warn(LOG_DOMAIN, LOG_TAG, '[focus] windowEvent subscribe failed: %{public}s', JSON.stringify(e));
    }
  }

  /** 窗口级事件：ACTIVE=获焦；INACTIVE/HIDDEN=失焦；其它只记日志、不改状态。 */
  private onWindowEvent(ev: window.WindowEventType): void {
    if (ev === window.WindowEventType.WINDOW_ACTIVE) {
      this.logWinEvent(ev, 'focused');
      this.publishFocus(true);
    } else if (ev === window.WindowEventType.WINDOW_INACTIVE) {
      this.logWinEvent(ev, 'unfocused');
      this.publishFocus(false);
    } else if (ev === window.WindowEventType.WINDOW_HIDDEN) {
      this.logWinEvent(ev, 'hidden->unfocused');
      this.publishFocus(false);
    } else {
      // SHOWN / DESTROYED 等：保守起见只记日志（证据驱动，不臆测状态）。
      this.logWinEvent(ev, 'ignored');
    }
  }

  /** 窗口事件诊断日志：同一 type 只在「首见 / 变化」时打一条（低频、不刷屏）。 */
  private logWinEvent(ev: window.WindowEventType, label: string): void {
    if (ev !== this.lastLoggedWinEvent) {
      this.lastLoggedWinEvent = ev;
      hilog.info(LOG_DOMAIN, LOG_TAG, '[focus] winEvent type=%{public}d -> %{public}s', ev, label);
    }
  }

  /** 转给 native（复用既有 notifyWindowActive 链路，不改共享块 / ABI）。 */
  private publishFocus(active: boolean): void {
    notifyWindowActive(active).catch((e: BusinessError) => {
      hilog.warn(LOG_DOMAIN, LOG_TAG, '[focus] notifyWindowActive failed code=%{public}s', e.code);
    });
  }

  /** 把游戏窗口顶栏标题设为当前启动版本的 id（best-effort；设备/窗口不支持则忽略）。 */
  private applyWindowTitle(windowStage: window.WindowStage): void {
    const id: string = gameLaunchParams.versionId;
    if (id.length === 0) {
      return;
    }
    try {
      const win: window.Window = windowStage.getMainWindowSync();
      win.setWindowTitle(id).catch((e: BusinessError) => {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'setWindowTitle failed code=%{public}s msg=%{public}s',
          e.code, e.message);
      });
      hilog.info(LOG_DOMAIN, LOG_TAG, 'window title set to %{public}s', id);
    } catch (e) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setWindowTitle err: %{public}s', JSON.stringify(e));
    }
  }

  /** 窗口销毁：移除窗口级监听（文档要求），避免悬挂回调。 */
  onWindowStageDestroy(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'GameAbility onWindowStageDestroy');
    const win: window.Window | null = this.mainWindow;
    if (win !== null) {
      try {
        win.off('windowEvent', this.winEventCb);
      } catch (e) {
        hilog.warn(LOG_DOMAIN, LOG_TAG, '[focus] windowEvent off failed: %{public}s', JSON.stringify(e));
      }
      this.mainWindow = null;
    }
  }

  onDestroy(): void {
    if (this.moveDisplaySubscriber !== null) {
      try {
        commonEventManager.unsubscribe(this.moveDisplaySubscriber);
      } catch (e) {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'move-display unsubscribe failed: %{public}s',
          (e as Error).message);
      }
      this.moveDisplaySubscriber = null;
    }
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'GameAbility onDestroy');
  }
}
