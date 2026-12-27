#!/usr/bin/env python3
"""gameview.py — 设备 UI/游戏高频操作的快速工具（直接 hdc，绕开 devecocli 的 CLI/轮询开销）。

子命令:
  shot     截图 + 裁剪 + 候选按钮（原用法不变；新增 --format jpeg / --refresh-xc / --full / --xc）
  windows  窗口列表（直读 WMS，约 0.15s；devecocli window list 约 1.4–2.4s）
  layout   布局 dump（直调 uitest dumpLayout，约 1.0s；窗口非焦点时自动回退全屏 dump 过滤）
  click    直接 uitest uiInput click（约 0.35s；devecocli ui click 约 2s）
  key      直接 uitest uiInput keyEvent（Back/Home/Power/数字键码）
  swipe    直接 uitest uiInput swipe
  fling    直接 uitest uiInput fling
  log      本地游戏 latest.log 尾随/过滤（毫秒级；可选 --hilog 直读设备 hilog）

用法示例:
  python3 gameview.py shot --out /tmp/gv --grid
  python3 gameview.py shot --window 1640 --format jpeg --no-buttons
  python3 gameview.py click 760 416 --window 1640
  python3 gameview.py key Back
  python3 gameview.py log --file <game>/logs/latest.log --keyword "logged in" --tail 3

说明:
  - 所有坐标均为 display 物理像素；--window 只用来解析 displayId（0 号屏可省略）。
  - shot 自动缓存 game-xc（按窗口 id + WMS 窗口 bounds 校验）；--refresh-xc 强制重取。
  - 输出 raw.png/raw.jpg、buttons.png、grid.png、info.json 字段基本兼容旧版；按钮检测算法沿用旧版。
  - 需要 cv2 时懒加载（--no-buttons 不付 ~0.9s 的 import 成本）。
"""
import argparse
import json
import math
import os
import re
import subprocess
import sys
import time

Image = ImageDraw = ImageFont = None
cv2 = None
np = None
_CV_ERR = None


def _ensure_pil():
    global Image, ImageDraw, ImageFont
    if Image is None:
        from PIL import Image as _Image, ImageDraw as _ImageDraw, ImageFont as _ImageFont
        Image, ImageDraw, ImageFont = _Image, _ImageDraw, _ImageFont


def _ensure_cv2():
    global cv2, np, _CV_ERR
    if cv2 is not None:
        return
    try:
        import cv2 as _cv2
        import numpy as _np
        cv2, np = _cv2, _np
    except Exception as exc:  # pragma: no cover
        _CV_ERR = exc
        raise SystemExit("opencv not available: %s" % exc)

HDC = os.environ.get("HDC", "hdc")
CACHE_PATH = os.environ.get("GAMEVIEW_CACHE", "/tmp/gameview-cache.json")


# ---------------------------------------------------------------- basic exec

def run(cmd, timeout=60):
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if p.returncode != 0:
        raise SystemExit("command failed: %s\n%s\n%s" % (" ".join(cmd), p.stdout.strip(), p.stderr.strip()))
    return p.stdout


def hdc_shell(cmd, timeout=30):
    return run([HDC, "shell", cmd], timeout=timeout)


def hdc_recv(remote, local, timeout=30):
    run([HDC, "file", "recv", remote, local], timeout=timeout)


def _rm(path):
    try:
        os.unlink(path)
    except OSError:
        pass


# ---------------------------------------------------------------- windows / WMS

_WIN_RE = re.compile(
    r"^(\S+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(-?\d+)\s+(-?\d+)\s+(\d+)\s+"
    r"\[\s*(-?\d+)\s+(-?\d+)\s+(\d+)\s+(\d+)\s*\]"
)


def parse_wms(text):
    focus = None
    m = re.search(r"^Focus window:\s*(\d+)", text, re.M)
    if m:
        focus = int(m.group(1))
    wins = []
    for line in text.splitlines():
        m = _WIN_RE.match(line.strip())
        if not m:
            continue
        g = m.groups()
        wins.append({
            "id": int(g[3]), "name": g[0], "displayId": int(g[1]), "pid": int(g[2]),
            "type": int(g[4]), "zord": int(g[7]),
            "bounds": [int(g[9]), int(g[10]), int(g[9]) + int(g[11]), int(g[10]) + int(g[12])],
            "wms_bounds": [int(g[9]), int(g[10]), int(g[11]), int(g[12])],
            "focused": focus == int(g[3]),
        })
    return wins, focus


