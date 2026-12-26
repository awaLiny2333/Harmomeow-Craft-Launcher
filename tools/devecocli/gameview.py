#!/usr/bin/env python3
"""gameview.py - devecocli 游戏窗口截图 + 候选按钮检测 (+ 可选显示坐标网格).

用法:
  python3 gameview.py shot [--window ID] [--out DIR] [--grid [--grid-step 100]] [--no-buttons]

默认自动寻找含 `game-xc` 节点的游戏窗口（name 以 awa 开头），按该窗口所在
display 截图，并按 `game-xc` bounds 裁剪；输出:
  <out>/raw.png      仅游戏画面（无标注）
  <out>/buttons.png  干净画面 + 候选按钮框/编号/中心（按编号点；默认生成）
  <out>/grid.png     仅当 `--grid`：叠加显示坐标网格（标签 = display 物理像素）
  <out>/info.json    窗口/display/game-xc/候选按钮（display 坐标）

候选按钮只是“几何候选”（统一灰色矩形），不是 OCR，也不包含世界列表行等
非按钮控件；点击前请在 raw/grid/buttons 截图里核对编号与文字。
"""
import argparse
import json
import math
import os
import subprocess
import sys
import time

from PIL import Image, ImageDraw, ImageFont

try:
    import cv2
    import numpy as np
except Exception as exc:  # pragma: no cover - optional until buttons requested
    cv2 = None
    np = None
    _CV_ERR = exc


def run(cmd, capture=False):
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        sys.stderr.write("command failed: %s\n%s\n" % (" ".join(cmd), p.stderr.strip()))
        raise SystemExit(1)
    return p.stdout if capture else None


def run_json(args):
    out = run(args, capture=True)
    i = out.find("[")
    if i < 0:
        raise RuntimeError("no JSON array in output: %r" % out[:200])
    return json.loads(out[i:])


def walk_nodes(nodes):
    if isinstance(nodes, list):
        for n in nodes:
            yield from walk_nodes(n)
    elif isinstance(nodes, dict):
        yield nodes
        for c in nodes.get("children", []) or []:
            yield from walk_nodes(c)


def get_layout(win):
    return run_json(["devecocli", "ui", "layout", "--window", str(win), "--format", "json"])


def find_game_window(explicit):
    wins = run_json(["devecocli", "ui", "window", "list", "--format", "json"])
    if explicit is not None:
        cands = [w for w in wins if str(w.get("id")) == str(explicit)]
    else:
        cands = [w for w in wins if str(w.get("name", "")).startswith("awa")]
        cands.sort(key=lambda w: (not w.get("focused", False), -int(w.get("id", 0))))
    for w in cands:
        try:
            layout = get_layout(w["id"])
        except SystemExit:
            continue
        xc = next((n.get("bounds") for n in walk_nodes(layout) if n.get("id") == "game-xc"), None)
        if xc:
            return w, layout, xc
    raise SystemExit(
        "game window not found (need a window whose layout has id=game-xc; "
        "pass --window ID if auto-detect misses it)"
    )


def find_buttons(raw_path):
    """Detect MC-style uniform gray rectangular buttons; returns crop-space boxes."""
    if cv2 is None:
        raise SystemExit("opencv not available: %s" % _CV_ERR)
    im = cv2.imread(raw_path)
    if im is None:
        raise SystemExit("cannot read %s" % raw_path)
    hsv = cv2.cvtColor(im, cv2.COLOR_BGR2HSV)
    gray = cv2.cvtColor(im, cv2.COLOR_BGR2GRAY)
    H, W = gray.shape
    edges = cv2.dilate(cv2.Canny(gray, 30, 100), np.ones((3, 3), np.uint8), iterations=1)
    cnts, _ = cv2.findContours(edges, cv2.RETR_LIST, cv2.CHAIN_APPROX_SIMPLE)
    raw = []
    for c in cnts:
        x, y, w, h = cv2.boundingRect(c)
        if w < 80 or h < 18 or h > 160:
            continue
        ar = w / float(h)
        if ar < 2.0 or ar > 14.0:
            continue
        if x < 2 or y < 2 or x + w > W - 2 or y + h > H - 2 or w * h < 3500:
            continue
        raw.append((x, y, w, h))
    keep = []
    for x, y, w, h in sorted(set(raw), key=lambda b: (b[1], b[0])):
        roi = hsv[y:y + h, x:x + w]
        V, S = roi[:, :, 2], roi[:, :, 1]
        neutral = float(((S <= 30) & (V >= 32) & (V <= 225)).mean())
        med_v = float(np.median(V))
        med_s = float(np.median(S))
        if neutral < 0.65 or not (32 <= med_v <= 225) or med_s > 8:
            continue
        keep.append((x, y, w, h))

    def iou(a, b):
        ax, ay, aw, ah = a[:4]
        bx, by, bw, bh = b[:4]
        x1, y1 = max(ax, bx), max(ay, by)
        x2, y2 = min(ax + aw, bx + bw), min(ay + ah, by + bh)
        if x2 <= x1 or y2 <= y1:
            return 0.0
        inter = (x2 - x1) * (y2 - y1)
        return inter / float(aw * ah + bw * bh - inter)

    # Keep the tighter inner box first (button text/border contours produce an
    # outer + inner pair; composite contours around two stacked buttons have
    # larger area and overlap the real button, so drop them).
    sel = []
    for b in sorted(keep, key=lambda b: b[2] * b[3]):
        if all(iou(b, s) < 0.2 for s in sel):
            sel.append(b)
    sel.sort(key=lambda b: (b[1], b[0]))
    return sel


