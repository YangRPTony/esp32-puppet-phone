"""等镜像画面发生明显变化并稳定下来。用法: wait_change.py [最长秒数，默认 90]；变化返回 0，超时返回 1"""
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import cv2
import numpy as np

tmp = Path(tempfile.gettempdir()) / "phone_wait.jpg"
grab = [sys.executable, str(Path(__file__).with_name("grab_window.py")), str(tmp), "300"]


def frame():
    if subprocess.run(grab, capture_output=True).returncode:
        return None
    return cv2.imdecode(np.fromfile(tmp, np.uint8), 0).astype(np.int16)


def differs(a, b):
    return a is None or b is None or a.shape != b.shape or np.abs(a - b).mean() > 3


first = last = frame()
end = time.time() + float(sys.argv[1] if len(sys.argv) > 1 else 90)
changed = False
while time.time() < end:
    time.sleep(1.5)
    now = frame()
    changed = changed or differs(first, now)
    if changed and now is not None and not differs(last, now):
        print("changed")
        tmp.unlink(missing_ok=True)
        sys.exit(0)
    last = now
print("no change")
tmp.unlink(missing_ok=True)
sys.exit(1)