def get_windows(all_windows=False):
    t0 = time.monotonic()
    out = hdc_shell("hidumper -s WindowManagerService -a -a")
    wins, focus = parse_wms(out)
    dt = time.monotonic() - t0
    if not all_windows:
        wins = [w for w in wins if w["type"] == 1]
    return wins, focus, dt


def pick_game_window(explicit=None):
    wins, focus, dt = get_windows(False)
    if explicit is not None:
        w = next((x for x in wins if str(x["id"]) == str(explicit)), None)
        if w is None:
            raise SystemExit("window %s not found (app windows: %s)" % (explicit, ", ".join(str(x["id"]) for x in wins)))
        return w, wins, focus, dt
    cands = [w for w in wins if w["name"].startswith("awa")]
    if not cands:
        raise SystemExit("no awa* window found")
    focused = [w for w in cands if w["focused"]]
    if focused:
        return focused[0], wins, focus, dt
    # 焦点不在 awa 窗口时，游戏新窗口 id 通常更大
    return max(cands, key=lambda w: w["id"]), wins, focus, dt


# ---------------------------------------------------------------- layout

def _norm_bounds(s):
    if isinstance(s, (list, tuple)):
        return [int(v) for v in s[:4]]
    m = re.findall(r"-?\d+", str(s or ""))
    return [int(x) for x in m[:4]] if len(m) >= 4 else [0, 0, 0, 0]


def _norm_node(raw):
    a = raw.get("attributes", {}) if isinstance(raw, dict) else {}
    node = {
        "type": a.get("type", ""),
        "id": a.get("id", "") or a.get("key", ""),
        "text": a.get("text", "") or a.get("originalText", ""),
        "bounds": _norm_bounds(a.get("bounds")),
        "hostWindowId": a.get("hostWindowId", ""),
        "clickable": a.get("clickable", ""),
        "enabled": a.get("enabled", ""),
        "children": [],
    }
    for c in raw.get("children", []) or []:
        node["children"].append(_norm_node(c))
    return node


def dump_layout_raw(win_id=None, display=None):
    """直调 uitest dumpLayout；窗口非焦点/-w 返回空时自动回退全屏 dump 并按 hostWindowId 过滤。"""
    disp = int(display or 0)
    stamp = "%d-%d" % (os.getpid(), int(time.time() * 1000))
    remote = "/data/local/tmp/gv-layout-%s.json" % stamp
    local = "/tmp/gv-layout-%s.json" % stamp
    timings = {}
    try:
        t0 = time.monotonic()
        cmd = "uitest dumpLayout -p %s -d %d" % (remote, disp)
        if win_id is not None:
            cmd += " -w %s" % win_id
        out = hdc_shell(cmd)
        timings["dump_s"] = round(time.monotonic() - t0, 3)
        if "saved" not in out.lower() and "success" not in out.lower():
            # 有些版本只打印路径/无提示，靠文件判断
            pass
        t0 = time.monotonic()
        hdc_recv(remote, local)
        timings["recv_s"] = round(time.monotonic() - t0, 3)
        raw = json.load(open(local, encoding="utf-8"))
        root = _norm_node(raw)
        if win_id is not None and not root["children"]:
            # 回退：全屏 dump 后按 hostWindowId 过滤（窗口未聚焦时 -w 会返回空树）
            _rm(local)
            remote2 = "/data/local/tmp/gv-layout-full-%s.json" % stamp
            t0 = time.monotonic()
            hdc_shell("uitest dumpLayout -p %s -d %d" % (remote2, disp))
            hdc_recv(remote2, local)
            hdc_shell("rm -f %s" % remote2)
            timings["fallback_dump_s"] = round(time.monotonic() - t0, 3)
            full = json.load(open(local, encoding="utf-8"))

            def collect(n, acc):
                if isinstance(n, dict):
                    a = n.get("attributes", {})
                    if str(a.get("hostWindowId", "")) == str(win_id):
                        acc.append(n)
                    for c in n.get("children", []) or []:
                        collect(c, acc)
                elif isinstance(n, list):
                    for c in n:
                        collect(c, acc)

            nodes = []
            collect(full, nodes)
            if nodes:
                # 用 hostWindowId 匹配的子树重建（全屏 dump 里窗口子树可能嵌在 display root 下）
                best = max(nodes, key=lambda n: len(json.dumps(n)))
                root = _norm_node(best)
            timings["fallback"] = True
        return root, timings
    finally:
        _rm(local)
        try:
            hdc_shell("rm -f %s" % remote)
        except Exception:
            pass


