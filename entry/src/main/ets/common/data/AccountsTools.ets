import { common } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { util } from '@kit.ArkTS';
import { loadAppSettings, loadAppSettingsOrDefault, loadAccounts, writeAccounts,
  writeAppSettings, tryReadAccounts, accountsFileExists } from './AppSettings';
import { MicrosoftResult, MsAuthError, MsAuthErrorCode, refreshMicrosoft, validateMcToken } from './MicrosoftAuth';
import { SettingsTools } from './SettingsTools';
import { LOG_DOMAIN } from '../constants/Constants';

const LOG_TAG = 'AccountsTools';

/** 账户类型。 */
export const ACCOUNT_TYPE_OFFLINE: string = 'offline';
export const ACCOUNT_TYPE_MICROSOFT: string = 'microsoft';

/**
 * 账户条目（**含微软 token，持久化于应用沙箱文件**）。
 *
 * 决策（2026-09-11，用户）：metadata 与 token（微软 access/refresh、notAfter、XSTS uhs）都持久化；
 * 应用私有区（`/data/storage/el2`）其他应用读不到，但**不加密**（随备份可外泄），接受此权衡以简化实现。
 * 2026-09-15 起从 Preferences 改为文件 `<filesDir>/meow-settings/accounts.json`（用户决定）；
 * 2026-09-15 二轮决策连 Preferences 及迁移代码一并删除（无历史迁移，旧值弃用）。
 * 日后若要更安全可换 **Asset Store**（`@ohos.security.asset`，`SECRET` ≤1024B，换签名证书会让旧资产读不到）。
 * 见 `notes/20-design/launch/账户系统-设计与进度.md` §4.2 与
 * `notes/20-design/launch/实例设置存储-方案.md` §3.3。
 */
export interface Account {
  /** 稳定内部 id（形如 'account:<毫秒时间戳>-<4位hex随机后缀>'，见 `newAccountId`）。 */
  id: string;
  /** offline | microsoft。 */
  type: string;
  /** 玩家名 / profile 名（也是账户文件名）。 */
  name: string;
  /** profileId（带横线 UUID）。离线按名派生；微软为真实 UUID。 */
  uuid: string;
  // ---- 仅 microsoft（token 按用户决策存应用沙箱 accounts.json）----
  accessToken?: string;
  refreshToken?: string;
  /** MC access token 到期时间（epoch ms）。 */
  notAfter?: number;
  /** XSTS user hash（启动 --xuid 用）。 */
  xuid?: string;
}

/**
 * 微软账户续期/校验结果。
 * `account` 是按当前磁盘内容解析出的最新账户（调用方不要再用旧对象里的 token 字段）；
 * `refreshed` 表示本次确实走了 refresh 链并写回了 accounts.json —— UI 侧只在该值为 true 时
 * 需要额外同步（主进程启动前预检除外：那里以磁盘为准无条件 reload 一次）。
 */
export interface MicrosoftFreshResult {
  account: Account;
  refreshed: boolean;
}

/**
 * 按账户 id 串行化微软续期。
 * 续期会轮换 refresh_token；手动刷新与启动预检、两个 UI 入口都可能并发调用 ensureMicrosoftFresh。
 * 后到者必须等前者完成、再按磁盘最新 token 重新判断，不能拿同一份旧 refresh_token 同时换。
 * 注意：这是**进程内**串行化（:game 的兜底续期在主进程预检之后，正常流程不会与主进程并发）。
 */
const microsoftRefreshTails: Map<string, Promise<void>> = new Map<string, Promise<void>>();

