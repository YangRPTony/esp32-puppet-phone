"""按镜像画面坐标（最长边 900 的图，约 417x900）操作手机，指针位置由画面闭环校正。
用法: phone.py 图片名.jpg 动作...   动作按顺序执行，最后抓一张图：
  goto X Y       移动指针到 (X,Y)，不点击
  tap X Y        移动并点击；对不准就中止，不点
  scroll N       在当前指针处滚动，正数内容向下看
  key 组合键 / type 文本 / wait 毫秒 / shot 图片名.jpg
安全：默认拒绝点击 Y>MAX_TAP_Y（购物 App 底部的下单按钮区）。确需点击时用 taplow，先确认画面。"""
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import cv2
import numpy as np
import serial

MAX_TAP_Y = 780
TOL = 6
UNIT = 4  # 每步 HID 单位；小步匀速可避开 iOS 指针加速
SHOTS = Path(os.environ.get("PHONE_SHOTS", Path.home() / "esp32-phone-shots"))
HERE = Path(__file__).parent
TMP = Path(tempfile.gettempdir()) / "phone_ctl.jpg"
sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)

s = serial.Serial()
s.port, s.baudrate, s.timeout = os.environ.get("PHONE_PORT", "COM5"), 115200, 5
s.dtr = s.rts = False
s.open()


def cmd(c):
    for _ in range(3):  # 串口偶尔传坏字节；unknown_command 表示没执行，可安全重发
        s.write((c + "\n").encode())
        r = s.readline().decode("utf-8", "replace").strip()
        if "unknown_command" not in r:
            break
    if not r.startswith("OK"):
        sys.exit(f"{c} -> {r or '(无回复)'}")


def grab(path):
    if subprocess.run([sys.executable, str(HERE / "grab_window.py"), str(path)], capture_output=True).returncode:
        sys.exit("抓不到镜像画面，已停止")


def frame():
    grab(TMP)
    return cv2.imdecode(np.fromfile(TMP, np.uint8), 0)


def steps(dx, dy):
    """dx/dy 为步数，先横后竖。"""
    for n, axis in ((dx, 0), (dy, 1)):
        u = UNIT if n > 0 else -UNIT
        for _ in range(abs(n)):
            cmd(f"MOVE {u} 0" if axis == 0 else f"MOVE 0 {u}")
            time.sleep(0.02)
    time.sleep(0.35)


def blobs(clean, now):
    d = (cv2.absdiff(clean, now) > 9).astype(np.uint8)
    d = cv2.morphologyEx(d, cv2.MORPH_CLOSE, np.ones((5, 5), np.uint8))
    _, _, st, ce = cv2.connectedComponentsWithStats(d)
    return [tuple(c) for (x, y, w, h, a), c in zip(st[1:], ce[1:]) if 12 <= w <= 30 and 12 <= h <= 30 and a > 0.5 * w * h]


def locate(clean, expect):
    found = blobs(clean, frame())
    if not found:
        return None
    return min(found, key=lambda c: np.hypot(c[0] - expect[0], c[1] - expect[1]))


def goto(tx, ty):
    cmd("MOVE -1500 -2500")
    time.sleep(0.6)
    clean = frame()
    k = 2.0  # 每步约 2 像素的初值
    steps(round(tx / k), round(ty / k))
    for _ in range(7):
        pos = locate(clean, (tx, ty))
        if pos is None:
            steps(3, 3)  # 可能在动画或深色区域里，挪一点再找
            continue
        ex, ey = tx - pos[0], ty - pos[1]
        print(f"  pointer=({pos[0]:.0f},{pos[1]:.0f}) target=({tx},{ty})")
        if abs(ex) <= TOL and abs(ey) <= TOL:
            return True
        steps(round(ex / k), round(ey / k))
    return False


def main():
    SHOTS.mkdir(parents=True, exist_ok=True)
    a = sys.argv[2:]
    i = 0
    while i < len(a):
        op = a[i]
        if op in ("goto", "tap", "taplow"):
            x, y = int(a[i + 1]), int(a[i + 2])
            i += 3
            if op == "tap" and y > MAX_TAP_Y:
                sys.exit(f"拒绝点击 ({x},{y})：在底部保护区内")
            if not goto(x, y):
                sys.exit(f"没能对准 ({x},{y})，未点击")
            if op != "goto":
                cmd("CLICK")
                print(f"tapped ({x},{y})")
                time.sleep(1)
            continue
        arg = a[i + 1]
        i += 2
        if op == "scroll":
            n = int(arg)
            for _ in range(abs(n)):
                cmd(f"WHEEL {1 if n > 0 else -1}")  # 实测：iPhone 上正值为内容向下看
                time.sleep(0.06)
            time.sleep(0.8)
        elif op == "key":
            cmd(f"KEY {arg}")
        elif op == "type":
            cmd(f"TYPE {arg}")
        elif op == "wait":
            time.sleep(int(arg) / 1000)
        elif op == "shot":
            grab(SHOTS / arg)
        else:
            sys.exit(f"未知动作 {op}")
    time.sleep(0.8)
    grab(SHOTS / sys.argv[1])
    TMP.unlink(missing_ok=True)


with s:
    main()