def walk_nodes(nodes):
    if isinstance(nodes, list):
        for n in nodes:
            yield from walk_nodes(n)
    elif isinstance(nodes, dict):
        yield nodes
        for c in nodes.get("children", []) or []:
            yield from walk_nodes(c)


def find_node_by_id(tree, node_id):
    for n in walk_nodes(tree):
        if n.get("id") == node_id:
            return n
    return None


def _load_cache():
    try:
        with open(CACHE_PATH, encoding="utf-8") as fp:
            return json.load(fp)
    except Exception:
        return {}


def _save_cache(data):
    try:
        tmp = CACHE_PATH + ".tmp"
        with open(tmp, "w", encoding="utf-8") as fp:
            json.dump(data, fp, ensure_ascii=False, indent=2)
        os.replace(tmp, CACHE_PATH)
    except Exception:
        pass


def get_game_xc(win, refresh=False):
    """返回 (xc, info)。命中缓存条件：同窗口 id 且 WMS 窗口 bounds 未变。"""
    key = str(win["id"])
    cache = _load_cache()
    ent = cache.get(key)
    if not refresh and ent and ent.get("wms_bounds") == win["wms_bounds"]:
        return ent["game_xc"], {"cache_hit": True, "layout_s": 0.0}
    t0 = time.monotonic()
    tree, lt = dump_layout_raw(win["id"], win["displayId"])
    node = find_node_by_id(tree, "game-xc")
    if node is None:
        raise SystemExit("layout has no game-xc node (window %s)" % win["id"])
    xc = node["bounds"]
    cache[key] = {"wms_bounds": win["wms_bounds"], "game_xc": xc, "display_id": win["displayId"]}
    _save_cache(cache)
    return xc, {"cache_hit": False, "layout_s": round(time.monotonic() - t0, 3), **lt}


# ---------------------------------------------------------------- screenshot

def capture_display(fmt="png"):
    """直接 snapshot_display + file recv。返回 (PIL.Image, path, timings)。fmt: png|jpeg"""
    _ensure_pil()
    fmt = (fmt or "png").lower()
    ext = "jpeg" if fmt in ("jpg", "jpeg") else "png"
    stamp = "%d-%d" % (os.getpid(), int(time.time() * 1000))
    remote = "/data/local/tmp/gv-shot-%s.%s" % (stamp, ext)
    local = "/tmp/gv-shot-%s.%s" % (stamp, ext)
    timings = {}
    try:
        t0 = time.monotonic()
        if ext == "jpeg":
            out = hdc_shell("snapshot_display -i 0 -f %s" % remote)
        else:
            out = hdc_shell("snapshot_display -i 0 -f %s -t png" % remote)
        timings["capture_s"] = round(time.monotonic() - t0, 3)
        if ("success" not in out.lower()) and not os.path.exists(local):
            pass
        t0 = time.monotonic()
        hdc_recv(remote, local)
        timings["recv_s"] = round(time.monotonic() - t0, 3)
        t0 = time.monotonic()
        im = Image.open(local).convert("RGB")
        im.load()
        timings["load_s"] = round(time.monotonic() - t0, 3)
        return im, local, timings
    finally:
        _rm(local)
        try:
            hdc_shell("rm -f %s" % remote)
        except Exception:
            pass


# ---------------------------------------------------------------- buttons / grid (algorithms unchanged)

def find_buttons(raw_path):
    _ensure_cv2()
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

    sel = []
    for b in sorted(keep, key=lambda b: b[2] * b[3]):
        if all(iou(b, s) < 0.2 for s in sel):
            sel.append(b)
    sel.sort(key=lambda b: (b[1], b[0]))
    return sel


