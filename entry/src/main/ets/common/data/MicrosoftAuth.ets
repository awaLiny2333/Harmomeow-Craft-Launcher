import { http } from '@kit.NetworkKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { LOG_DOMAIN } from '../constants/Constants';

const LOG_TAG = 'MicrosoftAuth';
// 日志脱敏/摘要上限（集中常量，避免散落 magic number）。
const LOG_TOKEN_PREFIX_LEN: number = 4;
const LOG_CLIENT_ID_PREFIX_LEN: number = 8;
const LOG_FIELD_MAX_LEN: number = 64;
const LOG_MAX_ERROR_CODES: number = 8;
const LOG_MAX_AADSTS_CODES: number = 4;

/**
 * ⚠️ 日志铁律：**绝不打印 token / device_code / refresh_token 本身**。
 * 只打"有没有、前 4 位"这种可用于区分但不可复用的信息（与 GameLauncher.maskCredentials 同口径，
 * 不记录长度）。
 * 账户凭据一旦进 hilog 就等于泄露（hilog 落盘、可被其它调试工具读）。
 */
function maskToken(t: string | undefined | null): string {
  if (t === undefined || t === null || t.length === 0) {
    return '(none)';
  }
  if (t.length <= LOG_TOKEN_PREFIX_LEN) {
    return '***';
  }
  return `${t.substring(0, LOG_TOKEN_PREFIX_LEN)}(masked)`;
}

/**
 * Minecraft 正版（Microsoft / Xbox Live）在线登录协议（纯逻辑，不碰 UI）。
 *
 * 四级链：MSA OAuth2(Device Code) → Xbox Live(XBL) → XSTS → Minecraft Services(login_with_xbox)
 * → entitlements/mcstore + minecraft/profile。见 notes/20-design/launch/账户系统-方案.md。
 *
 * client_id：先复用公开的 MC 客户端 id 跑通；正式发布建议自注册 Azure 公有客户端替换。
 * token 由调用方按用户决策存应用沙箱文件（`filesDir/meow-settings/accounts.json`；本文件不发请求之外的持久化）。
 */

/**
 * Microsoft client_id **不预置**：由用户在「高级选项」自填（存应用级全局设置，见 `GlobalSettings` / `SettingsTools.msClientId`）。
 * 用户需自注册 Azure 公有客户端：Supported account types = Personal Microsoft accounts only；
 * Allow public client flows = Yes。本文件所有登录/续期函数都必须收到非空 `clientId`。
 */

const TENANT: string = 'consumers';
const SCOPE: string = 'XboxLive.signin offline_access';
const DEVICE_CODE_URL: string = `https://login.microsoftonline.com/${TENANT}/oauth2/v2.0/devicecode`;
const TOKEN_URL: string = `https://login.microsoftonline.com/${TENANT}/oauth2/v2.0/token`;
const XBL_URL: string = 'https://user.auth.xboxlive.com/user/authenticate';
const XSTS_URL: string = 'https://xsts.auth.xboxlive.com/xsts/authorize';
const MC_LOGIN_URL: string = 'https://api.minecraftservices.com/authentication/login_with_xbox';
const MC_ENTITLEMENTS_URL: string = 'https://api.minecraftservices.com/entitlements/mcstore';
const MC_PROFILE_URL: string = 'https://api.minecraftservices.com/minecraft/profile';

/** device code 申请结果（供 UI 展示 user_code / verification_uri）。 */
export interface DeviceCode {
  deviceCode: string;
  userCode: string;
  verificationUri: string;
  intervalSec: number;
  expiresInSec: number;
}

/** 微软登录最终产物（写入账户）。 */
export interface MicrosoftResult {
  /** profile 名（Minecraft 用户名）。 */
  name: string;
  /** 无横线 UUID（来自 /minecraft/profile 的 id）。 */
  uuid: string;
  /** MC access token（启动用）。 */
  accessToken: string;
  /** MSA refresh token（续期用）。 */
  refreshToken: string;
  /** XSTS 的 user hash（启动 --xuid 用）。 */
  xuid: string;
  /** MC access token 到期时间（epoch ms）。 */
  notAfter: number;
}

