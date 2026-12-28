"""读取串口输出若干秒并打印；可用 --send 先发一行文本（不带则只读）。
用法: serial_tail.py [--port COM6] [--seconds 10] [--send "help"]"""
import argparse
import time

import serial

ap = argparse.ArgumentParser()
ap.add_argument("--port", default="COM6")
ap.add_argument("--seconds", type=float, default=10)
ap.add_argument("--send", default=None)
a = ap.parse_args()

s = serial.Serial()
s.port, s.baudrate, s.timeout = a.port, 115200, 0.2
s.dtr = s.rts = False  # 避免自动复位电路把板子按在复位状态
s.open()
with s:
    if a.send is not None:
        time.sleep(0.5)
        s.write((a.send + "\r\n").encode())
    end = time.time() + a.seconds
    while time.time() < end:
        line = s.readline()
        if line:
            print(line.decode("utf-8", "replace").rstrip(), flush=True)