def font(size=18):
    _ensure_pil()
    try:
        return ImageFont.load_default(size=size)
    except Exception:
        return ImageFont.load_default()


def draw_grid(raw, x0, y0, x1, y1, step, win, disp, out_path):
    _ensure_pil()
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
    hdr = "win=%s display=%s  game-xc=[%d,%d,%d,%d]  grid=%dpx minor=%s  labels=DISPLAY px" % (
        win, disp, x0, y0, x1, y1, step, minor or "-")
    d2.text((6, 6), hdr, font=f, fill=(255, 255, 0))
    note = "click display coords: python3 gameview.py click X Y --window %s   (grid lines/labels are display px)" % win
    d2.text((6, top + H + 5), note, font=f_small, fill=(220, 220, 220))
    for x in major_x:
        px = left + (x - x0)
        d2.text((px + 2, 34), str(x), font=f_small, fill=(255, 255, 0), stroke_width=2, stroke_fill=(0, 0, 0))
    for y in major_y:
        py = top + (y - y0)
        d2.text((4, py - 7), str(y), font=f_small, fill=(255, 255, 0), stroke_width=2, stroke_fill=(0, 0, 0))
    canvas.save(out_path)


# ---------------------------------------------------------------- subcommands

def cmd_shot(args):
    _ensure_pil()
    t_all = time.monotonic()
    timings = {}
    win, wins, focus, wdt = pick_game_window(args.window)
    timings["windows_s"] = round(wdt, 3)
    disp = win["displayId"]
    x0 = y0 = x1 = y1 = None
    cache_hit = False
    if args.xc:
        vals = [int(v) for v in re.findall(r"-?\d+", args.xc)]
        if len(vals) != 4:
            raise SystemExit("--xc expects x0,y0,x1,y1")
        x0, y0, x1, y1 = vals
    elif not args.full:
        xc, info = get_game_xc(win, refresh=args.refresh_xc)
        x0, y0, x1, y1 = xc
        cache_hit = info.get("cache_hit", False)
        timings.update({k: v for k, v in info.items() if k not in ("cache_hit",)})
    fmt = args.format
    im, _, ct = capture_display(fmt)
    timings.update(ct)
    if args.full:
        x0, y0, x1, y1 = 0, 0, im.width, im.height
    raw = im.crop((x0, y0, x1, y1))
    outdir = args.out
    os.makedirs(outdir, exist_ok=True)
    raw_ext = "jpg" if fmt in ("jpg", "jpeg") else "png"
    raw_png = os.path.join(outdir, "raw.%s" % raw_ext)
    t0 = time.monotonic()
    raw.save(raw_png)
    timings["save_s"] = round(time.monotonic() - t0, 3)
    raw_ref = raw_png
    grid_png = os.path.join(outdir, "grid.png") if args.grid else None
    if grid_png:
        draw_grid(raw, x0, y0, x1, y1, args.grid_step, win["id"], disp, grid_png)
    buttons = []
    btn_png = os.path.join(outdir, "buttons.png")
    if not args.no_buttons:
        t0 = time.monotonic()
        try:
            boxes = find_buttons(raw_ref)
        except SystemExit as exc:
            sys.stderr.write("buttons skipped: %s\n" % exc)
            boxes = []
        timings["buttons_s"] = round(time.monotonic() - t0, 3)
        for i, (bx, by, bw, bh) in enumerate(boxes, 1):
            cx, cy = bx + bw // 2, by + bh // 2
            buttons.append({
                "index": i,
                "display_center": [x0 + cx, y0 + cy],
                "display_bounds": [x0 + bx, y0 + by, x0 + bx + bw, y0 + by + bh],
                "crop_bounds": [bx, by, bw, bh],
            })
        im2 = raw.copy()
        d = ImageDraw.Draw(im2)
        f = font(17)
        for b in buttons:
            bx, by, bw, bh = b["crop_bounds"]
            d.rectangle([bx, by, bx + bw, by + bh], outline=(0, 255, 0), width=2)
            label = "#%d" % b["index"]
            tw = d.textlength(label, font=f)
            d.rectangle([bx + 1, by + 1, bx + 5 + tw, by + 22], fill=(0, 0, 0))
            d.text((bx + 3, by + 2), label, font=f, fill=(0, 255, 0))
            cx, cy = bx + bw // 2, by + bh // 2
            d.line([(cx - 6, cy), (cx + 6, cy)], fill=(255, 0, 0), width=2)
            d.line([(cx, cy - 6), (cx, cy + 6)], fill=(255, 0, 0), width=2)
        im2.save(btn_png)
    timings["total_s"] = round(time.monotonic() - t_all, 3)
    info = {
        "window": {k: win.get(k) for k in ("id", "name", "pid", "displayId", "focused", "bounds")},
        "game_xc": [x0, y0, x1, y1],
        "raw_size": list(raw.size),
        "format": fmt,
        "cache_hit": cache_hit,
        "grid_step": args.grid_step if grid_png else None,
        "outputs": {"raw": raw_png, "grid": grid_png,
                    "buttons": None if args.no_buttons else btn_png, "info": os.path.join(outdir, "info.json")},
        "buttons": buttons,
        "timings_s": timings,
    }
    info_json = os.path.join(outdir, "info.json")
    with open(info_json, "w", encoding="utf-8") as fp:
        json.dump(info, fp, ensure_ascii=False, indent=2)

    print("window id=%s pid=%s display=%s focused=%s" % (
        win["id"], win.get("pid"), disp, win.get("focused")))
    print("game-xc (display px): [%d,%d,%d,%d]  crop=%dx%d  cache_hit=%s" % (x0, y0, x1, y1, raw.width, raw.height, cache_hit))
    print("raw:    %s" % raw_png)
    if grid_png:
        print("grid:   %s  (step=%dpx; optional)" % (grid_png, args.grid_step))
    if not args.no_buttons:
        print("buttons: %s  (%d candidates; geometric, NOT OCR)" % (btn_png, len(buttons)))
        print("%-4s %-16s %-12s %s" % ("#", "display center", "size", "click"))
        for b in buttons:
            cx, cy = b["display_center"]
            bw, bh = b["crop_bounds"][2], b["crop_bounds"][3]
            print("%-4d (%d,%d)%s %-12s python3 gameview.py click %d %d --window %s" % (
                b["index"], cx, cy,
                " " * max(0, 16 - len("(%d,%d)" % (cx, cy))),
                "%dx%d" % (bw, bh), cx, cy, win["id"]))
    print("info:   %s" % info_json)
    print("timing: %s" % " ".join("%s=%.2fs" % (k[:-2] if k.endswith("_s") else k, v) for k, v in timings.items()))
    print("NOTE: 坐标为 DISPLAY 物理像素；候选按钮不含世界列表行等非按钮控件；点击前按截图核对。")