/**
 * 登录错误码：逻辑层只给「码」，UI 层映射到 string 资源（逻辑层不硬编码文案，见 工程与规范 §二.7）。
 * refresh_token 失效对应 CREDENTIAL_EXPIRED（对齐 HMCL 的 CredentialExpiredException）。
 */
export enum MsAuthErrorCode {
  UNKNOWN = 0,
  CLIENT_ID_MISSING,
  NETWORK,
  DEVICE_CODE_EXPIRED,
  DECLINED,
  TIMEOUT,
  CREDENTIAL_EXPIRED,
  NO_REFRESH_TOKEN,
  NO_ENTITLEMENT,
  PROFILE_BAD,
  MSA_MISSING,
  XBL_HTTP,
  MC_LOGIN_HTTP,
  MC_PROFILE_HTTP,
  XSTS_BANNED,
  XSTS_NO_XBOX,
  XSTS_REGION,
  XSTS_ADULT,
  XSTS_FAMILY,
  XSTS_BAD_RESPONSE,
  XSTS_GENERIC,
  OAUTH_GENERIC,
  OAUTH_HTTP,
  ACCOUNTS_WRITE_FAILED,
  ACCOUNT_NOT_FOUND,
  PROFILE_CHANGED,
  ACCOUNT_CHANGED,
}

/** 登录错误：携带错误码（+ 可选 HTTP 状态 / 原始细节），供 UI 层选文案、日志留证。 */
export class MsAuthError extends Error {
  readonly code: MsAuthErrorCode;
  readonly status: number;
  readonly detail: string;

  constructor(code: MsAuthErrorCode, status: number = 0, detail: string = '') {
    super(`MsAuthError(${code})`);
    this.name = 'MsAuthError';
    this.code = code;
    this.status = status;
    this.detail = detail;
  }
}

/** 把任意 catch 到的错误归一为 MsAuthError（非本类型 → UNKNOWN）。 */
export function asMsAuthError(e: Error): MsAuthError {
  if (e instanceof MsAuthError) {
    return e;
  }
  return new MsAuthError(MsAuthErrorCode.UNKNOWN, 0, e.message);
}

interface HttpResp {
  code: number;
  text: string;
}

// ---- 响应 JSON 形状（MS/JSON）----
interface DeviceCodeResp {
  device_code?: string;
  user_code?: string;
  verification_uri?: string;
  expires_in?: number;
  interval?: number;
  error?: string;
  error_description?: string;
}

interface TokenResp {
  access_token?: string;
  refresh_token?: string;
  error?: string;
  error_description?: string;
}

interface Xui {
  uhs?: string;
}

interface XblResp {
  Token?: string;
  DisplayClaims?: XblClaims;
  Identity?: string;
}

interface XblClaims {
  xui?: Xui[];
}

interface McLoginResp {
  access_token?: string;
  expires_in?: number;
  error?: string;
  errorMessage?: string;
}

interface McProfileResp {
  id?: string;
  name?: string;
}

interface XerrResp {
  XErr?: number;
}

// ---- 请求体形状（避免 ArkTS 未类型化对象字面量）----
interface XblAuthProps {
  AuthMethod: string;
  SiteName: string;
  RpsTicket: string;
}

interface XblAuthRequest {
  Properties: XblAuthProps;
  RelyingParty: string;
  TokenType: string;
}

interface XstsProps {
  SandboxId: string;
  UserTokens: string[];
}

interface XstsRequest {
  Properties: XstsProps;
  RelyingParty: string;
  TokenType: string;
}

interface McLoginRequest {
  identityToken: string;
}

// ---- HTTP helpers ----

function delay(ms: number): Promise<void> {
  return new Promise<void>((resolve: () => void) => {
    setTimeout(resolve, ms);
  });
}

function formBody(pairs: string[][]): string {
  const parts: string[] = [];
  for (const p of pairs) {
    parts.push(`${encodeURIComponent(p[0])}=${encodeURIComponent(p[1])}`);
  }
  return parts.join('&');
}

