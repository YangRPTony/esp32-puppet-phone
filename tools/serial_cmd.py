"""向 ESP32 固件发送一条或多条串口指令并打印回复。

用法:
  .venv\\Scripts\\python.exe tools\\serial_cmd.py [--port COM6] [--reset] "PING" "VER" "STATUS"
"""
import argparse
import sys
import time

import serial


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM6")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--boot-wait", type=float, default=2.5, help="打开串口后监听启动输出的秒数")
    ap.add_argument("--reply-wait", type=float, default=3.0, help="每条指令等待回复的最长秒数")
    ap.add_argument("--reset", action="store_true", help="先用 RTS 复位板子，以便看到启动日志")
    ap.add_argument("cmds", nargs="*")
    a = ap.parse_args()

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")

    # 打开前先释放 DTR/RTS，否则自动复位电路可能把板子按在复位或下载模式
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, a.baud, 0.2
    s.dtr = False
    s.rts = False
    with s:
        s.open() if not s.is_open else None
        if a.reset:
            s.rts = True
            time.sleep(0.1)
            s.rts = False
        time.sleep(a.boot_wait)
        boot = s.read_all().decode("utf-8", "replace").strip()
        if boot:
            print("[boot]", boot.replace("\r", "").replace("\n", " | "))
        for c in a.cmds:
            s.write((c + "\n").encode("utf-8"))
            s.flush()
            deadline = time.time() + a.reply_wait
            line = ""
            while time.time() < deadline:
                line = s.readline().decode("utf-8", "replace").strip()
                if line:
                    break
            print(f"> {c}\n< {line or '(无回复)'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