def cmd_windows(args):
    t0 = time.monotonic()
    wins, focus, dt = get_windows(all_windows=args.all)
    if args.json:
        print(json.dumps([{k: w[k] for k in ("id", "name", "pid", "displayId", "focused", "bounds", "type")} for w in wins], ensure_ascii=False))
    else:
        print("%-6s %-22s %-8s %-4s %-6s %s" % ("Id", "Name", "Pid", "Disp", "Focus", "Bounds"))
        for w in wins:
            print("%-6s %-22s %-8s %-4s %-6s %s" % (
                w["id"], w["name"], w["pid"], w["displayId"], "yes" if w["focused"] else "-", w["bounds"]))
        if focus is not None:
            print("Focus window: %s" % focus)
    print("timing: windows=%.2fs" % (time.monotonic() - t0), file=sys.stderr)


def cmd_layout(args):
    t0 = time.monotonic()
    if args.window is None and not args.full:
        # 允许直接按窗口名/id；默认自动找 awa 窗口
        w, _, _, _ = pick_game_window(None)
        win_id = w["id"]
        disp = w["displayId"]
    elif args.window is not None:
        wins, _, _ = get_windows(True)
        w = next((x for x in wins if str(x["id"]) == str(args.window)), None)
        win_id = args.window
        disp = w["displayId"] if w else (args.display or 0)
    else:
        win_id = None
        disp = args.display or 0
    tree, timings = dump_layout_raw(win_id, disp)
    if args.json:
        print(json.dumps(tree, ensure_ascii=False, indent=2))
    else:
        for n in walk_nodes(tree):
            if n.get("text") or n.get("id") or n.get("type") in ("Button", "Select", "TextInput"):
                print("%-10s %-14s %-32s %s" % (n["type"], n.get("id", ""), json.dumps(n.get("text", ""), ensure_ascii=False)[:32], n["bounds"]))
    print("timing: layout=%.2fs %s" % (time.monotonic() - t0, timings), file=sys.stderr)