/** 日志用端点短名：只保留 scheme + host + path，丢掉 query 与 fragment（其中可能有 code/token）。 */
function endpointOf(url: string): string {
  let end = url.length;
  const q = url.indexOf('?');
  if (q >= 0 && q < end) {
    end = q;
  }
  const h = url.indexOf('#');
  if (h >= 0 && h < end) {
    end = h;
  }
  return end === url.length ? url : url.substring(0, end);
}

/** 错误响应体里可安全进日志的字段（上游 error_description 等自由文本不整体输出）。 */
interface ErrorBody {
  error?: string;
  error_codes?: number[];
  error_description?: string;
  trace_id?: string;
  correlation_id?: string;
  XErr?: number;
}

/** 解析错误响应 JSON；非 JSON / 非对象返回 null。 */
function parseErrorBody(text: string): ErrorBody | null {
  let raw: ErrorBody;
  try {
    raw = JSON.parse(text) as ErrorBody;
  } catch {
    return null;
  }
  if (typeof raw !== 'object' || raw === null || Array.isArray(raw)) {
    return null;
  }
  return raw;
}

/** 清洗上游自由文本：折叠空白并截断，避免超长/多行。 */
function safeFieldValue(v: string, max: number): string {
  const oneLine = v.replace(/\s+/g, ' ');
  return oneLine.length > max ? `${oneLine.substring(0, max)}…` : oneLine;
}

/** 从 error_description 提取 AADSTS 错误码（去重，最多 max 个）。 */
function extractAadstsCodes(desc: string, max: number): string[] {
  const out: string[] = [];
  const matches: RegExpMatchArray | null = desc.match(/AADSTS\d+/g);
  if (matches === null) {
    return out;
  }
  for (const code of matches) {
    if (out.indexOf(code) < 0) {
      out.push(code);
    }
    if (out.length >= max) {
      break;
    }
  }
  return out;
}

/**
 * 把 HTTP>=400 响应体压成安全摘要：只留结构化错误标识与追踪 id，
 * 不输出 error_description 原文（可能含账号 PII）。非 JSON 只记类型与长度。
 */
function safeErrorSummary(text: string): string {
  if (text.length === 0) {
    return '(empty)';
  }
  const body = parseErrorBody(text);
  if (body === null) {
    const kind = text.startsWith('<') ? 'html' : 'text';
    return `non-JSON ${kind} body (chars=${text.length})`;
  }
  const parts: string[] = [];
  if (typeof body.error === 'string' && body.error.length > 0) {
    parts.push(`error=${safeFieldValue(body.error, LOG_FIELD_MAX_LEN)}`);
  }
  if (Array.isArray(body.error_codes)) {
    const codes: string[] = [];
    for (const n of body.error_codes) {
      if (typeof n === 'number') {
        codes.push(`${n}`);
      }
      if (codes.length >= LOG_MAX_ERROR_CODES) {
        break;
      }
    }
    if (codes.length > 0) {
      parts.push(`codes=${codes.join(',')}`);
    }
  }
  if (typeof body.trace_id === 'string' && body.trace_id.length > 0) {
    parts.push(`trace=${safeFieldValue(body.trace_id, LOG_FIELD_MAX_LEN)}`);
  }
  if (typeof body.correlation_id === 'string' && body.correlation_id.length > 0) {
    parts.push(`corr=${safeFieldValue(body.correlation_id, LOG_FIELD_MAX_LEN)}`);
  }
  if (typeof body.XErr === 'number' && body.XErr !== 0) {
    parts.push(`xerr=${body.XErr}`);
  }
  if (typeof body.error_description === 'string' && body.error_description.length > 0) {
    const aadsts = extractAadstsCodes(body.error_description, LOG_MAX_AADSTS_CODES);
    if (aadsts.length > 0) {
      parts.push(`aadsts=${aadsts.join(',')}`);
    }
  }
  return parts.length > 0 ? parts.join(' ') : `json body (chars=${text.length}, no error fields)`;
}