def font(size=18):
    try:
        return ImageFont.load_default(size=size)
    except Exception:
        return ImageFont.load_default()


def draw_grid(raw, x0, y0, x1, y1, step, win, disp, out_path):
    """Add margins + display-coordinate grid labels (labels are DISPLAY px)."""
    left, top, right, bottom = 64, 64, 44, 30
    W, H = raw.size
    canvas = Image.new("RGB", (W + left + right, H + top + bottom), (18, 18, 18))
    canvas.paste(raw, (left, top))
    ov = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(ov)
    f = font(18)
    f_small = font(15)
    minor = step // 2 if step % 2 == 0 and step >= 20 else 0

    def vline(x, alpha, color=(255, 255, 0)):
        px = left + (x - x0)
        if left <= px <= left + W:
            d.line([(px, top), (px, top + H)], fill=color + (alpha,), width=1)

    def hline(y, alpha, color=(255, 255, 0)):
        py = top + (y - y0)
        if top <= py <= top + H:
            d.line([(left, py), (left + W, py)], fill=color + (alpha,), width=1)

    major_x = [x for x in range(int(math.ceil(x0 / step) * step), x1 + 1, step)]
    major_y = [y for y in range(int(math.ceil(y0 / step) * step), y1 + 1, step)]
    if minor:
        for x in range(int(math.ceil(x0 / minor) * minor), x1 + 1, minor):
            if x not in major_x:
                vline(x, 38, (255, 255, 255))
        for y in range(int(math.ceil(y0 / minor) * minor), y1 + 1, minor):
            if y not in major_y:
                hline(y, 38, (255, 255, 255))
    for x in major_x:
        vline(x, 125)
    for y in major_y:
        hline(y, 125)

    canvas = Image.alpha_composite(canvas.convert("RGBA"), ov).convert("RGB")
    d2 = ImageDraw.Draw(canvas)
    # header / footer (display coordinates!)
    hdr = "win=%s display=%s  game-xc=[%d,%d,%d,%d]  grid=%dpx minor=%s  labels=DISPLAY px" % (
        win, disp, x0, y0, x1, y1, step, minor or "-")
    d2.text((6, 6), hdr, font=f, fill=(255, 255, 0))
    note = "click display coords: devecocli ui click --window %s X Y   (grid lines/labels are display px)" % win
    d2.text((6, top + H + 5), note, font=f_small, fill=(220, 220, 220))
    for x in major_x:
        px = left + (x - x0)
        d2.text((px + 2, 34), str(x), font=f_small, fill=(255, 255, 0),
                stroke_width=2, stroke_fill=(0, 0, 0))
    for y in major_y:
        py = top + (y - y0)
        d2.text((4, py - 7), str(y), font=f_small, fill=(255, 255, 0),
                stroke_width=2, stroke_fill=(0, 0, 0))
    canvas.save(out_path)


