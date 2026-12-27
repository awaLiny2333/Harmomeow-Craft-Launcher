import { common } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { pointer, KeyCode } from '@kit.InputKit';
import { window, NodeContent } from '@kit.ArkUI';
import { JreLibModule, whenBridgeSelected, runWithBridge } from '../state/JvmLauncher';
import { SettingsTools } from '../data/SettingsTools';
import { WINDOW_DEFAULT_W, WINDOW_DEFAULT_H } from '../constants/LaunchDefaults';
import { SCROLL_VP_PER_NOTCH } from '../constants/Constants';
import { GLFW_RELEASE, GLFW_PRESS, GLFW_REPEAT, GLFW_MOD_SHIFT, GLFW_MOD_CTRL, GLFW_MOD_ALT,
  GLFW_MOD_SUPER, GLFW_KEY_ESCAPE, GLFW_KEY_ENTER, GLFW_KEY_BACKSPACE, GLFW_KEY_T,
  GLFW_KEY_SPACE, GLFW_KEY_SLASH, toGlfwKey, glfwMouseButton, keyModFlag } from './GlfwInput';

const LOG_DOMAIN = 0x0001;
const LOG_TAG = 'GameInput';

/** rawDelta -> 虚拟光标像素 的校准系数（grab 视角灵敏度；可调）。 */
const CURSOR_SENS: number = 1.0;
/**
 * grab 状态轮询间隔（ms）。取一个 UI 帧（16ms ≈ 60Hz）：平台 setInterval 为
 * "非精准计时器"且受 UI 帧节拍管控，更小的值不会更快（实测下限即帧间隔）；单次
 * 轮询仅 1 次 NAPI 读共享块（微秒级），且仅在值变化时才回写 UI，无每帧重绘负担。
 */
const GRAB_POLL_MS: number = 16;
/**
 * 等待 MC 释放 grab 再激活 IME 的超时兜底（ms）。不再用固定延迟：改由既有 16ms grab
 * 轮询推进 pending，轮询到 grabNative === false 即激活（典型路径 ≤1 帧），既不白等、也不
 * 因 MC 慢一点就静默放弃。仅当 MC 在该上限内始终未释放 grab（聊天屏没打开 / 卡住）时才
 * 放弃，且放弃只清 pending、不抢焦点。取值 300ms ≈ 60Hz 下 18 帧，远大于按 T 后 MC 开
 * 聊天屏并释放 grab 的正常 1~3 帧延迟，给慢帧留足余量，又不会让过期意图长期悬挂。
 */
const IME_ACTIVATE_TIMEOUT_MS: number = 300;
/** 去激活后的冷却：防 Esc 关菜单/切屏瞬间被 poll 抢回焦点到隐形 IME。 */
const IME_COOLDOWN_MS: number = 600;
/** IME 激活态下鼠标点击后把焦点还给隐形输入框的延迟（ms）。 */
const IME_REFOCUS_AFTER_CLICK_MS: number = 10;
/** 采样率 overlay 刷新间隔（ms）。 */
const RATE_POLL_MS: number = 500;

/**
 * 游戏输入控制器（与 GameWindow 页面解耦的纯逻辑类）。
 *
 * 职责：键鼠/滚轮透传、隐形 IME 状态机、光标 grab 锁、窗口级三个 filter
 * （鼠标 / 触屏 / 按键——按键 filter 把 Tab 与 F 行交给 native 接管）、键状态
 * 轮询、采样率统计。页面只保留 UI 响应式字段（imeText/mouseRate/showInputRate）与 build()。
 *
 * 与页面的四个回调：
 * - focus(id)：请求焦点（'ime-input' / 'game-xc'）。
 * - onImeText(v)：把 IME 镜像文本回写页面 @Local（TextInput 绑定）。
 * - onRate(hz)：把采样率回写页面 @Local（overlay 显示）。
 * - onGrab(g)：把 grab 变化回写页面 @Local（覆盖层门控）。仅值变化时触发一次，
 *   页面无需再另开循环去拉 isGrabbing()（消除一个 100ms 的中转延迟）。
 */
export class GameInputController {
  private ctx: common.UIAbilityContext;
  private focus: (id: string) => void;
  private onImeText: (v: string) => void;
  private onRate: (hz: number) => void;
  private onGrab: (g: boolean) => void;

  private bridge: JreLibModule | undefined = undefined;

  // ---- 窗口级鼠标 filter（非 grab 绝对坐标直通）----
  private filterActive: boolean = false;
  /**
   * 当前游戏窗口的 system window id：窗口级**鼠标 / 触屏 filter 与 lockCursor 共用同一份缓存**，
   * 一律经 ensureWindowId() 懒解析 —— **绝不从鼠标事件派生**。纯触屏设备上没有任何鼠标事件，
   * 旧实现只在 pushMouseMap（MouseAction.Move）里赋 filterWinId ⇒ 触屏 filter 永远注册不上
   * （2026-09 真机：鼠标不动 = 触屏全废）。0 = 未解析。
   */
  private winId: number = 0;
  /** 正在解析中的 window id（并发去重，避免抖动期重复 getLastWindow IPC）。 */
  private winIdPending: Promise<number> | undefined = undefined;
  /**
   * 触屏 filter 已注册到的窗口 id（幂等门）：0 = 未注册。
   * 注册身份 = **(bridge, window) 对**：bridge 是**进程内单例**（见 JvmLauncher），故只需记 window id；
   * 窗口 id 变化（= 换了窗口/表面）或 dispose 时由 invalidateWindowId() 清 0 ⇒ 允许重新注册，
   * 从而"同一 (bridge, window) 只注册一次、窗口变化后重注册"。窗口级 filter 挂在**窗口**上，
   * 不随 surface resize 变化 ⇒ resize 无需重注册。
   */
  private touchFilterWinId: number = 0;
  /** 窗口级按键 filter 已注册到的窗口 id（Tab 接管用；0 = 未注册，与触屏同生命周期）。 */
  private keyFilterWinId: number = 0;
  /** 触屏当鼠标（高级选项，应用级设置；窗口存活期内固定，改后下次开窗生效）。 */
  private touchAsMouse: boolean = false;
  /** 触屏转视角倍率（高级选项百分比 / 100；独立于鼠标手感）。 */
  private touchSens: number = 1;
  private mapOx: number = -1e9;
  private mapOy: number = -1e9;
  /** 触屏 filter 原点：与鼠标 mapOx/mapOy 分离，避免任一路径的 <0.5 去重误伤另一路。
   *  未标定时 valid=false（native 无法表达"未标定"，注册时按 0 处理，而不是传 -1e9 哨兵）。 */
  private touchOriginX: number = 0;
  private touchOriginY: number = 0;
  private touchOriginValid: boolean = false;
  /** dispose 后置 true：异步回调不再给已关窗口注册/上报 filter。 */
  private disposed: boolean = false;

  // ---- 原生鼠标增量输入（NDK 覆盖节点）----
  private nativeGrabInput: boolean = false;
  private overlayBound: boolean = false;

  // ---- 定时器 ----
  private grabPollTimer: number = -1;
  private rateTimer: number = -1;
  private imeCooldownTimer: number = -1;

  // ---- IME 待激活意图（条件等待，由 grab 轮询推进）----
  private imePending: boolean = false;
  /** 待激活意图的登记时刻（超时兜底基准，ms）。 */
  private imePendingSinceMs: number = 0;

  // ---- grab ----
  private grabNative: boolean = false;
  private grabApplied: boolean = false;
  private grabBusy: boolean = false;
  private vx: number = 0;
  private vy: number = 0;

  // ---- 诊断埋点（本诊断版常开；限频/去重，正常游玩不刷屏）----
  private traceLastMs: number = 0;
  private traceLastSrc: string = '';
  private traceButtonUntilMs: number = 0;