/** 设备码轮询的正常等待态（HTTP 400 属预期，不按 error 记录响应体）。 */
function isExpectedDeviceFlowWait(text: string): boolean {
  const body = parseErrorBody(text);
  if (body === null) {
    return false;
  }
  return body.error === 'authorization_pending' || body.error === 'slow_down';
}

async function httpSend(url: string, method: http.RequestMethod, header: Record<string, string>,
  body: string): Promise<HttpResp> {
  const req = http.createHttp();
  try {
    const opts: http.HttpRequestOptions = {
      method: method,
      header: header,
      expectDataType: http.HttpDataType.STRING,
      connectTimeout: 20000,
      readTimeout: 30000,
    };
    if (body.length > 0) {
      opts.extraData = body;
    }
    const t0 = Date.now();
    const resp = await req.request(url, opts);
    const text = resp.result === undefined ? '' : resp.result as string;
    hilog.info(LOG_DOMAIN, LOG_TAG, '%{public}s %{public}s -> %{public}d (%{public}dms, %{public}dB)',
      method === http.RequestMethod.POST ? 'POST' : 'GET', endpointOf(url),
      resp.responseCode, Date.now() - t0, text.length);
    if (resp.responseCode >= 400 && !isExpectedDeviceFlowWait(text)) {
      hilog.warn(LOG_DOMAIN, LOG_TAG, '%{public}s %{public}s http=%{public}d error: %{public}s',
        method === http.RequestMethod.POST ? 'POST' : 'GET', endpointOf(url), resp.responseCode,
        safeErrorSummary(text));
    }
    return { code: resp.responseCode, text: text };
  } catch (e) {
    hilog.error(LOG_DOMAIN, LOG_TAG, '%{public}s %{public}s failed: %{public}s',
      method === http.RequestMethod.POST ? 'POST' : 'GET', endpointOf(url), (e as Error).message);
    throw new MsAuthError(MsAuthErrorCode.NETWORK, 0, (e as Error).message);
  } finally {
    req.destroy();
  }
}

function jsonHeader(bearer: string): Record<string, string> {
  const h: Record<string, string> = { 'Accept': 'application/json', 'x-xbl-contract-version': '1' };
  if (bearer.length > 0) {
    h['Authorization'] = `Bearer ${bearer}`;
  }
  return h;
}

async function postForm(url: string, pairs: string[][]): Promise<HttpResp> {
  const h: Record<string, string> = {
    'Content-Type': 'application/x-www-form-urlencoded',
    'Accept': 'application/json',
  };
  return await httpSend(url, http.RequestMethod.POST, h, formBody(pairs));
}

async function postJson(url: string, json: string, bearer: string): Promise<HttpResp> {
  const h = jsonHeader(bearer);
  h['Content-Type'] = 'application/json';
  return await httpSend(url, http.RequestMethod.POST, h, json);
}

async function getJson(url: string, bearer: string): Promise<HttpResp> {
  return await httpSend(url, http.RequestMethod.GET, jsonHeader(bearer), '');
}

/** client_id 守卫：未配置（空）时给出可读错误。 */
function requireClientId(clientId: string): void {
  if (clientId.length === 0) {
    hilog.error(LOG_DOMAIN, LOG_TAG,
      'client_id missing: user has not configured a Microsoft Azure client id yet');
    throw new MsAuthError(MsAuthErrorCode.CLIENT_ID_MISSING);
  }
}

// ---- 协议步骤 ----

/** 步骤 1：申请设备码（用户在浏览器输入 user_code）。 */
export async function requestDeviceCode(clientId: string): Promise<DeviceCode> {
  requireClientId(clientId);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'device code: requesting (client_id=%{public}s)',
    clientId.substring(0, LOG_CLIENT_ID_PREFIX_LEN) + '…');
  const r = await postForm(DEVICE_CODE_URL, [['client_id', clientId], ['scope', SCOPE]]);
  const body = JSON.parse(r.text) as DeviceCodeResp;
  if (r.code !== 200 || body.device_code === undefined || body.user_code === undefined) {
    const mapped = describeMsError(r.code, body.error, body.error_description);
    hilog.error(LOG_DOMAIN, LOG_TAG, 'device code: failed -> %{public}s (http=%{public}d)',
      MsAuthErrorCode[mapped.code], r.code);
    throw mapped;
  }
  const res: DeviceCode = {
    deviceCode: body.device_code,
    userCode: body.user_code,
    verificationUri: body.verification_uri ?? 'https://microsoft.com/link',
    intervalSec: body.interval ?? 5,
    expiresInSec: body.expires_in ?? 900,
  };
  hilog.info(LOG_DOMAIN, LOG_TAG,
    'device code: got user_code=%{public}s uri=%{public}s interval=%{public}ds expires=%{public}ds',
    res.userCode, res.verificationUri, res.intervalSec, res.expiresInSec);
  return res;
}

