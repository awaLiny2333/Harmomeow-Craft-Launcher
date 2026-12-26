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

import { AbilityConstant, ConfigurationConstant, UIAbility, Want } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { BusinessError, commonEventManager } from '@kit.BasicServicesKit';
import { window, ThemeControl } from '@kit.ArkUI';
import {
  COMMON_EVENT_ACCOUNTS_CHANGED, COMMON_EVENT_MOVE_GAME_DISPLAY, IMMERSIVE_STATE, LOG_DOMAIN,
  ROUTE_INDEX, WANT_PARAM_GAME_DISPLAY_ID, WANT_PARAM_MOVE_GAME_DISPLAY, WINDOW_DECOR_HEIGHT
} from '../common/constants/Constants';
import { MEOW_THEME } from '../common/theme/AppTheme';
import { windowHolder } from '../common/state/WindowHolder';
import { getAccountState } from '../common/state/AccountState';

const LOG_TAG = 'EntryAbility';

/**
 * 应用主 Ability（入口）。
 *
 * 职责：进程级生命周期管理 + 窗口初始化 + 加载首屏页面。
 * 窗口相关约定见各生命周期方法内的注释；日志统一走 LOG_DOMAIN/LOG_TAG。
 */
export default class EntryAbility extends UIAbility {
  /** :game 兜底续期后的跨进程账户变更订阅者（主进程 AccountState 的同步入口）。 */
  private accountEventSubscriber: commonEventManager.CommonEventSubscriber | null = null;
  /** 首屏内容已完成加载（AppStorageV2 可用）；作为前台 reload 的独立门，不依赖事件订阅是否成功。 */
  private accountsUiReady: boolean = false;

