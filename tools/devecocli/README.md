# tools/devecocli — 设备 UI/游戏操作工具（非随包构建）

> 给[设备操作测试指南](../../../notes/00-current/设备操作测试指南.md)用的辅助工具：`gameview.py` 直接调用 `hdc` 原语
> （WMS `hidumper`、`uitest dumpLayout`、`snapshot_display`、`uitest uiInput`、`hilog`、本地 `latest.log`），
> 做窗口/布局查询、游戏截图裁剪与按钮候选、点击/按键/滑动、日志读取。
> 依赖本机 `python3`、`hdc`、Pillow；**只有生成按钮候选时才需要** `opencv-python-headless` + `numpy`。不新增设备侧工具。

## 子命令

```sh
G=tools/devecocli/gameview.py

# 截图 + 裁剪到 game-xc + 候选按钮（自动找 awa* 游戏窗）
python3 $G shot --out /tmp/gv                 # 默认 PNG + 按钮 + 缓存 game-xc
python3 $G shot --out /tmp/gv --format jpeg   # 日常看图：raw.jpg，更小更快
python3 $G shot --out /tmp/gv --no-buttons    # 不加载 cv2，只看画面/网格
python3 $G shot --out /tmp/gv --grid --grid-step 100
python3 $G shot --window 1148 --out /tmp/gv --refresh-xc   # 指定窗口/强制重取 game-xc
python3 $G shot --out /tmp/gv --full          # 不裁剪（整屏）

# 窗口 / 布局
python3 $G windows                            # 表格；--json 输出纯 JSON；--all 含系统窗
python3 $G layout --window 1148 --json        # 规范化树（type/id/text/bounds/children）
python3 $G layout --full                      # 整屏；窗口未聚焦时 --window 也会自动回退过滤

# 输入（display 坐标；单屏 0 号可省 --window）
python3 $G click 760 416                      # 或 --id EnhanceCloseBtn --window 1148
python3 $G key Back                           # Back/Home/Power/数字键码
python3 $G swipe 760 460 760 380              # 可加 --speed；--window 解析 display
python3 $G fling 760 500 760 400

# 日志（优先本地 latest.log；设备 hilog 可直读）
python3 $G log --file <game>/logs/latest.log --keyword "logged in" --tail 5
python3 $G log --hilog --keyword "Using shaderpack" --pid <pid> --tail 10
```

`shot` 也兼容旧调用：`python3 $G shot --window 1148 --out /tmp/gv --grid --no-buttons`。

### `shot` 输出

| 输出 | 内容 |
|---|---|
| `<out>/raw.png`（JPEG 模式 `raw.jpg`） | 只含游戏内容（已裁到 `game-xc`） |
| `<out>/buttons.png` | raw + 候选按钮绿框/红叉中心/`#i` 编号（默认；`--no-buttons` 不生成） |
| `<out>/grid.png` | 仅 `--grid`：叠加**显示坐标**网格/刻度（标签=display 物理像素） |
| `<out>/info.json` | 窗口（含 `bounds`）、`game_xc`、`format`、`cache_hit`、`timings_s`、候选按钮 `display_center`/`display_bounds` |
| stdout | 候选按钮表 + 可直接复制的 `python3 gameview.py click X Y --window <id>`；`timing:` 行给出各阶段耗时 |

## 规则与边界

- 坐标全是 **display 物理像素**；`--window` 只用于解析 displayId/自动裁剪；单屏 0 号直接给坐标即可。
- 候选按钮 = **灰色统一矩形按钮的几何候选**（OpenCV 轮廓 + 中性灰过滤 + NMS），**不是 OCR**；世界列表行、标签页、图标按钮等不检测——用 `raw`/`grid` 读或直接用已知/布局坐标；候选可能漏/误报，点前核对文字与状态。
- **标题淡入**：标题刚出现时按钮可能半透明、候选为 0；等候选出来再点（或重截一张）。
- **首次点击可能被吞**：刚切标题/窗口未聚焦时第一次点击可能只激活/被吞；状态没变就对同一点重试一次并重新截图/看日志。
- **`uitest dumpLayout -w` 对非焦点窗口可能返回空树**：工具自动回退整屏 dump 并按 `hostWindowId` 过滤。
- **截图/缓存**：输出与临时文件使用唯一路径并校验；`game-xc` 缓存按「窗口 id + WMS 窗口 bounds」失效；跨屏/最大化/改窗口大小/覆盖 override 后自动重取（也可 `--refresh-xc` 强制）。
- **不要为了测试最大化**；最大化会遮挡拥有者工作并重置列表选中态。
- **收尾不做滚动复位**：只恢复真正改过的配置（如测试切换的目录/源），不要默认滚到底部或做无关 UI 复位。
- OCR 未纳入：本机无 tesseract/RapidOCR；当前用「几何按钮 + 网格 + 读屏」，鸿蒙 Core Vision Kit 需另写 ArkTS helper。