/**
 * 步骤 2：轮询换取 MSA token。
 * 处理 authorization_pending / slow_down（加大间隔）/ expired_token / 其它错误。
 */
export async function pollMsaToken(device: DeviceCode, clientId: string): Promise<TokenResp> {
  let intervalMs = device.intervalSec * 1000;
  const deadline = Date.now() + device.expiresInSec * 1000;
  hilog.info(LOG_DOMAIN, LOG_TAG, 'token poll: started (interval=%{public}dms)', intervalMs);
  while (Date.now() < deadline) {
    await delay(intervalMs);
    const r = await postForm(TOKEN_URL, [
      ['grant_type', 'urn:ietf:params:oauth:grant-type:device_code'],
      ['client_id', clientId],
      ['device_code', device.deviceCode],
    ]);
    if (r.code === 200) {
      const body = JSON.parse(r.text) as TokenResp;
      if (body.access_token !== undefined) {
        hilog.info(LOG_DOMAIN, LOG_TAG, 'token poll: authorized (access=%{public}s)',
          maskToken(body.access_token));
        return body;
      }
    }
    const err = JSON.parse(r.text) as TokenResp;
    switch (err.error) {
      case 'authorization_pending':
        continue;
      case 'slow_down':
        intervalMs += 5000;
        hilog.info(LOG_DOMAIN, LOG_TAG, 'token poll: slow_down -> interval=%{public}dms', intervalMs);
        continue;
      case 'expired_token':
        hilog.error(LOG_DOMAIN, LOG_TAG, 'token poll: device code expired');
        throw new MsAuthError(MsAuthErrorCode.DEVICE_CODE_EXPIRED);
      case 'authorization_declined':
        hilog.error(LOG_DOMAIN, LOG_TAG, 'token poll: user declined authorization');
        throw new MsAuthError(MsAuthErrorCode.DECLINED);
      default:
        throw describeMsError(r.code, err.error, err.error_description);
    }
  }
  throw new MsAuthError(MsAuthErrorCode.TIMEOUT);
}

/** 用 refresh_token 续期 MSA token（refresh_token 会轮换，调用方须保存新值）。 */
export async function refreshMsaToken(refreshToken: string, clientId: string): Promise<TokenResp> {
  requireClientId(clientId);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'refresh: started (refresh=%{public}s)', maskToken(refreshToken));
  const r = await postForm(TOKEN_URL, [
    ['grant_type', 'refresh_token'],
    ['client_id', clientId],
    ['refresh_token', refreshToken],
    ['scope', SCOPE],
  ]);
  const body = JSON.parse(r.text) as TokenResp;
  if (r.code !== 200 || body.access_token === undefined) {
    if (body.error === 'invalid_grant') {
      hilog.error(LOG_DOMAIN, LOG_TAG, 'refresh: invalid_grant (refresh token rejected)');
      throw new MsAuthError(MsAuthErrorCode.CREDENTIAL_EXPIRED);
    }
    throw describeMsError(r.code, body.error, body.error_description);
  }
  return body;
}

