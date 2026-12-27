# tools/devecocli — 设备 UI/游戏高频操作工具（非随包构建）

> 面向**日常随机调试**（看画面、点按钮、按键/滑动、看日志）与固定验收脚本的快速工具。
> `gameview.py` 直接从宿主调用 `hdc` 原语（WMS `hidumper`、`uitest dumpLayout`、`snapshot_display`、`uitest uiInput`、`hilog`、本地 `latest.log`），
> 不再每次拼 `devecocli` 子命令；配套指南见 [设备操作测试指南](../../../notes/00-current/设备操作测试指南.md)。
> 依赖本机 `python3`、`hdc`、Pillow；按钮候选需要 `opencv-python-headless` + `numpy`（**懒加载**，`--no-buttons`/`click`/`key`/`log` 不付 import 成本）。不新增设备侧工具。

## 高频原语实测（2026-12-27，display 0 / 3296×2472，游戏 1280×664）

| 操作 | 旧（devecocli / 旧 gameview） | 新 `gameview.py` / 直 hdc | 说明 |
|---|---|---|---|
| 窗口列表 | 1.4–2.4s | 0.14–0.25s（CLI 约 0.25–0.77s） | `windows` 直读 WMS |
| 布局 / game-xc | 2.5–2.9s | 1.0–1.5s；**缓存后 0** | `layout`；非焦点窗口自动回退全屏 dump 过滤 |
| 全屏截图 | 1.2–3.3s（游戏中 3.2–7.8s） | PNG 0.9–1.2s；**JPEG 0.57–0.59s** | `snapshot_display` + `file recv` |
| 截图+按钮候选 | 10–12s/张 | 首次 4.4–4.6s；缓存后 JPEG+按钮 ~2.6s、JPEG 无按钮 ~1.2s（墙钟 ~2.1–3.6s） | 省掉重复 window list/layout/devecocli |
| 点击 | 2.0–3.3s | 直发 `hdc shell "uitest uiInput click X Y"` **0.34–0.40s**；CLI 0.8–1.1s | `click`；`--window` 另加 ~0.25s WMS |
| 滑动 | ~4.0s | ~0.95s（CLI） | `swipe`/`fling` 直发 uitest |
| 日志 | 1.8–3.0s/次 | 本地 `latest.log` **~0.001s**；直读 hilog 0.13–0.14s；CLI 0.5s | `log --file ...` 或 `--hilog` |
| 清场（关游戏+恢复+重启） | 10.5s（含滚底 36.8s） | **~1.6s**（不滚底） | 尽量只恢复改过的设置 |

> 刚进世界、光影还在编译时首张 **PNG+按钮** 截图可能仍要 ~11s（capture/load/save 被拖慢）；稳态用 `--format jpeg` 或先等 2–3s。完整基准见 `stuffs/research/forge-neoforge-addons/evidence/32-fast-tools-benchmark.md`。

## 子命令

