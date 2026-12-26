# tools/devecocli — 设备测试辅助（非随包构建）

> 这里不是构建产物工具；它只调用已连接的 `devecocli` 读窗口/截图，给
> [设备操作测试指南](../../../notes/00-current/设备操作测试指南.md) 提供「只看游戏画面 + 候选按钮（+可选网格）」。
> 依赖本机 `python3`、Pillow、OpenCV（`opencv-python-headless`）、numpy；不新增设备侧工具。

## `gameview.py`

```sh
# 自动找含 game-xc 的游戏窗口；按所在 display 截图并裁到 game-xc
python3 tools/devecocli/gameview.py shot --out /tmp/gameview
# 需要显示坐标网格时再加 --grid（默认不加，画面更干净）
python3 tools/devecocli/gameview.py shot --out /tmp/gameview --grid --grid-step 100
# 指定窗口 id / 跳过按钮检测
python3 tools/devecocli/gameview.py shot --window 1148 --out /tmp/gameview --grid --no-buttons
```

| 输出 | 内容 |
|---|---|
| `<out>/raw.png` | 只含游戏内容（已裁到 `game-xc`） |
| `<out>/buttons.png` | 干净 raw + 候选按钮绿框/红叉中心/`#i` 编号（默认生成；无网格） |
| `<out>/grid.png` | 仅 `--grid` 时生成：叠加**显示坐标**网格/刻度（标签 = display 物理像素；窗口/display/`game-xc` 在页眉） |
| `<out>/info.json` | 窗口、display、`game-xc`、每个候选按钮的 `display_center` / `display_bounds` |
| stdout | 直接打印每个候选按钮的 `devecocli ui click --window <id> X Y` 点击命令 |

规则与边界：

- 坐标全是 **display 物理像素**；点击用 `devecocli ui click --window <游戏窗> X Y`。
- 网格是**可选**的（`--grid`，默认关）；`--grid-step` 只配 `--grid`，最大化宽屏可给 200 减密。
- 候选按钮 = **灰色统一矩形按钮的几何候选**（OpenCV 轮廓 + 中性灰填充过滤 + NMS）。
  **不是 OCR**，没有文字识别；世界列表行、标签页、图标按钮等非矩形按钮不检测。
- 候选可能漏/误报（纹理包、背景灰度等）；`#i` 只标在图上，中心坐标与尺寸以
  stdout / `info.json` 为准；点击前在 `raw.png`/`buttons.png`（或 `grid.png`）核对按钮文字与状态。
- 仍是「点一次 → 重截/看日志确认状态」的闭环的一部分，不提供盲点保证。
- **窗口态与最大化都可用**：最大化不是点击生效的前提；窗口态下用精确按钮中心同样能进世界。
  最大化只是可选的「满屏/统一尺寸」；会重置列表选中态。游戏加载到标题后的**第一次点击
  可能只激活窗口/被吞**，先确认状态；没变化就对同一点重试一次。
- **不要为了测试最大化**：本工具不改变窗口大小；尽量保持窗口态，避免遮挡拥有者其他工作。
  只有拥有者明确要求/同意满屏时才最大化。
- **扩展屏 / 跨屏**：自动使用游戏窗 `displayId`；跨屏移动后可能因 VPR 改变内容像素尺寸，必须重新
  `shot`，不要沿用旧坐标（启动屏/跨屏移动命令见指南 §2.1）。
- OCR 未纳入当前依赖：本机没有 tesseract/pytesseract/RapidOCR；MC 用像素字体，
  通用 OCR 需额外安装引擎/模型并校准。鸿蒙 Core Vision Kit 是应用侧 API，
  需另写 ArkTS helper app；当前先用「网格 + 几何按钮 + 读屏」。