def _resolve_display(args):
    if getattr(args, "window", None):
        wins, _, _ = get_windows(True)
        w = next((x for x in wins if str(x["id"]) == str(args.window)), None)
        if w is None:
            raise SystemExit("window %s not found" % args.window)
        return w["displayId"]
    return getattr(args, "display", 0) or 0


def _run_uitest(args, desc):
    t0 = time.monotonic()
    out = hdc_shell("uitest uiInput " + " ".join(str(a) for a in args))
    dt = time.monotonic() - t0
    low = out.lower()
    if any(k in low for k in ("illegal", "fail", "error", "incorrect")) and "no error" not in low:
        raise SystemExit("uitest failed: %s" % out.strip())
    print("%s (%s)  timing=%.2fs" % (desc, out.strip() or "ok", dt))


def cmd_click(args):
    if not getattr(args, "node_id", None) and (args.x is None or args.y is None):
        raise SystemExit("click needs X Y or --id")
    x, y = args.x, args.y
    if getattr(args, "node_id", None):
        win_id = args.window
        if win_id is None:
            w, _, _, _ = pick_game_window(None)
            win_id = w["id"]
        disp = _resolve_display(args)
        t0 = time.monotonic()
        tree, timings = dump_layout_raw(win_id, disp)
        node = find_node_by_id(tree, args.node_id)
        if node is None:
            raise SystemExit("node id %r not found in window %s layout" % (args.node_id, win_id))
        b = node["bounds"]
        x, y = (b[0] + b[2]) // 2, (b[1] + b[3]) // 2
        print("layout for --id: %.2fs %s" % (time.monotonic() - t0, timings))
    disp = _resolve_display(args)
    a = ["click", x, y] + ([disp] if disp != 0 else [])
    _run_uitest(a, "click at (%s, %s) display=%s" % (x, y, disp))


def cmd_key(args):
    disp = args.display or 0
    a = ["keyEvent", args.key] + ([disp] if disp != 0 else [])
    _run_uitest(a, "key %s display=%s" % (args.key, disp))


def cmd_swipe(args):
    disp = _resolve_display(args)
    a = ["swipe", args.x1, args.y1, args.x2, args.y2]
    if args.speed is not None:
        a.append(args.speed)
    if disp != 0:
        if args.speed is None:
            a.append(600)
        a.append(disp)
    _run_uitest(a, "swipe (%s,%s)->(%s,%s) display=%s" % (args.x1, args.y1, args.x2, args.y2, disp))