/** 步骤 3：Xbox Live 用户认证 → {token, uhs}。 */
export async function authenticateXbl(msaAccessToken: string): Promise<XblStep> {
  hilog.info(LOG_DOMAIN, LOG_TAG, 'xbl: authenticating (msa=%{public}s)', maskToken(msaAccessToken));
  const req: XblAuthRequest = {
    Properties: {
      AuthMethod: 'RPS',
      SiteName: 'user.auth.xboxlive.com',
      RpsTicket: `d=${msaAccessToken}`,
    },
    RelyingParty: 'http://auth.xboxlive.com',
    TokenType: 'JWT',
  };
  const json = JSON.stringify(req);
  const r = await postJson(XBL_URL, json, '');
  const body = JSON.parse(r.text) as XblResp;
  const uhs = xuiOf(body);
  if (r.code !== 200 || body.Token === undefined || uhs.length === 0) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'xbl: failed code=%{public}d token=%{public}s uhs=%{public}s',
      r.code, body.Token === undefined ? 'missing' : 'ok', uhs.length === 0 ? 'missing' : 'ok');
    throw new MsAuthError(MsAuthErrorCode.XBL_HTTP, r.code);
  }
  hilog.info(LOG_DOMAIN, LOG_TAG, 'xbl: ok (uhs=%{public}s token=%{public}s)', uhs,
    maskToken(body.Token));
  return { token: body.Token, uhs: uhs };
}

/** 步骤 4：XSTS 授权 → {token, uhs}；含常见 XErr 错误码。 */
export async function authorizeXsts(xblToken: string): Promise<XblStep> {
  hilog.info(LOG_DOMAIN, LOG_TAG, 'xsts: authorizing (xbl=%{public}s)', maskToken(xblToken));
  const req: XstsRequest = {
    Properties: { SandboxId: 'RETAIL', UserTokens: [xblToken] },
    RelyingParty: 'rp://api.minecraftservices.com/',
    TokenType: 'JWT',
  };
  const json = JSON.stringify(req);
  const r = await postJson(XSTS_URL, json, '');
  if (r.code !== 200) {
    const xerr = extractXerr(r.text);
    const mapped = describeXstsError(xerr, r.code);
    hilog.error(LOG_DOMAIN, LOG_TAG, 'xsts: failed code=%{public}d xerr=%{public}s -> %{public}s',
      r.code, xerr === 0 ? '(none)' : `${xerr}`, MsAuthErrorCode[mapped.code]);
    throw mapped;
  }
  const body = JSON.parse(r.text) as XblResp;
  const uhs = xuiOf(body);
  if (body.Token === undefined || uhs.length === 0) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'xsts: bad response code=%{public}d', r.code);
    throw new MsAuthError(MsAuthErrorCode.XSTS_BAD_RESPONSE, r.code);
  }
  hilog.info(LOG_DOMAIN, LOG_TAG, 'xsts: ok (uhs=%{public}s)', uhs);
  return { token: body.Token, uhs: uhs };
}

/** 步骤 5：用 XSTS 换 Minecraft access token。 */
export async function loginWithXbox(uhs: string, xstsToken: string): Promise<McLoginStep> {
  hilog.info(LOG_DOMAIN, LOG_TAG, 'mc-login: exchanging xsts (uhs=%{public}s)', uhs);
  const json = JSON.stringify({ identityToken: `XBL3.0 x=${uhs};${xstsToken}` } as McLoginRequest);
  const r = await postJson(MC_LOGIN_URL, json, '');
  const body = JSON.parse(r.text) as McLoginResp;
  if (r.code !== 200 || body.access_token === undefined) {
    const errTag = (typeof body.error === 'string' && body.error.length > 0)
      ? safeFieldValue(body.error, LOG_FIELD_MAX_LEN) : '(none)';
    hilog.error(LOG_DOMAIN, LOG_TAG, 'mc-login: failed code=%{public}d error=%{public}s',
      r.code, errTag);
    throw new MsAuthError(MsAuthErrorCode.MC_LOGIN_HTTP, r.code);
  }
  const expiresIn = body.expires_in ?? 86400;
  hilog.info(LOG_DOMAIN, LOG_TAG, 'mc-login: ok (token=%{public}s ttl=%{public}ds)',
    maskToken(body.access_token), expiresIn);
  return { accessToken: body.access_token, notAfter: Date.now() + expiresIn * 1000 };
}