  // ---- 键盘 / 尺寸 ----
  private pressed: Set<number> = new Set<number>();
  private frameW: number = WINDOW_DEFAULT_W;
  private frameH: number = WINDOW_DEFAULT_H;
  private xcVpW: number = WINDOW_DEFAULT_W;
  private xcVpH: number = WINDOW_DEFAULT_H;
  /** 滚轮累计器：把 vp 轴值归一化后累计成整数"格"再下发（native ring 为 int）。 */
  private scrollAccX: number = 0;
  private scrollAccY: number = 0;
  /** 滚轮速度倍率（来自高级选项，默认 1.0；启动时读入）。 */
  private scrollScale: number = 1.0;
  /** 显示缩放系数 S：XComponent 布局为 1/S、视觉经 .scale(S) 放大；1 = 不缩放（默认，零回归）。 */
  private renderScale: number = 1;

  // ---- 隐形 IME ----
  private imeText: string = '';
  private imeLast: string = '';
  private imeActive: boolean = false;
  private imeLocalDeleted: boolean = false;
  private imeCooldown: boolean = false;

  constructor(ctx: common.UIAbilityContext, focus: (id: string) => void,
    onImeText: (v: string) => void, onRate: (hz: number) => void,
    onGrab: (g: boolean) => void) {
    this.ctx = ctx;
    this.focus = focus;
    this.onImeText = onImeText;
    this.onRate = onRate;
    this.onGrab = onGrab;
  }

  /** 由 GameWindow 注入已 import 的 meowjre 桥。 */
  setBridge(b: JreLibModule): void {
    this.bridge = b;
  }

  /** surface 尺寸变化时同步（px + vp）。 */
  setFrameSize(w: number, h: number, vpW: number, vpH: number): void {
    this.frameW = w;
    this.frameH = h;
    this.xcVpW = vpW;
    this.xcVpH = vpH;
  }

  /** 设置显示缩放系数 S（与 XComponent 的 1/S 布局 + .scale(S) 配套）；<=0 视为 1。 */
  setRenderScale(scale: number): void {
    this.renderScale = scale > 0 ? scale : 1;
  }