def cmd_fling(args):
    disp = _resolve_display(args)
    a = ["fling", args.x1, args.y1, args.x2, args.y2]
    if args.speed is not None:
        a.append(args.speed)
    if disp != 0:
        speed = args.speed if args.speed is not None else 600
        dist = math.hypot(int(args.x2) - int(args.x1), int(args.y2) - int(args.y1))
        step = max(1, int(dist // 50))
        if args.speed is None:
            a.append(speed)
        a.append(step)
        a.append(disp)
    _run_uitest(a, "fling (%s,%s)->(%s,%s) display=%s" % (args.x1, args.y1, args.x2, args.y2, disp))


def cmd_log(args):
    t0 = time.monotonic()
    kws = args.keyword or []
    if isinstance(kws, str):
        kws = [kws]
    if args.hilog:
        cmd = "hilog -x"
        if kws:
            cmd += " -e %s" % json.dumps(kws[0])
        if args.pid:
            cmd += " -P %s" % args.pid
        out = hdc_shell(cmd, timeout=20)
        lines = out.splitlines()
    else:
        if not args.file:
            raise SystemExit("--file is required (or use --hilog)")
        lines = open(args.file, encoding="utf-8", errors="replace").read().splitlines()
    if kws:
        lines = [l for l in lines if all(k in l for k in kws)]
    if args.tail:
        lines = lines[-args.tail:]
    print("\n".join(lines))
    print("timing: log=%.3fs lines=%d" % (time.monotonic() - t0, len(lines)), file=sys.stderr)


# ---------------------------------------------------------------- CLI

def main():
    ap = argparse.ArgumentParser(description="gameview.py — fast hdc UI/game toolkit")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sp = sub.add_parser("shot", help="screenshot + crop + button candidates (fast direct hdc)")
    sp.add_argument("--window", help="game window id (default: auto-detect awa* window)")
    sp.add_argument("--out", default="/tmp/gameview", help="output directory (default /tmp/gameview)")
    sp.add_argument("--grid", action="store_true", help="also write grid.png (display-coordinate grid)")
    sp.add_argument("--grid-step", type=int, default=100, help="major grid step in display px (default 100)")
    sp.add_argument("--no-buttons", action="store_true", help="skip OpenCV button candidates")
    sp.add_argument("--format", choices=["png", "jpeg"], default="png", help="capture format (jpeg is ~2x faster/smaller; default png)")
    sp.add_argument("--refresh-xc", action="store_true", help="ignore cached game-xc and re-read layout")
    sp.add_argument("--full", action="store_true", help="capture full display (no game-xc crop)")
    sp.add_argument("--xc", help="custom crop x0,y0,x1,y1 (display px)")
    sp.set_defaults(func=cmd_shot)

    wp = sub.add_parser("windows", help="list windows directly from WMS")
    wp.add_argument("--json", action="store_true")
    wp.add_argument("--all", action="store_true", help="include non-app/system windows")
    wp.set_defaults(func=cmd_windows)

    lp = sub.add_parser("layout", help="dump UI layout directly via uitest")
    lp.add_argument("--window", help="window id (default: auto game window; use --full for whole display)")
    lp.add_argument("--display", type=int, default=None)
    lp.add_argument("--json", action="store_true")
    lp.add_argument("--full", action="store_true", help="whole display (no window filter)")
    lp.set_defaults(func=cmd_layout)

    cp = sub.add_parser("click", help="direct uitest click (or --id to resolve center via layout)")
    cp.add_argument("x", nargs="?", type=int); cp.add_argument("y", nargs="?", type=int)
    cp.add_argument("--id", dest="node_id", help="click center of ArkUI node id (resolves via layout; e.g. EnhanceCloseBtn)")
    cp.add_argument("--window", help="resolve display from this window")
    cp.add_argument("--display", type=int, default=0)
    cp.set_defaults(func=cmd_click)

    kp = sub.add_parser("key", help="direct uitest keyEvent (Back/Home/Power/keycode)")
    kp.add_argument("key")
    kp.add_argument("--display", type=int, default=0)
    kp.set_defaults(func=cmd_key)

    sw = sub.add_parser("swipe", help="direct uitest swipe")
    sw.add_argument("x1"); sw.add_argument("y1"); sw.add_argument("x2"); sw.add_argument("y2")
    sw.add_argument("--speed", type=int)
    sw.add_argument("--window"); sw.add_argument("--display", type=int, default=0)
    sw.set_defaults(func=cmd_swipe)

    fl = sub.add_parser("fling", help="direct uitest fling")
    fl.add_argument("x1"); fl.add_argument("y1"); fl.add_argument("x2"); fl.add_argument("y2")
    fl.add_argument("--speed", type=int)
    fl.add_argument("--window"); fl.add_argument("--display", type=int, default=0)
    fl.set_defaults(func=cmd_fling)

    lg = sub.add_parser("log", help="tail/filter local game log (fast) or direct hilog snapshot")
    lg.add_argument("--file", help="local path to latest.log")
    lg.add_argument("--keyword", action="append", help="substring filter (repeatable)")
    lg.add_argument("--tail", type=int, default=20)
    lg.add_argument("--hilog", action="store_true", help="read device hilog snapshot via hdc instead")
    lg.add_argument("--pid", help="hilog PID filter")
    lg.set_defaults(func=cmd_log)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