  /**
   * Ability 创建：设置应用级配色模式跟随系统（不强制浅/深色）。
   * want / launchParam 是生命周期框架入参（可能为空场景由框架保证），这里暂不使用。
   */
  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    try {
      this.context.getApplicationContext().setColorMode(ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET);
    } catch (err) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to set colorMode. Cause: %{public}s', JSON.stringify(err));
    }
    // 供独立游戏窗口（startAbility 第二 UIAbility）使用
    windowHolder.init(this.context);
    this.applyLaunchParams(want, 'onCreate');
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onCreate');
  }

  /**
   * 测试/自动化入口（want 整数参数，见设备操作测试指南）：
   * - gameDisplayId N：下一次从启动器打开游戏窗口时放到 display N（0=主屏，1=扩展屏）。
   * - moveGameDisplayId N：把已在运行的游戏窗口移到 display N（经应用内 common event 通知 :game）。
   * 无参数时保持默认主屏。仅用于设备测试/调试，不改变启动器 UI。
   */
  onNewWant(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onNewWant');
    this.applyLaunchParams(want, 'onNewWant');
  }

  private applyLaunchParams(want: Want, source: string): void {
    const params = want.parameters as Record<string, Object> | undefined;
    if (params === undefined) {
      return;
    }
    const target = params[WANT_PARAM_GAME_DISPLAY_ID];
    if (target !== undefined) {
      windowHolder.setTargetDisplayId(Number(target));
      hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s gameDisplayId=%{public}s (target=%{public}d)',
        source, String(target), windowHolder.getTargetDisplayId());
    }
    const move = params[WANT_PARAM_MOVE_GAME_DISPLAY];
    if (move !== undefined) {
      this.requestMoveGameDisplay(Number(move), source);
    }
  }

  private requestMoveGameDisplay(displayId: number, source: string): void {
    if (!Number.isFinite(displayId) || Math.floor(displayId) !== displayId || displayId < 0) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, '%{public}s ignore invalid moveGameDisplayId=%{public}s',
        source, String(displayId));
      return;
    }
    try {
      const data: commonEventManager.CommonEventPublishData = {
        bundleName: this.context.abilityInfo.bundleName,
        parameters: { displayId: displayId },
      };
      commonEventManager.publish(COMMON_EVENT_MOVE_GAME_DISPLAY, data, (err: BusinessError) => {
        if (err) {
          hilog.warn(LOG_DOMAIN, LOG_TAG, '%{public}s move-game-display event failed: %{public}s',
            source, JSON.stringify(err));
        } else {
          hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s move-game-display event sent -> display %{public}d',
            source, displayId);
        }
      });
    } catch (e) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, '%{public}s move-game-display publish threw: %{public}s',
        source, (e as Error).message);
    }
  }

  onDestroy(): void {
    this.accountsUiReady = false;
    if (this.accountEventSubscriber !== null) {
      try {
        commonEventManager.unsubscribe(this.accountEventSubscriber);
      } catch (e) {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'account event unsubscribe failed: %{public}s',
          (e as Error).message);
      }
      this.accountEventSubscriber = null;
    }
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onDestroy');
  }

  /**
   * 窗口创建完成：初始化窗口能力并加载首页。
   * 1. 开启系统级"窗口位置/大小记忆"：记住主窗关闭时的位置与尺寸，下次启动按记忆恢复
   *    （自由窗口保留大小/位置、超工作区回弹；2in1/PC 设备生效，与工程 deviceTypes 匹配）。
   * 2. loadContent 加载首屏；页面路径必须与 main_pages.json 注册页一致，否则白屏。
   */
  onWindowStageCreate(windowStage: window.WindowStage): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onWindowStageCreate');

    windowStage.setWindowRectAutoSave(true).catch((err: BusinessError) => {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to set window rect auto-save. code: %{public}s, message: %{public}s',
        err.code, err.message);
    });

    windowStage.loadContent(ROUTE_INDEX, (err) => {
      if (err.code) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to load the content. Cause: %{public}s', JSON.stringify(err));
        return;
      }
      // 应用内主题（青色）；官方要求放在 loadContent 完成回调里。
      ThemeControl.setDefaultTheme(MEOW_THEME);

      // Set immersive
      try {
        const mainWindow = windowStage.getMainWindowSync();
        mainWindow.setWindowDecorHeight(WINDOW_DECOR_HEIGHT);
        mainWindow.setImmersiveModeEnabledState(IMMERSIVE_STATE);
        mainWindow.setWindowDecorVisible(!IMMERSIVE_STATE);
        mainWindow.setWindowSystemBarEnable([]).catch((err: BusinessError) => {
          hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to setWindowSystemBarEnable. code: %{public}s, message: %{public}s',
            err.code, err.message);
        });
      } catch (err) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to set immersive. Cause: %{public}s', JSON.stringify(err));
      }

      hilog.info(LOG_DOMAIN, LOG_TAG, 'Succeeded in loading the content.');
      // 首页内容已加载（AppStorageV2 已可用）后再订阅；游戏窗口只能从首页启动，订阅必然先于事件。
      this.accountsUiReady = true;
      this.subscribeAccountsChanged();
    });
  }

  /**
   * 订阅 :game 进程的账户变更事件。
   * 触发源只有 GameLauncher：它在启动前兜底续期（正常情况下主进程预检已经续期，走不到）成功后发布。
   * 主进程收到后以 accounts.json 为唯一事实源重新装载 AccountState，卡片/下拉随之刷新。
   */
  private subscribeAccountsChanged(): void {
    if (this.accountEventSubscriber !== null) {
      return;
    }
    try {
      const info: commonEventManager.CommonEventSubscribeInfo = {
        events: [COMMON_EVENT_ACCOUNTS_CHANGED],
        publisherBundleName: this.context.abilityInfo.bundleName
      };
      const subscriber = commonEventManager.createSubscriberSync(info);
      this.accountEventSubscriber = subscriber;
      commonEventManager.subscribe(subscriber,
        (err: BusinessError, data: commonEventManager.CommonEventData) => {
          if (err) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'account event subscribe error: %{public}s',
              JSON.stringify(err));
            return;
          }
          hilog.info(LOG_DOMAIN, LOG_TAG, 'account event %{public}s received',
            data.event);
          try {
            getAccountState().reload(this.context);
          } catch (e) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'account state reload on event failed: %{public}s',
              (e as Error).message);
          }
        });
    } catch (e) {
      this.accountEventSubscriber = null;
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'create account event subscriber failed: %{public}s',
        (e as Error).message);
    }
  }

  /** 窗口销毁：释放 UI 相关资源。 */
  onWindowStageDestroy(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onWindowStageDestroy');
  }

  onForeground(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onForeground');
    // 兜底收敛：事件可能在主进程不可订阅时丢失（或将来出现其它写盘方）；回到前台时以磁盘为准重读。
    // 门用 accountsUiReady 而不是订阅者是否创建成功 —— 事件通道失效时这条兜底仍然有效。
    if (this.accountsUiReady) {
      try {
        getAccountState().reload(this.context);
      } catch (e) {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'account state reload on foreground failed: %{public}s',
          (e as Error).message);
      }
    }
  }

  onBackground(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s', 'Ability onBackground');
  }
}