function enqueueMicrosoftRefresh(accountId: string,
  task: () => Promise<MicrosoftFreshResult>): Promise<MicrosoftFreshResult> {
  const previous = microsoftRefreshTails.get(accountId) ?? Promise.resolve();
  const result = previous.then(
    (): Promise<MicrosoftFreshResult> => task(),
    (): Promise<MicrosoftFreshResult> => task()
  );
  const tail = result.then((): void => {}, (): void => {});
  microsoftRefreshTails.set(accountId, tail);
  tail.then(() => {
    if (microsoftRefreshTails.get(accountId) === tail) {
      microsoftRefreshTails.delete(accountId);
    }
  });
  return result;
}

/** 把无横线 32-hex UUID 规范为带横线形式；已是带横线则原样返回。 */
export function dashedUuid(id: string): string {
  const h = id.split('-').join('');
  if (h.length !== 32) {
    return id;
  }
  return `${h.substring(0, 8)}-${h.substring(8, 12)}-${h.substring(12, 16)}-` +
    `${h.substring(16, 20)}-${h.substring(20)}`;
}

/**
 * 玩家名合法性：可打印 ASCII 的 `[A-Za-z0-9_]`、长度 1–16。
 * 对齐现代 MC 服务端 `StringUtil.isValidPlayerName`（>32 && <127、≤16）与 HMCL 的离线校验。
 */