  /** 挂 NDK 覆盖节点（同一 ContentSlot 只绑一次）。返回是否启用原生增量路径。 */
  bindOverlay(content: NodeContent): boolean {
    if (this.overlayBound) {
      return this.nativeGrabInput;
    }
    const b = this.bridge;
    if (b === undefined) {
      // GameWindow 在 setBridge 之后调用 ⇒ 正常路径 b 必有；缺桥时不再静默返回（留痕）。
      hilog.info(LOG_DOMAIN, LOG_TAG, 'bindOverlay: bridge not selected, native grab disabled');
      return false;
    }
    try {
      const brc = b.bindNodeContent?.(content, CURSOR_SENS) ?? -1;
      this.nativeGrabInput = brc === 0;
      this.overlayBound = brc === 0;
      hilog.info(LOG_DOMAIN, LOG_TAG, 'bindNodeContent rc=%{public}d nativeGrab=%{public}d',
        brc, this.nativeGrabInput ? 1 : 0);
    } catch (e) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'bindNodeContent err: %{public}s', JSON.stringify(e));
    }
    return this.nativeGrabInput;
  }

  /**
   * 懒解析并缓存"当前游戏窗口"的 system window id（幂等；失败返回 0 且内部留痕一次）。
   * 鼠标 filter、触屏 filter、lockCursor 三处**共用同一份** ⇒ 触屏路径不再依赖鼠标事件派生
   * （那是"鼠标不动 = 触屏全废"的根因）。窗口/表面变化时由 invalidateWindowId() 失效重取。
   */
  private ensureWindowId(): Promise<number> {
    if (this.winId > 0) {
      return Promise.resolve(this.winId);
    }
    const pending: Promise<number> | undefined = this.winIdPending;
    if (pending !== undefined) {
      return pending;
    }
    const req: Promise<number> = window.getLastWindow(this.ctx).then((w: window.Window) => {
      if (this.disposed) {
        return 0;
      }
      const id: number = w.getWindowProperties().id;
      if (id > 0) {
        this.winId = id;
      }
      return this.winId;
    }).catch((e: Error) => {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'ensureWindowId fail: %{public}s', JSON.stringify(e.message));
      return 0;
    }).then((id: number) => {
      this.winIdPending = undefined;
      return id;
    });
    this.winIdPending = req;
    return req;
  }

  /** 窗口/表面变化：丢弃缓存的 window id（含触屏注册幂等门），下次 ensureWindowId 重新解析。 */
  private invalidateWindowId(): void {
    this.winId = 0;
    this.winIdPending = undefined;
    this.touchFilterWinId = 0;
    this.keyFilterWinId = 0;
  }

  /**
   * 注册窗口级按键 filter（**Tab 与 F 行由 native 接管**）。平台从不下发 Tab 的 UP（窗口层实测
   * 只有 DOWN，其它键成对）；F 行按下第二个 F 键时固件会立刻放掉前一个，也没有真 Up。native
   * 侧消费这两类键、按 GLFW 语义自转发，并用 `OH_Input_GetKeyState` 与和弦 deadline 结算
   * 释放（见 `inputKeyTick`）；其它键不拦截。窗口 id / 幂等门 / 注销时机与既有两个 filter 一致。
   */
  private ensureKeyFilter(): void {
    if (this.disposed) {
      return;
    }
    this.ensureWindowId().then((wid: number) => {
      if (this.disposed || wid <= 0 || this.keyFilterWinId === wid) {
        return;
      }
      const b = this.bridge;
      if (b === undefined || b.keyFilterStart === undefined) {
        hilog.info(LOG_DOMAIN, LOG_TAG, 'key filter start skipped: bridge/entry unavailable');
        return;
      }
      try {
        const rc: number = b.keyFilterStart(wid);
        if (rc === 0) {
          this.keyFilterWinId = wid;
        }
        hilog.info(LOG_DOMAIN, LOG_TAG, 'key filter start: win=%{public}d rc=%{public}d', wid, rc);
      } catch (e) {
        hilog.info(LOG_DOMAIN, LOG_TAG, 'key filter start err: %{public}s', JSON.stringify(e));
      }
    });
  }

  /**
   * 注册触屏 filter。
   * 必须挂在**与鼠标无关**的时机（桥就绪 / 页面挂载）：手机上压根没有鼠标事件，
   * 若挂在 pushMouseMap（只在 MouseAction.Move 里调）则**永远注册不上** ✗。
   * 原点/缩放由触屏路径独立标定（handleTouchMap）；触屏原点尚未标定时 native 无法表达
   * "未标定"，故按 0 处理，而不是把 -1e9 哨兵当合法值传下去（否则首手势坐标被打成极端值）。
   * **幂等**：以 winId 为界，同一窗口只注册一次（native 同窗口重复调用只做参数刷新、不重注册）。
   * 调用方必须经**桥就绪契约**（start() 的 whenBridgeSelected）：绝不"读当前桥值再判空"静默跳过。
   */
  private ensureTouchFilter(): void {
    if (this.disposed) {
      return;
    }
    this.ensureWindowId().then((wid: number) => {
      if (this.disposed) {
        return;
      }
      if (wid <= 0) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'touch filter start skipped: window id unresolved');
        return;
      }
      if (this.touchFilterWinId === wid) {
        return;
      }
      // 先由窗口几何播种触屏原点，再注册 native filter：否则首个触摸事件到达 native 时
      // 原点仍是 (0,0)，首击会按未偏移的内容坐标落点（实测首击会点到错误按钮），
      // 直到 ArkUI onTouch 的 handleTouchMap 异步回填原点后第二击才正常。
      this.seedTouchOriginFromWindow().then(() => {
        if (this.disposed || this.touchFilterWinId === wid) {
          return;
        }
        this.applyTouchFilter(wid);
      });
    });
  }

  /**
   * 从窗口属性预标定触屏原点：内容区左上角在 display 上的物理 px =
   * `windowRect.left/top + drawableRect.left/top`（drawableRect 相对窗口左上角）。
   * 目的：让 native touch filter 在**首次触摸之前**就有正确原点（见 ensureTouchFilter）。
   * 失败/未就绪不致命：首次触摸时 handleTouchMap 仍会按 TouchObject 重新标定。
   */
  private seedTouchOriginFromWindow(): Promise<void> {
    return window.getLastWindow(this.ctx).then((w: window.Window) => {
      if (this.disposed) {
        return;
      }
      const props: window.WindowProperties = w.getWindowProperties();
      const wr: window.Rect = props.windowRect;
      const dr: window.Rect = props.drawableRect;
      if (wr === undefined || dr === undefined) {
        return;
      }
      const ox: number = wr.left + dr.left;
      const oy: number = wr.top + dr.top;
      if (!Number.isFinite(ox) || !Number.isFinite(oy) || ox < 0 || oy < 0) {
        hilog.info(LOG_DOMAIN, LOG_TAG,
          'touch origin seed skipped: invalid geometry win=(%{public}d,%{public}d) drawable=(%{public}d,%{public}d)',
          wr.left, wr.top, dr.left, dr.top);
        return;
      }
      if (this.touchOriginValid && Math.abs(ox - this.touchOriginX) < 0.5 &&
        Math.abs(oy - this.touchOriginY) < 0.5) {
        return;
      }
      this.touchOriginX = ox;
      this.touchOriginY = oy;
      this.touchOriginValid = true;
      hilog.info(LOG_DOMAIN, LOG_TAG,
        'touch origin seed: win=(%{public}d,%{public}d) drawable=(%{public}d,%{public}d) -> origin=(%{public}d,%{public}d)',
        wr.left, wr.top, dr.left, dr.top, ox, oy);
    }).catch((e: Error) => {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'touch origin seed fail: %{public}s', e.message ?? '');
    });
  }

  /** 窗口重新获焦（可能被移动/换屏）后刷新触屏原点并同步 native 参数（不重置手势）。 */
  private refreshTouchOrigin(): void {
    this.ensureWindowId().then((wid: number) => {
      if (this.disposed || wid <= 0) {
        return;
      }
      this.seedTouchOriginFromWindow().then(() => {
        if (this.disposed || this.touchFilterWinId !== wid) {
          return;
        }
        // 同一窗口：startTouchFilter 是幂等参数刷新（native 不重置手势状态）。
        this.startTouchFilter(wid);
      });
    });
  }

  /**
   * 触屏 filter 下发**内核**：**唯一**做 native 调用 + **成功才写幂等门**的地方。
   * 启动注册（[applyTouchFilter]）与迟到的原点刷新（handleTouchMap）**共用它** ⇒ 门不再被绕过、
   * 不会与启动注册叠成"双注册"（LOW 5）。
   * **此处不打 info 日志** —— 它会被高频链路（handleTouchMap 每次原点变化）走到；启动路径的留痕
   * 由 [applyTouchFilter] 负责，异常则在此留一条 error（error 级不触发高频日志检查）。
   * 返回 native rc（桥/入口不可用或抛异常 = -1）。
   */
  private startTouchFilter(wid: number): number {
    const b = this.bridge;
    if (b === undefined || b.touchFilterStart === undefined) {
      return -1;
    }
    const s: number = this.renderScale > 0 ? this.renderScale : 1;
    const ox: number = this.touchOriginValid ? this.touchOriginX : 0;
    const oy: number = this.touchOriginValid ? this.touchOriginY : 0;
    try {
      const rc = b.touchFilterStart?.(wid, ox, oy, s, this.touchAsMouse, this.touchSens) ?? -1;
      if (rc === 0) {
        this.touchFilterWinId = wid;
      }
      return rc;
    } catch (e) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'touch filter start err: %{public}s', JSON.stringify(e));
      return -1;
    }
  }

  /**
   * **启动路径**的触屏 filter 注册（经桥就绪契约进入）。先按"桥未选定 / 该 HSP 未导出入口"分别留痕，
   * 再走内核 [startTouchFilter]。措辞/级别与同案对齐：前者对齐 `bindOverlay` 的 "bridge not
   * selected"（info）；后者是**能力缺失**（旧版 HSP 无该导出），与 `notifyWindowActive` 的 `?.`
   * 同一判据 —— 绝不是"桥不可用"（旧文案在此必然失真）。
   */
  private applyTouchFilter(wid: number): void {
    const b = this.bridge;
    if (b === undefined) {
      // 桥尚未选定（本路径正常不会发生：ensureTouchFilter 经桥就绪契约进入）⇒ 留痕、保持可重试。
      hilog.info(LOG_DOMAIN, LOG_TAG, 'touch filter start skipped: bridge not selected');
      return;
    }
    if (b.touchFilterStart === undefined) {
      hilog.info(LOG_DOMAIN, LOG_TAG,
        'touch filter start skipped: touchFilterStart not exported by current bridge (old HSP?)');
      return;
    }
    const rc = this.startTouchFilter(wid);
    hilog.info(LOG_DOMAIN, LOG_TAG,
      'touch filter start: win=%{public}d rc=%{public}d origin=(%{public}d,%{public}d)',
      wid, rc, Math.round(this.touchOriginValid ? this.touchOriginX : 0),
      Math.round(this.touchOriginValid ? this.touchOriginY : 0));
  }

  /** 启动 grab 轮询 + 采样率 overlay（页面挂载时调用）。 */
  start(showInputRate: boolean): void {
    // 滚轮速度（高级选项，读应用级全局设置）；窗口存活期内固定，改后下次开窗生效。
    this.scrollScale = new SettingsTools(this.ctx).scrollSpeedPercent() / 100;
    this.touchAsMouse = new SettingsTools(this.ctx).touchAsMouse();
    this.touchSens = new SettingsTools(this.ctx).touchSensitivityPercent() / 100;
    // 触屏 filter 必须挂在与鼠标无关的时机。桥是 async 懒加载（ensureBridge → whenBridgeSelected）：
    // 此处**等"桥已选定"**再注册，而不是读 currentBridge() 的当前值判空 —— 后者未选定即 undefined，
    // 会让启动注册被静默跳过（2026-09-29 c6a10f8 起：鼠标不动时触屏全废）。失败必留痕。
    this.ensureBridge().then((b: JreLibModule | undefined) => {
      if (this.disposed) {
        return;
      }
      if (b === undefined) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'touch filter start skipped: bridge not selected');
        return;
      }
      this.ensureTouchFilter();
      this.ensureKeyFilter(); // 窗口级按键 filter：Tab 由 native 接管
    }).catch((e: Error) => {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'touch register bridge err: %{public}s',
        JSON.stringify(e.message));
    });
    this.grabPollTimer = setInterval(() => {
      this.pollGrabbing();
    }, GRAB_POLL_MS);
    if (showInputRate) {
      this.startRateTimer();
    }
  }

  private startRateTimer(): void {
    if (this.rateTimer >= 0) {
      return;
    }
    this.rateTimer = setInterval(() => {
      const b = this.bridge;
      if (b !== undefined && b.meowGetInputRate !== undefined) {
        this.onRate(b.meowGetInputRate());
      }
    }, RATE_POLL_MS);
  }

  /** 页面销毁：清定时器 + 兜底解锁/补键 + 注销窗口级触屏 filter。 */
  dispose(): void {
    this.disposed = true;
    if (this.grabPollTimer >= 0) {
      clearInterval(this.grabPollTimer);
      this.grabPollTimer = -1;
    }
    if (this.rateTimer >= 0) {
      clearInterval(this.rateTimer);
      this.rateTimer = -1;
    }
    this.clearImePending();
    if (this.imeCooldownTimer >= 0) {
      clearTimeout(this.imeCooldownTimer);
      this.imeCooldownTimer = -1;
    }
    this.imeCooldown = false;
    this.cleanupInput();
  }

  // ---- 桥懒加载 ----

  /**
   * 取到"本进程选定桥"（与 GameWindow 经 setBridge 注入的是同一个对象）。
   * 走 [`whenBridgeSelected()`]（桥就绪契约）：**等"已选定"事件**，而不是读 `currentBridge()`
   * 的当前值 —— 后者未选定即 `undefined`，会让所有"就绪后做一次"的调用被静默跳过
   * （2026-09-29 c6a10f8 起触屏注册被跳过的根因）；桥调用仍打到"起 JVM 的那个 HSP 模块"。
   */
  private async ensureBridge(): Promise<JreLibModule | undefined> {
    if (this.bridge !== undefined) {
      return this.bridge;
    }
    try {
      const b = await whenBridgeSelected();
      this.bridge = b;
      return b;
    } catch (e) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'bridge readiness wait fail: %{public}s', JSON.stringify(e));
      return undefined;
    }
  }

  // ---- 发送原语（全部直连自研 meowcraftbridge，同步无锁）----

  /** 由 pressed 按下集合实时推导 GLFW mods（丢失/重复事件可自愈）。 */
  private currentMods(): number {
    let m: number = 0;
    if (this.isDown(KeyCode.KEYCODE_CTRL_LEFT) || this.isDown(KeyCode.KEYCODE_CTRL_RIGHT)) {
      m |= GLFW_MOD_CTRL;
    }
    if (this.isDown(KeyCode.KEYCODE_SHIFT_LEFT) || this.isDown(KeyCode.KEYCODE_SHIFT_RIGHT)) {
      m |= GLFW_MOD_SHIFT;
    }
    if (this.isDown(KeyCode.KEYCODE_ALT_LEFT) || this.isDown(KeyCode.KEYCODE_ALT_RIGHT)) {
      m |= GLFW_MOD_ALT;
    }
    if (this.isDown(KeyCode.KEYCODE_META_LEFT) || this.isDown(KeyCode.KEYCODE_META_RIGHT)) {
      m |= GLFW_MOD_SUPER;
    }
    return m;
  }

  private isDown(kc: number): boolean {
    return this.pressed.has(kc);
  }

  private sendKey(glfwKey: number, action: number): void {
    this.sendKeyMods(glfwKey, action, this.currentMods());
  }

  private sendKeyMods(glfwKey: number, action: number, mods: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendKey === undefined) {
      return;
    }
    b.meowSendKey(glfwKey, 0, action, mods);
  }

  private sendMouseButton(glfwBtn: number, action: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendMouseButton === undefined) {
      return;
    }
    b.meowSendMouseButton(glfwBtn, action, this.currentMods());
  }

  private sendCursorPos(x: number, y: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendCursorPos === undefined) {
      return;
    }
    b.meowSendCursorPos(x, y);
  }

  /**
   * 诊断埋点：带来源标签的位移（常开；限频 + 去重）。
   * 规则与 SDL/桥侧一致：按键后 400ms 内每个 src 至少一条（同 src 限 50ms），
   * 平时首见/换源/每 1s 一条 —— 正常游玩不刷屏，按键同帧必留痕。
   * 与 SDL 侧 `MeowSDL: BUTTON`/`MOTION` 对读即可定位位移来源。
   */
  private traceMotion(src: string, x: number, y: number): void {
    const now: number = Date.now();
    const burst: boolean = now <= this.traceButtonUntilMs;
    const switched: boolean = this.traceLastSrc !== src;
    if (burst) {
      if (!switched && now - this.traceLastMs < 50) {
        return;
      }
    } else if (!switched && now - this.traceLastMs < 1000) {
      return;
    }
    this.traceLastMs = now;
    this.traceLastSrc = src;
    hilog.info(LOG_DOMAIN, LOG_TAG,
      'MeowSDL: MOTION src=%{public}s x=%{public}f y=%{public}f grabbing=%{public}d',
      src, x, y, this.grabNative ? 1 : 0);
  }

  /** 诊断埋点：左键按下/抬起（与 SDL 侧 `MeowSDL: BUTTON` 对时）。 */
  private traceButton(down: boolean, btn: number): void {
    this.traceButtonUntilMs = Date.now() + 400;
    hilog.info(LOG_DOMAIN, LOG_TAG,
      'MeowSDL: BUTTON %{public}s src=arkts btn=%{public}d grabbing=%{public}d',
      down ? 'down' : 'up', btn, this.grabNative ? 1 : 0);
  }

  private sendScroll(x: number, y: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendScroll === undefined) {
      return;
    }
    b.meowSendScroll(x, y);
  }

  // ---- 隐形 IME ----

  private setImeText(v: string): void {
    this.imeText = v;
    this.onImeText(v);
  }

  /** 发送一次 GLFW 键 press+release（mods=0），IME 会话内的聊天注入用。 */
  private sendImeKey(glfwKey: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendKey === undefined) {
      return;
    }
    b.meowSendKey(glfwKey, 0, GLFW_PRESS, 0);
    b.meowSendKey(glfwKey, 0, GLFW_RELEASE, 0);
  }

  /** 把 seg 逐 UTF-32 codepoint（代理对合成）注入 MC 聊天。 */
  private sendImeChars(seg: string): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendChar === undefined) {
      return;
    }
    const n: number = seg.length;
    let i: number = 0;
    while (i < n) {
      const u: number = seg.charCodeAt(i);
      if (u >= 0xd800 && u <= 0xdbff && i + 1 < n) {
        const lo: number = seg.charCodeAt(i + 1);
        if (lo >= 0xdc00 && lo <= 0xdfff) {
          b.meowSendChar(((u - 0xd800) << 10) + (lo - 0xdc00) + 0x10000, 0);
          i += 2;
          continue;
        }
      }
      b.meowSendChar(u, 0);
      i += 1;
    }
  }

  /** 连续发送 count 次 BACKSPACE（press+release），删除 MC 聊天尾部。 */
  private sendImeBackspaces(count: number): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendKey === undefined) {
      return;
    }
    let k: number = 0;
    while (k < count) {
      b.meowSendKey(GLFW_KEY_BACKSPACE, 0, GLFW_PRESS, 0);
      b.meowSendKey(GLFW_KEY_BACKSPACE, 0, GLFW_RELEASE, 0);
      k += 1;
    }
  }

  /** 清除待激活意图（去激活 / 销毁 / 超时）。 */
  private clearImePending(): void {
    this.imePending = false;
  }

  /** 登记“想激活 IME”的意图；重复登记不重置计时（超时从首次起算）。 */
  private armImePending(): void {
    if (this.imeActive || this.imePending) {
      return;
    }
    this.imePending = true;
    this.imePendingSinceMs = Date.now();
  }

  /** grab 中按了开聊键（T//）：登记待激活，由 grab 轮询等到 MC 释放 grab 后激活。 */
  private onChatOpeningKey(): void {
    this.armImePending();
  }

  private activateIme(): void {
    if (this.imeActive) {
      return;
    }
    this.imeActive = true;
    this.setImeText('');
    this.imeLast = '';
    this.imeLocalDeleted = false;
    hilog.info(LOG_DOMAIN, LOG_TAG, 'IME activate');
    this.focus('ime-input');
  }

  private deactivateIme(): void {
    if (!this.imeActive) {
      return;
    }
    this.clearImePending();
    this.imeActive = false;
    this.imeLast = '';
    this.setImeText('');
    this.imeLocalDeleted = false;
    this.imeCooldown = true;
    if (this.imeCooldownTimer >= 0) {
      clearTimeout(this.imeCooldownTimer);
    }
    this.imeCooldownTimer = setTimeout(() => {
      this.imeCooldownTimer = -1;
      this.imeCooldown = false;
    }, IME_COOLDOWN_MS);
    hilog.info(LOG_DOMAIN, LOG_TAG, 'IME deactivate');
    this.focus('game-xc');
  }

  private cancelImeByEsc(): void {
    // 只负责去激活；Esc 的转发统一由 handleImeKey 负责（避免激活时重复发两次 Esc）。
    if (!this.imeActive) {
      return;
    }
    this.deactivateIme();
  }

  /** TextInput onSubmit（IME 非组字期 Enter）：发 ENTER 给 MC 提交 → 去激活。 */
  submitImeText(): void {
    if (!this.imeActive) {
      return;
    }
    hilog.info(LOG_DOMAIN, LOG_TAG, 'IME submit diff len=%{public}d', this.imeText.length);
    this.sendImeKey(GLFW_KEY_ENTER);
    this.deactivateIme();
  }

  /** TextInput onChange：本地缓冲镜像 + 尾差同步（详见 notes/09/13、14）。 */
  syncImeText(v: string): void {
    // Guard + advance the mirror BEFORE setImeText(): writing the bound TextInput
    // text can re-fire onChange synchronously, which used to re-enter here and
    // send the same tail twice (duplicated characters in MC chat).
    if (v === this.imeLast) {
      return;
    }
    const last: string = this.imeLast;
    this.imeLast = v;
    this.setImeText(v);
    const b = this.bridge;
    if (b === undefined || b.meowSendChar === undefined || b.meowSendKey === undefined) {
      return;
    }
    if (v.startsWith(last)) {
      this.imeLocalDeleted = false;
      this.sendImeChars(v.substring(last.length));
    } else if (last.startsWith(v)) {
      this.imeLocalDeleted = true;
      this.sendImeBackspaces(last.length - v.length);
    } else {
      const nLast: number = last.length;
      const nV: number = v.length;
      const max: number = nLast < nV ? nLast : nV;
      let p: number = 0;
      while (p < max && last.charCodeAt(p) === v.charCodeAt(p)) {
        p += 1;
      }
      this.imeLocalDeleted = nLast - p > 0;
      this.sendImeBackspaces(nLast - p);
      this.sendImeChars(v.substring(p));
    }
  }

  // ---- grab 轮询与应用 ----

  private scheduleImeForMenu(): void {
    if (this.imeActive || this.imeCooldown || this.imePending) {
      return;
    }
    this.armImePending();
  }

  /**
   * 待激活意图的推进（由 pollGrabbing 每 16ms 调一次）。条件成立即激活；超时明确放弃。
   * - 冷却中不激活：保留原 !imeCooldown 的"防 Esc 后被抢回焦点"语义（冷却结束前超时则放弃）。
   * - grab 未释放绝不激活：不与 MC 抢焦点。
   */
  private pollImePending(): void {
    if (!this.imePending) {
      return;
    }
    if (this.imeActive) {
      this.clearImePending();
      return;
    }
    const timedOut: boolean = Date.now() - this.imePendingSinceMs >= IME_ACTIVATE_TIMEOUT_MS;
    if (this.imeCooldown) {
      if (timedOut) {
        this.clearImePending();
        hilog.info(LOG_DOMAIN, LOG_TAG, 'IME pending dropped (cooldown)');
      }
      return;
    }
    if (!this.grabNative) {
      this.clearImePending();
      this.activateIme();
      return;
    }
    if (timedOut) {
      this.clearImePending();
      hilog.info(LOG_DOMAIN, LOG_TAG, 'IME activate timeout: grab held >%{public}dms',
        IME_ACTIVATE_TIMEOUT_MS);
    }
  }

  private pollGrabbing(): void {
    const b = this.bridge;
    if (b === undefined || b.meowGetGrabbing === undefined) {
      return;
    }
    const want: boolean = b.meowGetGrabbing() !== 0;
    if (want !== this.grabNative) {
      this.grabNative = want;
      hilog.info(LOG_DOMAIN, LOG_TAG, 'grab->%{public}d', want ? 1 : 0);
      if (want && this.imeActive) {
        this.deactivateIme();
      }
      this.setGrab(want);
      this.onGrab(want);
    }
    if (!want && !this.imeActive) {
      this.scheduleImeForMenu();
    }
    this.pollImePending();
    /* 键状态轮询：结算 native 欠 MC 的 RELEASE（Tab 全程、F 行的和弦假按住）。空操作时
     * 只是一次空遍历。 */
    b.inputKeyTick?.();
  }

  /** 焦点回到 XComponent：若 MC 仍想 grab，按需重锁光标；并刷新触屏原点（窗口可能已移动）。 */
  onFocusGained(): void {
    this.refreshTouchOrigin();
    this.setGrab(this.grabNative);
  }

  private async setGrab(target: boolean): Promise<void> {
    if (this.grabApplied === target || this.grabBusy) {
      return;
    }
    this.grabBusy = true;
    try {
      if (target) {
        // window id 走共享的 ensureWindowId()（不再单独 getLastWindow；与 filter 同源）。
        const wid: number = await this.ensureWindowId();
        if (wid <= 0) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'lockCursor: window id unresolved, skip');
          return;
        }
        const b = await this.ensureBridge();
        if (b === undefined || b.lockCursor === undefined) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'lockCursor: bridge/lockCursor unavailable');
          return;
        }
        this.vx = this.frameW / 2;
        this.vy = this.frameH / 2;
        if (this.nativeGrabInput) {
          b.meowGrabReset?.(this.vx, this.vy);
        } else {
          this.sendCursorPos(this.vx, this.vy);
        }
        this.traceMotion('arkts-grabreset', this.vx, this.vy);
        const rc: number = b.lockCursor(wid, false);
        hilog.info(LOG_DOMAIN, LOG_TAG, 'lockCursor windowId=%{public}d rc=%{public}d',
          wid, rc);
        if (rc !== 0) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'lockCursor failed, skip hiding pointer');
          return;
        }
        try {
          pointer.setPointerVisibleSync(false);
        } catch (e) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'pointer hide fail: %{public}s', JSON.stringify(e));
        }
        this.grabApplied = true;
      } else {
        try {
          pointer.setPointerVisibleSync(true);
        } catch (e) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'pointer show fail: %{public}s', JSON.stringify(e));
        }
        const b = await this.ensureBridge();
        if (b !== undefined && b.unlockCursor !== undefined && this.winId > 0) {
          const rc: number = b.unlockCursor(this.winId);
          hilog.info(LOG_DOMAIN, LOG_TAG, 'unlockCursor windowId=%{public}d rc=%{public}d',
            this.winId, rc);
        }
        this.grabApplied = false;
      }
    } catch (e) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'setGrab fail: %{public}s', JSON.stringify(e));
    } finally {
      this.grabBusy = false;
      // Reconcile a dropped edge: if grabNative flipped while this call was
      // awaiting, pollGrabbing's setGrab bailed out on grabBusy, leaving
      // grabApplied !== grabNative (stale cursor lock). Re-run once for the
      // latest intent; the recursive call cannot re-enter while busy, applies
      // the current target, and then grabApplied === grabNative so it stops.
      if (this.grabApplied !== this.grabNative) {
        void this.setGrab(this.grabNative);
      }
    }
  }

  // ---- 键盘 / 鼠标 / 滚轮转发 ----

  handleKey(event: KeyEvent): void {
    if (this.imeActive) {
      event.stopPropagation();
      return;
    }
    const kc: number = event.keyCode;
    const modBit: number = keyModFlag(kc);
    const down: boolean = event.type === KeyType.Down;
    if (down) {
      if (kc === KeyCode.KEYCODE_ESCAPE && this.grabApplied) {
        this.setGrab(false);
      }
      let action: number = GLFW_PRESS;
      if (this.pressed.has(kc)) {
        action = GLFW_REPEAT;
      } else {
        this.pressed.add(kc);
      }
      const gk: number = toGlfwKey(kc);
      if (gk !== 0) {
        this.sendKey(gk, action);
      }
      if (action === GLFW_PRESS && this.grabNative &&
        (gk === GLFW_KEY_T || gk === GLFW_KEY_SLASH)) {
        this.onChatOpeningKey();
      }
      // Text insertion is handled SOLELY by the invisible-IME onChange path
      // (GameWindow TextInput.onChange -> syncImeText -> sendImeChars). Sending
      // the key's unicode here as well duplicated every character in MC (the SDL
      // path had both the XComponent onKeyEvent and the IME onChange active).
      // The key event above still reaches MC for key bindings.
    } else {
      const wasDown: boolean = this.pressed.has(kc);
      if (wasDown) {
        const gk: number = toGlfwKey(kc);
        this.pressed.delete(kc);
        if (gk !== 0) {
          this.sendKey(gk, GLFW_RELEASE);
        }
      }
      if (modBit !== 0) {
        this.pressed.delete(kc);
      }
    }
    event.stopPropagation();
  }

  /**
   * onKeyPreIme 回调：在输入法**之前**截获物理键（官方：按键优先派发给输入法，应用可用
   * onKeyPreIme 提前感知）。把会被输入法吞掉的可打印键另外转发给 MC —— 按键绑定需要 key
   * 事件；返回 false（见 GameWindow）让输入法照常收字符做文本合成 → 绑定与中文 IME 兼得。
   * 仅处理 [32,126] 且无 Ctrl/Alt/Super 组合；其余键/组合仍走 handleImeKey / handleKey，避免双发。
   */
  preImeKey(event: KeyEvent): void {
    const gk: number = toGlfwKey(event.keyCode);
    if (gk < 32 || gk > 126) {
      return;
    }
    const mods: number = this.currentMods();
    if ((mods & (GLFW_MOD_CTRL | GLFW_MOD_ALT | GLFW_MOD_SUPER)) !== 0) {
      return;
    }
    this.sendKey(gk, event.type === KeyType.Down ? GLFW_PRESS : GLFW_RELEASE);
  }

  /** IME 激活期间隐形 TextInput 收到的物理键（详见 notes/09/13、14）。 */
  handleImeKey(event: KeyEvent): void {
    const kc: number = event.keyCode;
    const modBit: number = keyModFlag(kc);
    const down: boolean = event.type === KeyType.Down;
    if (kc === KeyCode.KEYCODE_ESCAPE) {
      if (down) {
        // Esc 必须【永远】转发给 MC：此前只在 imeActive 时经 cancelImeByEsc 转发，一旦处于
        // "IME 未激活但隐形 TextInput 仍持有焦点"的状态，Esc 就被 stopPropagation 吞掉 →
        // 游戏里按 Esc 无反应（打不开暂停菜单）。
        this.sendImeKey(GLFW_KEY_ESCAPE);
        this.cancelImeByEsc();          // 若 IME 激活则去激活（不再重复发 Esc）
      }
      event.stopPropagation();
      return;
    }
    const gk: number = toGlfwKey(kc);
    if (kc === KeyCode.KEYCODE_DEL || kc === KeyCode.KEYCODE_FORWARD_DEL) {
      if (down) {
        if (this.imeText.length === 0 && gk !== 0) {
          this.pressed.add(kc);
          this.sendKey(gk, GLFW_PRESS);
        }
      } else {
        const had: boolean = this.pressed.delete(kc);
        if (had) {
          if (gk !== 0) {
            this.sendKey(gk, GLFW_RELEASE);
          }
        } else if (gk !== 0) {
          const localDeleted: boolean = this.imeLocalDeleted;
          this.imeLocalDeleted = false;
          if (this.imeText.length === 0 && !localDeleted) {
            this.sendImeKey(gk);
          }
        }
      }
      event.stopPropagation();
      return;
    }
    const editingKey: boolean =
      kc === KeyCode.KEYCODE_DPAD_LEFT || kc === KeyCode.KEYCODE_DPAD_RIGHT ||
      kc === KeyCode.KEYCODE_MOVE_HOME || kc === KeyCode.KEYCODE_MOVE_END;
    if (down) {
      let action: number = GLFW_PRESS;
      if (this.pressed.has(kc)) {
        action = GLFW_REPEAT;
      } else {
        this.pressed.add(kc);
      }
      const mods: number = this.currentMods();
      const combo: boolean = (mods & (GLFW_MOD_CTRL | GLFW_MOD_ALT | GLFW_MOD_SUPER)) !== 0;
      // 可打印键的 key 由 onKeyPreIme（preImeKey，输入法之前截获）另行转发；此处按"纯文本"
      // 抑制以免双发。组合键（Ctrl/Alt/Super）仍走本路径。文本插字仍只经 onChange → char。
      const plainText: boolean = !combo && gk >= 32 && gk <= 126;
      if (gk !== 0 && !editingKey && !plainText) {
        this.sendKey(gk, action);
      }
    } else {
      const wasDown: boolean = this.pressed.has(kc);
      const mods: number = this.currentMods();
      const combo: boolean = (mods & (GLFW_MOD_CTRL | GLFW_MOD_ALT | GLFW_MOD_SUPER)) !== 0;
      const plainText: boolean = !combo && gk >= 32 && gk <= 126;
      const forward: boolean = gk !== 0 && !editingKey && !plainText;
      if (wasDown) {
        this.pressed.delete(kc);
        if (forward) {
          this.sendKey(gk, GLFW_RELEASE);
        }
      } else if (modBit !== 0) {
        this.pressed.delete(kc);
      }
    }
    event.stopPropagation();
  }

  /** !grab：XComponent 本地坐标(vp) → MC framebuffer 像素绝对坐标。 */
  private sendAbsCursor(x: number, y: number): void {
    const cw: number = this.xcVpW > 0 ? this.xcVpW : this.frameW;
    const ch: number = this.xcVpH > 0 ? this.xcVpH : this.frameH;
    let rx: number = cw > 0 ? x / cw : 0;
    let ry: number = ch > 0 ? y / ch : 0;
    if (rx < 0) {
      rx = 0;
    } else if (rx > 1) {
      rx = 1;
    }
    if (ry < 0) {
      ry = 0;
    } else if (ry > 1) {
      ry = 1;
    }
    this.traceMotion('arkts-abs', Math.round(rx * this.frameW), Math.round(ry * this.frameH));
    this.sendCursorPos(Math.round(rx * this.frameW), Math.round(ry * this.frameH));
  }

  handleMouse(event: MouseEvent): void {
    if (event.action === MouseAction.Press) {
      const gb: number = glfwMouseButton(event.button);
      if (gb >= 0) {
        if (!this.grabNative) {
          this.sendAbsCursor(event.x, event.y);
        }
        this.traceButton(true, gb);
        this.sendMouseButton(gb, GLFW_PRESS);
        if (!this.grabNative && this.imeActive) {
          this.refocusImeAfterClick();
        }
      }
    } else if (event.action === MouseAction.Release || event.action === MouseAction.CANCEL) {
      const gb: number = glfwMouseButton(event.button);
      if (gb >= 0) {
        this.traceButton(false, gb);
        this.sendMouseButton(gb, GLFW_RELEASE);
      }
    } else if (event.action === MouseAction.Move) {
      if (this.grabNative) {
        if (!this.nativeGrabInput) {
          const dx: number = event.rawDeltaX ?? 0;
          const dy: number = event.rawDeltaY ?? 0;
          if (dx !== 0 || dy !== 0) {
            this.vx += dx * CURSOR_SENS;
            this.vy += dy * CURSOR_SENS;
            this.sendCursorPos(this.vx, this.vy);
            this.traceMotion('arkts-rawdelta', this.vx, this.vy);
          }
        }
      } else {
        this.pushMouseMap(event);
        if (!this.filterActive) {
          this.sendAbsCursor(event.x, event.y);
        }
      }
    }
    event.stopPropagation();
  }

  handleAxis(event: AxisEvent): void {
    if (event.action === AxisAction.UPDATE) {
      const v: number = event.getVerticalAxisValue();
      const h: number = event.getHorizontalAxisValue();
      if (v !== 0) {
        // ArkUI 轴值单位 vp，一格滚轮远大于 1 → 归一化到 ±1/格，再乘高级选项的速度倍率。
        this.pushScroll(0, (-v / SCROLL_VP_PER_NOTCH) * this.scrollScale); // 正=向下 -> GLFW +y=向上
      }
      if (h !== 0) {
        this.pushScroll((-h / SCROLL_VP_PER_NOTCH) * this.scrollScale, 0); // 水平：负向左
      }
    }
    event.propagation();
  }

  /** 滚轮累计发射：把归一化后的增量累计到整数"格"再下发（native ring 为 int，会截断小数）。 */
  private pushScroll(dx: number, dy: number): void {
    this.scrollAccX += dx;
    this.scrollAccY += dy;
    const ix = Math.trunc(this.scrollAccX);
    const iy = Math.trunc(this.scrollAccY);
    if (ix !== 0 || iy !== 0) {
      this.scrollAccX -= ix;
      this.scrollAccY -= iy;
      this.sendScroll(ix, iy);
    }
  }

  /**
   * 用 TouchEvent 反算组件原点并推给 native touch filter。
   * 与 pushMouseMap 同一公式、同一单位口径（TouchObject.displayX/x 均为 vp，
   * 乘 frameW/xcVpW 得物理 px；native filter 给的 display 坐标正是物理 px，两边一致）。
   * 必须存在：原点原本只从**鼠标**事件反算，纯触屏设备上会一直是哨兵 -1e9 ⇒ 光标乱飞。
   * 结果写入触屏专用 touchOriginX/Y（与鼠标 mapOx/mapOy 分离），避免干扰鼠标路径的去重。
   * window id 走共享的 ensureWindowId()（不再依赖 filterWinId —— 那曾是鼠标派生值）。
   */
  handleTouchMap(event: TouchEvent): void {
    if (this.disposed) {
      return;
    }
    const b = this.bridge;
    if (b === undefined || b.touchFilterStart === undefined || event.touches === undefined) {
      return;
    }
    const t: TouchObject | undefined = event.touches.length > 0 ? event.touches[0] : undefined;
    if (t === undefined) {
      return;
    }
    const s: number = this.renderScale > 0 ? this.renderScale : 1;
    const sx = this.xcVpW > 0 ? this.frameW / this.xcVpW : 1;
    const sy = this.xcVpH > 0 ? this.frameH / this.xcVpH : 1;
    const ox: number = (t.displayX - s * t.x) * sx;
    const oy: number = (t.displayY - s * t.y) * sy;
    /* 去重（与 pushMouseMap 同口径）：原点没变就不重推。native 的 touchFilterStart 是
     * "参数刷新"入口，少推一次就少一份"刷新路径参与手势"的风险。 */
    if (this.touchOriginValid && Math.abs(ox - this.touchOriginX) < 0.5 &&
      Math.abs(oy - this.touchOriginY) < 0.5) {
      return;
    }
    this.touchOriginX = ox;
    this.touchOriginY = oy;
    this.touchOriginValid = true;
    this.ensureWindowId().then((wid: number) => {
      if (this.disposed || wid <= 0) {
        return;
      }
      // 与启动注册共用同一内核（同一下发 + 同一幂等门）：迟到的原点刷新不再绕过门
      // ⇒ 也就不会与启动注册叠成"双注册"。内核用刚写入的 touchOriginX/Y，值等价。
      this.startTouchFilter(wid);
    });
  }

  /**
   * 上报虚拟按键排除区（display px CSV "x,y,w,h;..."；空串清空）给 native touch filter。
   * 静态：TouchControlsView 只有回调、拿不到控制器实例，故自行经桥就绪契约转调。
   * 命中区内的手指只按虚拟按键，不驱动 MC 光标/点击。
   * 排除区常在**桥选定之前**就上报（覆盖层在页面挂载期即完成布局）⇒ 走 [`runWithBridge()`]：
   * 未就绪则入队、选定后按序补发（旧的"读当前值 + b?." 会在此静默 no-op ⇒ 排除区根本没到 native）。
   */
  static setTouchExcludeRects(csv: string): void {
    runWithBridge((b) => {
      b.touchSetExcludeRects?.(csv);
    });
  }

  /** 用 ArkUI 事件换算组件左上角的 display 像素偏移并下发（filter 直通用）。 */
  private pushMouseMap(event: MouseEvent): void {
    const b = this.bridge;
    if (b === undefined || b.mouseFilterStart === undefined) {
      return;
    }
    const s: number = this.renderScale > 0 ? this.renderScale : 1;
    const sx = this.xcVpW > 0 ? this.frameW / this.xcVpW : 1;
    const sy = this.xcVpH > 0 ? this.frameH / this.xcVpH : 1;
    // 组件布局为 1/S、视觉经 .scale(S) 放大 → displayX = 原点 + S·event.x，故须用 S·event.x 反算原点；
    // 直接用 event.x 会让原点随指针漂移 → native filter 频闪。S=1 时与原公式逐位一致。
    const ox = (event.displayX - s * event.x) * sx;
    const oy = (event.displayY - s * event.y) * sy;
    if (this.filterActive && Math.abs(ox - this.mapOx) < 0.5 &&
      Math.abs(oy - this.mapOy) < 0.5) {
      return;
    }
    this.mapOx = ox;
    this.mapOy = oy;
    // window id 与触屏路径共用 ensureWindowId()（鼠标路径不再独占该解析）。
    this.ensureWindowId().then((wid: number) => {
      if (this.disposed || wid <= 0) {
        return;
      }
      try {
        const rc = b.mouseFilterStart?.(wid, ox, oy, s) ?? -1;
        if (rc === 0 && !this.filterActive) {
          this.filterActive = true;
          hilog.info(LOG_DOMAIN, LOG_TAG,
            'pushMouseMap active win=%{public}d ox=%{public}d oy=%{public}d',
            wid, Math.round(ox), Math.round(oy));
        }
      } catch (e) {
        hilog.info(LOG_DOMAIN, LOG_TAG, 'pushMouseMap filter err: %{public}s', JSON.stringify(e));
      }
    });
  }

  /**
   * 鼠标点击后把焦点还给隐形 TextInput（防 focusOnTouch 抢焦；IME 态专用）。
   * 用一次延迟而非同步 requestFocus：点击的焦点转移由平台在本事件之后落地，同步抢回会被
   * 随后的 focusOnTouch 覆盖；延迟到下一个任务即可稳定落地（无更精确的事件可挂钩）。
   */
  private refocusImeAfterClick(): void {
    setTimeout(() => {
      if (!this.imeActive) {
        return;
      }
      this.focus('ime-input');
    }, IME_REFOCUS_AFTER_CLICK_MS);
  }

  /** 补发全部按住键的 UP（action 0），然后清空 pressed。 */
  releaseAllKeysUp(): void {
    const b = this.bridge;
    if (b === undefined || b.meowSendKey === undefined || this.pressed.size === 0) {
      this.pressed.clear();
      return;
    }
    const released: number[] = [];
    for (const kc of this.pressed) {
      const gk: number = toGlfwKey(kc);
      if (gk !== 0) {
        released.push(gk);
      }
    }
    for (const gk of released) {
      b.meowSendKey(gk, 0, 0, 0);
    }
    this.pressed.clear();
  }

  /** 生命周期兜底：解锁 + 显示指针 + 全部按键 UP（防卡键）。 */
  private cleanupInput(): void {
    this.clearImePending();
    if (this.imeCooldownTimer >= 0) {
      clearTimeout(this.imeCooldownTimer);
      this.imeCooldownTimer = -1;
    }
    this.imeCooldown = false;
    if (this.imeActive) {
      this.imeActive = false;
      this.imeLast = '';
      this.setImeText('');
      this.imeLocalDeleted = false;
    }
    this.grabNative = false;
    if (this.grabApplied) {
      this.grabApplied = false;
      try {
        pointer.setPointerVisibleSync(true);
      } catch (e) {
        hilog.info(LOG_DOMAIN, LOG_TAG, 'cleanup pointer show fail: %{public}s', JSON.stringify(e));
      }
      const b = this.bridge;
      if (b !== undefined && b.unlockCursor !== undefined && this.winId > 0) {
        try {
          const rc: number = b.unlockCursor(this.winId);
          hilog.info(LOG_DOMAIN, LOG_TAG, 'cleanup unlockCursor rc=%{public}d', rc);
        } catch (e) {
          hilog.info(LOG_DOMAIN, LOG_TAG, 'cleanup unlock fail: %{public}s', JSON.stringify(e));
        }
      }
    }
    this.stopWindowFilters();
    this.releaseAllKeysUp();
  }

  /** 注销窗口级触屏 filter 并复位触屏状态（窗口重开时可重新注册）。 */
  private stopWindowFilters(): void {
    const wid: number = this.winId;
    const b = this.bridge;
    /* 窗口/表面边界：先复位触屏状态，再失效共享 window id（下次 ensureWindowId 重新解析、
     * 触屏幂等门清零 ⇒ 允许重注册）。 */
    this.touchOriginX = 0;
    this.touchOriginY = 0;
    this.touchOriginValid = false;
    this.filterActive = false;
    this.invalidateWindowId();
    if (wid <= 0 || b === undefined) {
      return;
    }
    /* 三个窗口级 filter 一起收尾：只停一个会留下不对称，窗口重开时的行为不可预期。 */
    try {
      if (b.mouseFilterStop !== undefined) {
        b.mouseFilterStop(wid);
      }
      if (b.keyFilterStop !== undefined) {
        const krc: number = b.keyFilterStop(wid);
        hilog.info(LOG_DOMAIN, LOG_TAG, 'keyFilterStop win=%{public}d -> %{public}d', wid, krc);
      }
      if (b.touchFilterStop !== undefined) {
        const rc: number = b.touchFilterStop(wid);
        hilog.info(LOG_DOMAIN, LOG_TAG, 'touchFilterStop win=%{public}d -> %{public}d', wid, rc);
      }
    } catch (e) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'stopWindowFilters err: %{public}s', JSON.stringify(e));
    }
  }

  /**
   * 虚拟触屏按键：把覆盖层按钮转成既有的桥原语（与物理输入同一套 meowSendKey /
   * meowSendMouseButton）。down=true 按下（GLFW_PRESS），false 抬起（GLFW_RELEASE）。
   * 键盘键经 glfwToHmKey 反查 HM KeyCode 记入 pressed：这样 currentMods() 能与物理修饰键
   * 叠加、releaseAllKeysUp()（blur/dispose）能兜底释放；覆盖层对每根手指的 Up/Cancel 都会
   * 回调一次，正常路径不粘键。鼠标键 mods 同样取 currentMods()。
   */
  pressVirtual(code: number, isMouse: boolean, down: boolean): void {
    const b = this.bridge;
    if (b === undefined) {
      return;
    }
    const action: number = down ? GLFW_PRESS : GLFW_RELEASE;
    if (isMouse) {
      if (b.meowSendMouseButton === undefined) {
        return;
      }
      b.meowSendMouseButton(code, action, this.currentMods());
      return;
    }
    if (b.meowSendKey === undefined) {
      return;
    }
    const kc: number = this.glfwToHmKey(code);
    if (kc !== 0) {
      if (down) {
        this.pressed.add(kc);
      } else {
        this.pressed.delete(kc);
      }
    }
    this.sendKey(code, action);
  }

  /**
   * 系统返回（返回手势 / 返回键）等效一次 ESC 轻点：按下 + 抬起各一次。
   * 复用虚拟按键同一公开通道（pressVirtual -> meowSendKey），不新增桥/Pipeline。
   * GLFW Esc 码为 256，键盘键故 isMouse=false。
   */
  sendEscapeTap(): void {
    this.pressVirtual(256, false, true);
    this.pressVirtual(256, false, false);
  }

  /**
   * 覆盖层「输入」键（顶部中间的"输入"方块）：语义按 grab 分岔。
   * - **grab（游戏内）**：保持原行为 —— 轻点一次 T，让 MC 自己打开聊天框；MC 随即释放 grab ⇒
   *   既有轮询自动激活 IME。这条路径实机是对的，不动。
   * - **非 grab（主菜单 / 服务器列表等任何 MC GUI）**：MC 不认 T，也**不会**弹软键盘 ——
   *   它只把字符喂给自己画的 EditBox ⇒ 这里直接把隐形 IME 客户端拉起来：焦点落在它身上 ⇒
   *   系统弹软键盘 ⇒ 打字经 syncImeText 送进 MC 当前聚焦的输入框。
   * 两条分支共用一条：**用户显式点了「输入」⇒ Esc 冷却窗不该挡用户动作**（冷却只为挡轮询抢焦点）。
   */
  requestSoftKeyboard(): void {
    this.clearImeCooldown();
    // 现读 grab（不走 16ms 轮询缓存）：点击是"用户当刻"的动作，缓存可能滞后一帧，
    // 刚进 / 刚出 grab 的那个窗口里会走错分支（该窗口内点「输入」等于白点一次）。
    if (this.isGrabbingNow()) {
      this.pressVirtual(GLFW_KEY_T, false, true);
      this.pressVirtual(GLFW_KEY_T, false, false);
      return;
    }
    this.showSoftKeyboard();
  }

  /** 现读 native 的 grab 位；桥未就绪时退回轮询缓存值。 */
  private isGrabbingNow(): boolean {
    const b = this.bridge;
    if (b === undefined || b.meowGetGrabbing === undefined) {
      return this.grabNative;
    }
    return b.meowGetGrabbing() !== 0;
  }

  /** 清掉 Esc 冷却（关掉定时器并复位）。 */
  private clearImeCooldown(): void {
    if (this.imeCooldownTimer >= 0) {
      clearTimeout(this.imeCooldownTimer);
      this.imeCooldownTimer = -1;
    }
    this.imeCooldown = false;
  }

  /**
   * 非 grab 下拉起软键盘。三条依据：
   * 1. **焦点是唯一可用开关** —— 官方 FAQ：`requestFocus` 获焦后软键盘自动弹起；而 `inputMethod` 的
   *    `showSoftKeyboard()` 要 `ohos.permission.CONNECT_IME_ABILITY`（系统级），三方应用拿不到。
   * 2. **焦点没有变化时系统不会重新绑定输入法** —— 菜单态本控制器会自动激活 IME（轮询 → `activateIme`），
   *    `imeActive` 往往已是 true；此时键盘若被收起，再 `requestFocus` 同一个组件是 no-op
   *    ⇒ 先把焦点移到 XComponent，下一个任务再要回来，制造一次真正的焦点变化。
   * 3. `imeActive === false` 时焦点**必在 XComponent**（`deactivateIme()` 末尾就把焦点还给它，开窗初值是
   *    `defaultFocus`）⇒ `activateIme()` 里的 `focus('ime-input')` 本身就是一次真实焦点变化，无需再加。
   *    焦点是否真落地，看页面 `ime-input` 的 onFocus / onBlur 自证行。
   */
  private showSoftKeyboard(): void {
    this.clearImePending();
    if (!this.imeActive) {
      hilog.info(LOG_DOMAIN, LOG_TAG, 'soft keyboard: activate');
      this.activateIme();
      return;
    }
    hilog.info(LOG_DOMAIN, LOG_TAG, 'soft keyboard: refocus');
    this.focus('game-xc');
    setTimeout(() => {
      if (this.imeActive && !this.disposed) {
        this.focus('ime-input');
      }
    }, IME_REFOCUS_AFTER_CLICK_MS);
  }

  /**
   * GLFW 键码 -> HarmonyOS KeyCode（仅覆盖虚拟覆盖层用到的键：字母 / 空格 / Esc / 修饰键；
   * 只做本文件需要的反向，未知返回 0 = 仅发送、不记 pressed，不做全表反向）。
   */
  private glfwToHmKey(gk: number): number {
    if (gk >= 65 && gk <= 90) {
      return gk + 1952;
    }
    switch (gk) {
      case GLFW_KEY_SPACE:
        return KeyCode.KEYCODE_SPACE;
      case GLFW_KEY_ESCAPE:
        return KeyCode.KEYCODE_ESCAPE;
      // 258 = GLFW_KEY_TAB：GlfwInput 有 KEYCODE_TAB -> 258 映射但未导出具名常量，故按本文件
      // 既有修饰键写法直接用数值（340/341… 同此），让虚拟 Tab 记入 pressed 以便兜底释放。
      case 258:
        return KeyCode.KEYCODE_TAB;
      case 340:
        return KeyCode.KEYCODE_SHIFT_LEFT;
      case 341:
        return KeyCode.KEYCODE_CTRL_LEFT;
      case 342:
        return KeyCode.KEYCODE_ALT_LEFT;
      case 343:
        return KeyCode.KEYCODE_META_LEFT;
      case 344:
        return KeyCode.KEYCODE_SHIFT_RIGHT;
      case 345:
        return KeyCode.KEYCODE_CTRL_RIGHT;
      case 346:
        return KeyCode.KEYCODE_ALT_RIGHT;
      case 347:
        return KeyCode.KEYCODE_META_RIGHT;
      default:
        return 0;
    }
  }

  /**
   * 虚拟滚轮按键（左 / 右切物品栏格）：按一下发一格。
   * notches 的符号沿用既有滚轮约定（与 handleAxis/pushScroll 一致）：正 = 向上滚（GLFW +y），负 = 向下滚。
   * 与既有滚轮路径一致：先乘滚轮速度倍率，再经 pushScroll 累计成整格下发（handleAxis 也是
   * 先乘 scrollScale 再 pushScroll；pushScroll 自身不乘）。
   */
  scrollVirtual(notches: number): void {
    this.pushScroll(0, notches * this.scrollScale);
  }
}
