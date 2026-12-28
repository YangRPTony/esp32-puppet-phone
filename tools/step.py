"""发一组串口指令，等画面更新后抓一张镜像图。
用法: step.py 图片名.jpg "KEY cmd+space" "TYPE hello" "WAIT 1000" "SHOT mid.jpg"
WAIT 为毫秒，在本机等待；SHOT 立即抓一张。"""
import os
import subprocess
import sys
import time
from pathlib import Path

import serial

SHOTS = Path(os.environ.get("PHONE_SHOTS", Path.home() / "esp32-phone-shots"))
sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)


def shot(name):
    return subprocess.call([sys.executable, str(Path(__file__).with_name("grab_window.py")), str(SHOTS / name)])


SHOTS.mkdir(parents=True, exist_ok=True)
s = serial.Serial()
s.port, s.baudrate, s.timeout = os.environ.get("PHONE_PORT", "COM5"), 115200, 5
s.dtr = s.rts = False
s.open()
with s:
    for c in sys.argv[2:]:
        if c.startswith("WAIT "):
            time.sleep(int(c[5:]) / 1000)
            continue
        if c.startswith("SHOT "):
            shot(c[5:])
            continue
        s.write((c + "\n").encode())
        reply = s.readline().decode("utf-8", "replace").strip()
        print(f"{c} -> {reply or '(无回复)'}")
        if not reply.startswith("OK"):
            sys.exit(1)
    time.sleep(1.5)
sys.exit(shot(sys.argv[1]))
