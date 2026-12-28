"""抓取 UxPlay 镜像窗口的画面，被其他窗口挡住也能抓（最小化不行）。
用法: grab_window.py 输出.jpg [最长边像素，默认 900]"""
import ctypes
import sys
from ctypes import wintypes

import cv2
import numpy as np

u, g = ctypes.windll.user32, ctypes.windll.gdi32
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
for f in (u.FindWindowW, u.GetDC, g.CreateCompatibleDC, g.CreateCompatibleBitmap, g.SelectObject):
    f.restype = ctypes.c_void_p
u.GetDC.argtypes = u.IsIconic.argtypes = g.CreateCompatibleDC.argtypes = g.DeleteDC.argtypes = g.DeleteObject.argtypes = [ctypes.c_void_p]
u.GetClientRect.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
u.ReleaseDC.argtypes = g.SelectObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
g.CreateCompatibleBitmap.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
u.PrintWindow.argtypes = [ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
g.GetBitmapBits.argtypes = [ctypes.c_void_p, wintypes.LONG, ctypes.c_void_p]

hwnd = u.FindWindowW(None, "AirPlay Video Stream")
if not hwnd or u.IsIconic(hwnd):
    sys.exit("找不到镜像窗口，或窗口已最小化")
r = wintypes.RECT()
u.GetClientRect(hwnd, ctypes.byref(r))
w, h = r.right, r.bottom
wdc = u.GetDC(hwnd)
mdc = g.CreateCompatibleDC(wdc)
bmp = g.CreateCompatibleBitmap(wdc, w, h)
g.SelectObject(mdc, bmp)
ok = u.PrintWindow(hwnd, mdc, 3)  # PW_CLIENTONLY | PW_RENDERFULLCONTENT
buf = np.empty((h, w, 4), np.uint8)
g.GetBitmapBits(bmp, buf.nbytes, buf.ctypes.data)
g.DeleteDC(mdc)
g.DeleteObject(bmp)
u.ReleaseDC(hwnd, wdc)
if not ok:
    sys.exit("PrintWindow 失败")
img = buf[:, :, :3]
s = min(1.0, (int(sys.argv[2]) if len(sys.argv) > 2 else 900) / max(w, h))
out = cv2.resize(img, None, fx=s, fy=s, interpolation=cv2.INTER_AREA)
cv2.imencode(".jpg", out, [cv2.IMWRITE_JPEG_QUALITY, 80])[1].tofile(sys.argv[1])
print(f"client={w}x{h} saved={out.shape[1]}x{out.shape[0]} mean={img.mean():.1f} std={img.std():.1f}")