```sh
G=Harmomeow-Craft-Launcher/tools/devecocli/gameview.py

# 1) 看游戏画面 + 候选按钮（自动找 awa* 游戏窗、裁到 game-xc）
python3 $G shot --out /tmp/gv                 # 默认 PNG + 按钮 + 缓存 game-xc
python3 $G shot --out /tmp/gv --format jpeg   # 日常快速迭代：更快/更小
python3 $G shot --out /tmp/gv --no-buttons    # 不 import cv2；纯看画面/网格
python3 $G shot --out /tmp/gv --grid --grid-step 100
python3 $G shot --window 1148 --out /tmp/gv --refresh-xc   # 指定窗口/强制重取 game-xc
python3 $G shot --out /tmp/gv --full          # 不裁剪（整屏）

# 2) 窗口/布局（直读，不经过 devecocli）
python3 $G windows                            # 表格；--json 输出纯 JSON；--all 含系统窗
python3 $G layout --window 1148 --json        # 规范化树（type/id/text/bounds/children）
python3 $G layout --full                      # 整屏（窗口未聚焦时 --window 也可自动回退）

# 3) 输入（display 坐标；单屏 0 号可省 --window）
python3 $G click 760 416                      # 0.8–1.1s；纯 hdc 原语见下
python3 $G click --id EnhanceCloseBtn --window 1148   # 按 ArkUI 节点 id 取中心点
python3 $G key Back                           # Back/Home/Power/数字键码
python3 $G swipe 760 460 760 380              # 可加 --speed；--window 解析 display
python3 $G fling 760 500 760 400

# 4) 日志（优先本地 latest.log；设备 hilog 可直读）
python3 $G log --file <game>/logs/latest.log --keyword "logged in" --tail 5
python3 $G log --hilog --keyword "Using shaderpack" --pid <pid> --tail 10

# 最快原语（无需 Python 包装；单屏）：
hdc shell "uitest uiInput click 760 416"
hdc shell "snapshot_display -i 0 -f /data/local/tmp/x.jpeg"
hdc file recv /data/local/tmp/x.jpeg /tmp/x.jpeg
```

### `shot` 输出

| 输出 | 内容 |
|---|---|
| `<out>/raw.png`（`--format jpeg` 时为 `raw.jpg`） | 只含游戏内容（已裁到 `game-xc`） |
| `<out>/buttons.png` | raw + 候选按钮绿框/红叉中心/`#i` 编号（默认；`--no-buttons` 不生成） |
| `<out>/grid.png` | 仅 `--grid`：叠加**显示坐标**网格/刻度（标签=display 物理像素） |
| `<out>/info.json` | 窗口（含 `bounds`）、`game_xc`、`format`、`cache_hit`、`timings_s`、候选按钮 `display_center`/`display_bounds` |
| stdout | 候选按钮表 + 可直接复制的 `python3 gameview.py click X Y --window <id>`；`timing:` 行给出各阶段耗时 |

### 规则与边界

- 坐标全是 **display 物理像素**；`--window` 只用于解析 displayId/自动裁剪；单屏 0 号直接给坐标即可。
- 候选按钮 = **灰色统一矩形按钮的几何候选**（OpenCV 轮廓 + 中性灰过滤 + NMS），**不是 OCR**；世界列表行、标签页、图标按钮等不检测——用 `raw`/`grid` 读或直接用已知/布局坐标；候选会漏/误报，点前核对文字与状态。
- **标题淡入**：26.4.x 在 `Sound engine started` / `Using Vulkan heap` 后还有约 1–2s 淡入，期间按钮半透明，按钮候选可能为 0；等候选出来再点（或重截一次）。
- **首次点击可能被吞**：刚切标题/窗口未聚焦时第一次点击可能只激活/被吞；状态没变就对同一点重试一次并重新截图/看日志。
- **`uitest dumpLayout -w` 对非焦点窗口可能返回空树**：工具自动回退整屏 dump 并按 `hostWindowId` 过滤（约 +0.3s）。
- **`devecocli ui screenshot` 不覆盖旧文件且失败仍 rc=0**；新 `shot` 用唯一临时文件并校验，避免静默复用旧图。`snapshot_display` 存 PNG 必须带 `-t png`，否则按后缀只接受 `.jpeg`。
- **`game-xc` 缓存**按「窗口 id + WMS 窗口 bounds」失效；跨屏/最大化/改窗口大小/覆盖 override 后自动重取（也可 `--refresh-xc` 强制）。
- **不要为了测试最大化**；最大化会遮挡拥有者工作并重置列表选中态。
- **收尾不要默认滚动作/滚到底部复位**；只恢复真正改过的配置（如测试切换的目录/源）。
- OCR 未纳入：本机无 tesseract/RapidOCR；当前用「几何按钮 + 网格 + 读屏」，鸿蒙 Core Vision Kit 需另写 ArkTS helper。