/** 步骤 6：查询所有权（200 = 有 Java 版）。 */
export async function hasMcEntitlement(mcToken: string): Promise<boolean> {
  const r = await getJson(MC_ENTITLEMENTS_URL, mcToken);
  if (r.code !== 200) {
    hilog.warn(LOG_DOMAIN, LOG_TAG, 'entitlement: not owned? code=%{public}d', r.code);
  } else {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'entitlement: java edition owned');
  }
  return r.code === 200;
}

/** 步骤 7：取档案（UUID 无横线 + 名）。 */
export async function fetchMcProfile(mcToken: string): Promise<McProfile> {
  const r = await getJson(MC_PROFILE_URL, mcToken);
  if (r.code !== 200) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'profile: failed code=%{public}d', r.code);
    throw new MsAuthError(MsAuthErrorCode.MC_PROFILE_HTTP, r.code);
  }
  const body = JSON.parse(r.text) as McProfileResp;
  if (body.id === undefined || body.name === undefined ||
    !isValidProfileId(body.id) || body.name.length === 0) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'profile: malformed body code=%{public}d', r.code);
    throw new MsAuthError(MsAuthErrorCode.PROFILE_BAD, r.code);
  }
  hilog.info(LOG_DOMAIN, LOG_TAG, 'profile: ok (name=%{public}s uuid=%{public}s)',
    body.name, body.id);
  return { id: body.id, name: body.name };
}

/** profile id 必须是 32 位十六进制 UUID（允许带横线）；对齐 HMCL 的 UUID 反序列化校验。 */
function isValidProfileId(id: string): boolean {
  const compact = id.split('-').join('');
  if (compact.length !== 32) {
    return false;
  }
  for (let i = 0; i < compact.length; i++) {
    const c = compact.charCodeAt(i);
    const ok = (c >= 48 && c <= 57) || (c >= 65 && c <= 70) || (c >= 97 && c <= 102);
    if (!ok) {
      return false;
    }
  }
  return true;
}

/** 校验 MC token 是否仍有效（调 /minecraft/profile；200=有效）。网络异常会抛出，由调用方区分。 */
export async function validateMcToken(mcToken: string): Promise<boolean> {
  const r = await getJson(MC_PROFILE_URL, mcToken);
  if (r.code !== 200) {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'validate: token invalid/expired (code=%{public}d)', r.code);
  }
  return r.code === 200;
}

export interface XblStep {
  token: string;
  uhs: string;
}

export interface McLoginStep {
  accessToken: string;
  notAfter: number;
}

export interface McProfile {
  id: string;
  name: string;
}

/** 由 MSA token 走完整链得到最终产物（新登与刷新共用）。 */
async function finishWithMsa(msa: TokenResp, fallbackRefreshToken: string = ''): Promise<MicrosoftResult> {
  // 刷新时微软可能不返回新的 refresh_token（此时沿用旧值）；新登必须以响应里的 refresh_token 为准。
  const refreshToken = (msa.refresh_token !== undefined && msa.refresh_token.length > 0)
    ? msa.refresh_token : fallbackRefreshToken;
  if (msa.access_token === undefined || refreshToken.length === 0) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'chain: msa token missing (refresh=%{public}s)',
      maskToken(refreshToken.length > 0 ? refreshToken : undefined));
    throw new MsAuthError(MsAuthErrorCode.MSA_MISSING);
  }
  const xbl = await authenticateXbl(msa.access_token);
  const xsts = await authorizeXsts(xbl.token);
  if (xsts.uhs !== xbl.uhs) {
    // XSTS 的 user hash 必须与 XBL 授权返回的一致（HMCL 同等校验）；否则视为响应异常。
    hilog.error(LOG_DOMAIN, LOG_TAG, 'xsts: uhs mismatch');
    throw new MsAuthError(MsAuthErrorCode.XSTS_BAD_RESPONSE, 0, 'uhs mismatch');
  }
  const login = await loginWithXbox(xsts.uhs, xsts.token);
  if (!(await hasMcEntitlement(login.accessToken))) {
    hilog.error(LOG_DOMAIN, LOG_TAG, 'chain: no java edition entitlement');
    throw new MsAuthError(MsAuthErrorCode.NO_ENTITLEMENT);
  }
  const profile = await fetchMcProfile(login.accessToken);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'chain: complete (name=%{public}s xuid=%{public}s)',
    profile.name, xsts.uhs);
  return {
    name: profile.name,
    uuid: profile.id,
    accessToken: login.accessToken,
    refreshToken: refreshToken,
    xuid: xsts.uhs,
    notAfter: login.notAfter,
  };
}