export function isValidPlayerName(name: string): boolean {
  if (name.length === 0 || name.length > 16) {
    return false;
  }
  for (let i = 0; i < name.length; i++) {
    const c = name.charCodeAt(i);
    const ok = (c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c === 95;
    if (!ok) {
      return false;
    }
  }
  return true;
}

/**
 * 规范的离线玩家 UUID（Java type-3）：md5("OfflinePlayer:" + name)，再置版本位=3 / RFC4122 变体位。
 * 与原版客户端**完全一致**（如 `Player → a01e3843-e521-3998-958a-f459800e4d11`）。
 */
export function offlineUuid(name: string): string {
  try {
    const md = cryptoFramework.createMd('MD5');
    const msg = new util.TextEncoder().encodeInto(`OfflinePlayer:${name}`);
    md.updateSync({ data: msg });
    const b = new Uint8Array(md.digestSync().data);
    b[6] = (b[6] & 0x0f) | 0x30; // version 3
    b[8] = (b[8] & 0x3f) | 0x80; // variant RFC 4122
    let hex = '';
    for (let i = 0; i < b.length; i++) {
      const h = b[i].toString(16);
      hex += h.length === 1 ? `0${h}` : h;
    }
    return `${hex.substring(0, 8)}-${hex.substring(8, 12)}-${hex.substring(12, 16)}-` +
      `${hex.substring(16, 20)}-${hex.substring(20)}`;
  } catch {
    // 计算失败 → 返回空串（调用方按空值处理）。
    return '';
  }
}

/** 把 epoch ms 格式化为本地时间「MM-DD HH:mm」（用于展示登录凭证有效期）。 */
export function formatExpiry(notAfter: number): string {
  const d = new Date(notAfter);
  const p = (n: number): string => (n < 10 ? `0${n}` : `${n}`);
  return `${p(d.getMonth() + 1)}-${p(d.getDate())} ${p(d.getHours())}:${p(d.getMinutes())}`;
}

/** 生成账户内部 id：`account:<毫秒时间戳>-<4 位 hex 随机后缀>`；后缀防同毫秒创建的两个账户撞 id 被去重覆盖。 */
function newAccountId(): string {
  const suffix = Math.floor(Math.random() * 0x10000).toString(16).padStart(4, '0');
  return `account:${Date.now()}-${suffix}`;
}

/**
 * 账户管理数据层（纯逻辑，不碰 UI）。
 * - 账户列表持久化在应用沙箱 `<filesDir>/meow-settings/accounts.json`；选中项指针
 *   `selectedAccount` 与目录共用 `app-settings.json`（见 `AppSettings.ets`）；Preferences 已彻底移除。
 * - 账户 UUID 在**创建时**即为规范值（离线按名派生 / 微软取真实 UUID），启动参数直取本对象
 *   （`GameLauncher` → `buildLaunchArgv` 的 `authUuid`）。2026-10-01 起不再写"启动用账户档案"。
 */
export class AccountsTools {
  /** 宿主上下文（解析应用沙箱路径，读全局设置里的 ms client_id）。 */
  private context: common.Context;

  constructor(context: common.Context) {
    this.context = context;
  }

  /** 账户列表；无记录/解析失败返回空数组。 */
  list(): Account[] {
    const arr = loadAccounts<Account>(this.context);
    if (arr === null) {
      return [];
    }
    return arr.filter((a: Account) =>
      typeof a.id === 'string' && typeof a.name === 'string' && typeof a.type === 'string');
  }

  /** 写盘并返回是否成功；所有调用方都必须检查并以 `ACCOUNTS_WRITE_FAILED` 中止，不得假成功。 */
  private save(list: Account[]): boolean {
    if (accountsFileExists(this.context) && tryReadAccounts<Account>(this.context) === null) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'accounts.json unreadable; accounts not written');
      return false;
    }
    if (!writeAccounts<Account>(this.context, list)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write accounts failed');
      return false;
    }
    return true;
  }

  /** 按 id 去重后落库，返回该账户；写入失败抛存储错误。 */
  add(account: Account): Account {
    const list = this.list().filter((a: Account) => a.id !== account.id);
    list.push(account);
    if (!this.save(list)) {
      throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
    }
    return account;
  }

  /** 创建离线账户（**创建即计算规范 UUID**）并落库；首个账户自动选中。 */
  createOffline(name: string): Account {
    const account: Account = {
      id: newAccountId(),
      type: ACCOUNT_TYPE_OFFLINE,
      name: name,
      uuid: offlineUuid(name),
    };
    this.add(account);
    if (this.selectedId().length === 0) {
      this.setSelectedId(account.id);
    }
    return account;
  }

  /** 为历史遗留（uuid 为空）的离线账户补算 UUID；有变更返回 true。 */
  backfillOfflineUuids(): boolean {
    const list = this.list();
    let changed = false;
    for (const a of list) {
      if (a.type === ACCOUNT_TYPE_OFFLINE && a.uuid.length === 0) {
        a.uuid = offlineUuid(a.name);
        changed = true;
      }
    }
    if (changed && !this.save(list)) {
      throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
    }
    return changed;
  }

  /** 由微软登录结果创建 microsoft 账户并落库；首个账户自动选中。 */
  createMicrosoft(r: MicrosoftResult): Account {
    const account: Account = {
      id: newAccountId(),
      type: ACCOUNT_TYPE_MICROSOFT,
      name: r.name,
      uuid: dashedUuid(r.uuid),
      accessToken: r.accessToken,
      refreshToken: r.refreshToken,
      notAfter: r.notAfter,
      xuid: r.xuid,
    };
    this.add(account);
    if (this.selectedId().length === 0) {
      this.setSelectedId(account.id);
    }
    return account;
  }

  /**
   * 用新的微软登录/刷新结果更新账户（就地改 + 落库）。
   * 写入失败抛存储错误，绝不返回“假成功”；刷新/重登返回的 profile id 与既有账户不一致时拒绝
   * 改写（对齐 HMCL 的 “Selected profile changed” 防护）。
   * `expectedRefreshToken` / `expectedAccessToken` 非空时还要求磁盘上的 token 未被其它操作改过
   * （防止续期在途期间用户退登/重登/另一进程刷新后又被这次续期写回旧结果）。
   */
  updateMicrosoft(id: string, r: MicrosoftResult, expectedRefreshToken?: string,
    expectedAccessToken?: string): Account {
    const list = this.list();
    for (const a of list) {
      if (a.id === id) {
        if (expectedRefreshToken !== undefined && a.refreshToken !== expectedRefreshToken) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNT_CHANGED);
        }
        if (expectedAccessToken !== undefined && (a.accessToken ?? '') !== expectedAccessToken) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNT_CHANGED);
        }
        const nextUuid = dashedUuid(r.uuid);
        if (a.uuid.length > 0 && nextUuid.toLowerCase() !== a.uuid.toLowerCase()) {
          throw new MsAuthError(MsAuthErrorCode.PROFILE_CHANGED, 0, 'profile id changed');
        }
        a.name = r.name;
        a.uuid = nextUuid;
        a.accessToken = r.accessToken;
        a.refreshToken = r.refreshToken;
        a.notAfter = r.notAfter;
        a.xuid = r.xuid;
        if (!this.save(list)) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
        }
        return a;
      }
    }
    throw new MsAuthError(MsAuthErrorCode.ACCOUNT_NOT_FOUND);
  }

  /**
   * 先落盘轮换后的 refresh_token（完整 XBL/XSTS/MC 链开始前调用）。
   * 后续链若失败，新 refresh_token 仍已被保存，下一次续期可用它重试，而不是拿已失效的旧值。
   * 写入前要求磁盘上的 refresh_token 仍等于本次续期使用的旧值：若期间被退登/重登/另一进程刷新，
   * 丢弃本次结果（避免把已退出/已更换的账户重新写回）。access_token 也一并做期望值校验，
   * 防止“refresh_token 未轮换但 access_token 已被其它续期更新”的并发覆盖。
   */
  private persistRefreshToken(id: string, expectedRefreshToken: string,
    expectedAccessToken: string, refreshToken: string): void {
    const list = this.list();
    for (const a of list) {
      if (a.id === id) {
        if (a.refreshToken !== expectedRefreshToken ||
          (a.accessToken ?? '') !== expectedAccessToken) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNT_CHANGED);
        }
        if (a.refreshToken === refreshToken) {
          return;
        }
        a.refreshToken = refreshToken;
        if (!this.save(list)) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
        }
        return;
      }
    }
    throw new MsAuthError(MsAuthErrorCode.ACCOUNT_NOT_FOUND);
  }

  /**
   * 微软账户 token 续期/校验（对齐 HMCL）：
   * - `force=true` 无条件刷新；否则 token 未过期（留 60s 余量）直接返回。
   * - `validate=true` 时未过期也调一次 `/minecraft/profile` 抓"提前吊销"（网络异常则信任本地 token）。
   * - 过期/吊销 → 用 refresh_token 走完整链换新 MC token（refresh_token 会轮换并落库）。
   * - refresh_token 失效 → 抛 `MsAuthError(CREDENTIAL_EXPIRED)`（调用方提示重新登录）。
   *
   * 入参 `account` 只用来定位账户；**token 字段以当前磁盘快照为准**。账户图标里的
   * `account` 可能是旧 UI 快照（例如 launch 静默续期已轮换 refreshToken 后尚未 reload），
   * 继续拿旧对象里的 refreshToken 续期会被服务端判 invalid_grant。
   *
   * 同一账户的续期在进程内串行化（见 `enqueueMicrosoftRefresh`）；轮换后的 refresh_token
   * 在完整链开始前先经 `persistRefreshToken` 落盘，链后段失败也不会丢新令牌。
   */
  async ensureMicrosoftFresh(account: Account, force: boolean = false,
    validate: boolean = false): Promise<MicrosoftFreshResult> {
    if (account.type !== ACCOUNT_TYPE_MICROSOFT) {
      return { account: account, refreshed: false };
    }
    return await enqueueMicrosoftRefresh(account.id,
      (): Promise<MicrosoftFreshResult> => this.refreshMicrosoftIfNeeded(account, force, validate));
  }

  /** `ensureMicrosoftFresh` 的串行化执行体：每次都在上一轮写盘完成后重新读盘判断。 */
  private async refreshMicrosoftIfNeeded(account: Account, force: boolean,
    validate: boolean): Promise<MicrosoftFreshResult> {
    let current = account;
    for (const a of this.list()) {
      if (a.id === account.id) {
        current = a;
        break;
      }
    }
    if (current.type !== ACCOUNT_TYPE_MICROSOFT) {
      return { account: current, refreshed: false };
    }
    const notAfter = current.notAfter ?? 0;
    const token = current.accessToken ?? '';
    // profile 名为空说明上次登录/刷新链没拿到完整档案；即使 access token 未过期也重跑续期补全。
    const fresh = token.length > 0 && current.name.length > 0 && Date.now() < notAfter - 60000;
    if (!force && fresh) {
      if (!validate) {
        return { account: current, refreshed: false };
      }
      try {
        if (await validateMcToken(token)) {
          return { account: current, refreshed: false };
        }
        hilog.info(LOG_DOMAIN, LOG_TAG,
          'freshness: token rejected by server, renewing (account=%{public}s)', current.id);
      } catch (e) {
        // 校验本身失败（网络/超时）≠ token 失效：不能因此强制用户重登，按原样放行。
        hilog.warn(LOG_DOMAIN, LOG_TAG,
          'freshness: validate threw, keeping token (account=%{public}s): %{public}s',
          current.id, (e as Error).message);
        return { account: current, refreshed: false };
      }
    }
    const rt = current.refreshToken ?? '';
    if (rt.length === 0) {
      hilog.error(LOG_DOMAIN, LOG_TAG,
        'freshness: no refresh token, user must sign in again (account=%{public}s)', account.id);
      throw new MsAuthError(MsAuthErrorCode.NO_REFRESH_TOKEN);
    }
    hilog.info(LOG_DOMAIN, LOG_TAG, 'freshness: renewing now (account=%{public}s force=%{public}s)',
      current.id, force ? 'yes' : 'no');
    const at = current.accessToken ?? '';
    const r = await refreshMicrosoft(rt, this.readMsClientId(),
      (newRefreshToken: string) => {
        this.persistRefreshToken(current.id, rt, at, newRefreshToken);
      });
    const updated = this.updateMicrosoft(current.id, r, r.refreshToken, at);
    return { account: updated, refreshed: true };
  }

  /** 读用户自填的 Microsoft client_id（应用级全局设置；空 = 未配置）。 */
  private readMsClientId(): string {
    return new SettingsTools(this.context).msClientId();
  }

  /** 退出登录：清除该微软账户的 token（保留账户条目，可重新登录）；写入失败抛存储错误。 */
  logoutMicrosoft(id: string): void {
    const list = this.list();
    for (const a of list) {
      if (a.id === id) {
        a.accessToken = '';
        a.refreshToken = '';
        a.notAfter = 0;
        a.xuid = '';
        if (!this.save(list)) {
          throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
        }
        return;
      }
    }
  }

  /** 删除账户；若删的是当前选中项，回退到剩余首个（或空）；写入失败抛存储错误。 */
  remove(id: string): void {
    const list = this.list().filter((a: Account) => a.id !== id);
    if (!this.save(list)) {
      throw new MsAuthError(MsAuthErrorCode.ACCOUNTS_WRITE_FAILED);
    }
    if (this.selectedId() === id) {
      this.setSelectedId(list.length > 0 ? list[0].id : '');
    }
  }

  selectedId(): string {
    const s = loadAppSettings(this.context);
    return s === null ? '' : s.selectedAccount;
  }

  setSelectedId(id: string): void {
    const s = loadAppSettingsOrDefault(this.context);
    if (s === null) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'settings unreadable; selected account not written');
      return;
    }
    s.selectedAccount = id;
    if (!writeAppSettings(this.context, s)) {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'write selected account failed');
    }
  }

  /** 当前选中账户；无/失效返回 null。 */
  selected(): Account | null {
    const id = this.selectedId();
    for (const a of this.list()) {
      if (a.id === id) {
        return a;
      }
    }
    return null;
  }
}