def main():
    ap = argparse.ArgumentParser(description="devecocli game screenshot + grid + button candidates")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sp = sub.add_parser("shot", help="capture game window, crop to game-xc, optional grid/buttons")
    sp.add_argument("--window", help="game window id (default: auto-detect the window with game-xc)")
    sp.add_argument("--out", default="/tmp/gameview", help="output directory (default /tmp/gameview)")
    sp.add_argument("--grid", action="store_true", help="also write grid.png (display-coordinate grid)")
    sp.add_argument("--grid-step", type=int, default=100, help="major grid step in display px, with --grid (default 100)")
    sp.add_argument("--no-buttons", action="store_true", help="skip OpenCV button candidates")
    args = ap.parse_args()

    win, layout, xc = find_game_window(args.window)
    x0, y0, x1, y1 = [int(v) for v in xc]
    disp = win.get("displayId", 0)
    outdir = args.out
    os.makedirs(outdir, exist_ok=True)

    stamp = "%d" % int(time.time() * 1000)
    disp_png = os.path.join(outdir, ".display-%s-%s.png" % (win["id"], stamp))
    raw_png = os.path.join(outdir, "raw.png")
    grid_png = os.path.join(outdir, "grid.png") if args.grid else None
    btn_png = os.path.join(outdir, "buttons.png")
    info_json = os.path.join(outdir, "info.json")

    run(["devecocli", "ui", "screenshot", "--display", str(disp), "--path", disp_png])
    Image.open(disp_png).crop((x0, y0, x1, y1)).save(raw_png)
    try:
        os.unlink(disp_png)
    except OSError:
        pass
    raw = Image.open(raw_png).convert("RGB")
    if grid_png:
        draw_grid(raw, x0, y0, x1, y1, args.grid_step, win["id"], disp, grid_png)

    buttons = []
    if not args.no_buttons:
        try:
            boxes = find_buttons(raw_png)
        except SystemExit as exc:
            sys.stderr.write("buttons skipped: %s\n" % exc)
            boxes = []
        for i, (bx, by, bw, bh) in enumerate(boxes, 1):
            cx, cy = bx + bw // 2, by + bh // 2
            buttons.append({
                "index": i,
                "display_center": [x0 + cx, y0 + cy],
                "display_bounds": [x0 + bx, y0 + by, x0 + bx + bw, y0 + by + bh],
                "crop_bounds": [bx, by, bw, bh],
            })
        # Clean overlay directly on raw (no grid, no margins/header).
        im = raw.copy()
        d = ImageDraw.Draw(im)
        f = font(17)
        for b in buttons:
            bx, by, bw, bh = b["crop_bounds"]
            X, Y = bx, by
            d.rectangle([X, Y, X + bw, Y + bh], outline=(0, 255, 0), width=2)
            label = "#%d" % b["index"]
            tw = d.textlength(label, font=f)
            d.rectangle([X + 1, Y + 1, X + 5 + tw, Y + 22], fill=(0, 0, 0))
            d.text((X + 3, Y + 2), label, font=f, fill=(0, 255, 0))
            cx, cy = X + bw // 2, Y + bh // 2
            d.line([(cx - 6, cy), (cx + 6, cy)], fill=(255, 0, 0), width=2)
            d.line([(cx, cy - 6), (cx, cy + 6)], fill=(255, 0, 0), width=2)
        im.save(btn_png)

    info = {
        "window": {k: win.get(k) for k in ("id", "name", "pid", "displayId", "focused")},
        "game_xc": [x0, y0, x1, y1],
        "raw_size": list(raw.size),
        "grid_step": args.grid_step if grid_png else None,
        "outputs": {"raw": raw_png, "grid": grid_png,
                    "buttons": btn_png if not args.no_buttons else None,
                    "info": info_json},
        "buttons": buttons,
    }
    with open(info_json, "w", encoding="utf-8") as fp:
        json.dump(info, fp, ensure_ascii=False, indent=2)

    print("window id=%s pid=%s display=%s focused=%s" % (
        win["id"], win.get("pid"), disp, win.get("focused")))
    print("game-xc (display px): [%d,%d,%d,%d]  crop=%dx%d" % (x0, y0, x1, y1, raw.width, raw.height))
    print("raw:    %s" % raw_png)
    if grid_png:
        print("grid:   %s  (step=%dpx; optional)" % (grid_png, args.grid_step))
    if not args.no_buttons:
        print("buttons: %s  (%d candidates; geometric, NOT OCR)" % (btn_png, len(buttons)))
        print("%-4s %-16s %-12s %s" % ("#", "display center", "size", "click"))
        for b in buttons:
            cx, cy = b["display_center"]
            bw, bh = b["crop_bounds"][2], b["crop_bounds"][3]
            print("%-4d (%d,%d)%s %-12s devecocli ui click --window %s %d %d" % (
                b["index"], cx, cy,
                " " * max(0, 16 - len("(%d,%d)" % (cx, cy))),
                "%dx%d" % (bw, bh), win["id"], cx, cy))
    print("info:   %s" % info_json)
    print("NOTE: 所有坐标为 DISPLAY 物理像素；buttons.png 无网格（要网格加 --grid）；候选按钮不含世界列表行等非按钮控件；点击前按截图核对。")


if __name__ == "__main__":
    main()