/** 全新登录：申请设备码 → 轮询 → 走完整链。UI 用 onDevice 展示 user_code/URI。 */
export async function loginMicrosoft(onDevice: (d: DeviceCode) => void,
  clientId: string): Promise<MicrosoftResult> {
  hilog.info(LOG_DOMAIN, LOG_TAG, 'login: starting full microsoft sign-in');
  const device = await requestDeviceCode(clientId);
  onDevice(device);
  const msa = await pollMsaToken(device, clientId);
  const result = await finishWithMsa(msa);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'login: succeeded as %{public}s', result.name);
  return result;
}

/**
 * 续期：refresh_token → 新 MSA token → 完整链（返回含轮换后的 refreshToken）。
 *
 * refresh_token 会在换取 MSA token 时轮换；若后续 XBL/XSTS/MC 任一步失败，新 token 仍可能
 * 是唯一有效的 refresh_token（旧值已失效）。因此提供可选回调：在后续链开始前先让调用方
 * 把新 refresh_token 落盘。回调抛错会中止续期（宁可不启动，也不继续使用未保存的新凭证）。
 */
export async function refreshMicrosoft(refreshToken: string, clientId: string,
  onRotatedRefreshToken?: (refreshToken: string) => void): Promise<MicrosoftResult> {
  hilog.info(LOG_DOMAIN, LOG_TAG, 'refresh: starting token renewal');
  const msa = await refreshMsaToken(refreshToken, clientId);
  const rotated = msa.refresh_token;
  if (rotated !== undefined && rotated.length > 0 && onRotatedRefreshToken !== undefined) {
    onRotatedRefreshToken(rotated);
  }
  const result = await finishWithMsa(msa, refreshToken);
  hilog.info(LOG_DOMAIN, LOG_TAG, 'refresh: succeeded as %{public}s', result.name);
  return result;
}

// ---- 错误信息 ----

function xuiOf(body: XblResp): string {
  const xui = body.DisplayClaims?.xui;
  if (xui === undefined || xui.length === 0) {
    return '';
  }
  return xui[0].uhs ?? '';
}

function extractXerr(text: string): number {
  try {
    const obj = JSON.parse(text) as XerrResp;
    return obj.XErr ?? 0;
  } catch {
    return 0;
  }
}

function describeXstsError(xerr: number, code: number): MsAuthError {
  if (xerr === 2148916227) {
    return new MsAuthError(MsAuthErrorCode.XSTS_BANNED, code);
  }
  if (xerr === 2148916233) {
    return new MsAuthError(MsAuthErrorCode.XSTS_NO_XBOX, code);
  }
  if (xerr === 2148916235) {
    return new MsAuthError(MsAuthErrorCode.XSTS_REGION, code);
  }
  if (xerr === 2148916236 || xerr === 2148916237) {
    return new MsAuthError(MsAuthErrorCode.XSTS_ADULT, code);
  }
  if (xerr === 2148916238) {
    return new MsAuthError(MsAuthErrorCode.XSTS_FAMILY, code);
  }
  return new MsAuthError(MsAuthErrorCode.XSTS_GENERIC, code, xerr !== 0 ? `${xerr}` : '');
}

function describeMsError(code: number, error?: string, desc?: string): MsAuthError {
  if (error !== undefined && error.length > 0) {
    const tail = desc !== undefined && desc.length > 0 ? `（${desc}）` : '';
    return new MsAuthError(MsAuthErrorCode.OAUTH_GENERIC, code, `${error}${tail}`);
  }
  return new MsAuthError(MsAuthErrorCode.OAUTH_HTTP, code);
}
