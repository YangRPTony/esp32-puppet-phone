# ESP32 提线手机

用一块 ESP32-S3 假扮蓝牙键盘和鼠标，让电脑（或电脑上的 AI）操作 iPhone。手机不用越狱，也不用装 App。

```
iPhone ──屏幕镜像──▶ 电脑截图 ──▶ 你的脚本 / AI
   ▲                                   │ 串口指令
   └────────蓝牙键盘鼠标──── ESP32-S3 ◀─┘
```

## 现在能做什么

已在一台 iPhone 和一块 ESP32-S3 N16R8 开发板上实测：

- 打字、快捷键（如 `cmd+space` 打开搜索）、回车启动 App
- 移动指针、点击、滚动；按镜像画面自动校正指针位置，误差约 2 像素
- 板子重启后，手机约 3 秒内自动重连

还没做或没测好：

- 拖动和媒体键没有完整测试
- 屏幕镜像偶尔会中途断开，原因未查明，需要在手机上重新连接
- 仓库里只有控制工具，没有自动完成任务的 AI 主程序

## 需要准备

- ESP32-S3 开发板（Flash 至少 8MB），**接 UART 串口那个 USB 口**，固件只听 UART0
- Windows 10 / 11、Python 3.12
- [arduino-cli](https://arduino.github.io/arduino-cli/) 和 `esp32:esp32` 核心 3.3.12
- 能把 iPhone 画面镜像到电脑的软件，本项目用的是 [uxplay-windows](https://github.com/leapbtw/uxplay-windows)

## 使用步骤

### 1. 编译和烧录

烧录会覆盖板子上原来的程序，需要保留的话先备份。把 `COM5` 换成你的串口号。

```powershell
arduino-cli compile --fqbn "esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB" --library firmware\libraries\BLE --output-dir firmware\build firmware\puppet_hid
arduino-cli upload --fqbn "esp32:esp32:esp32s3:FlashSize=8M,PartitionScheme=default_8MB" --input-dir firmware\build -p COM5 firmware\puppet_hid
```

**一定要带 `--library firmware\libraries\BLE`**，原因见下面的“为什么带了一份 BLE 库”。

### 2. 连接手机

1. iPhone「设置 → 蓝牙」，连接 `ThirdHand Keyboard`。
2. iPhone「设置 → 辅助功能 → 触控 → 辅助触控」，打开它，屏幕上才会出现指针。
3. 用控制中心的「屏幕镜像」连到电脑，出现标题为 `AirPlay Video Stream` 的窗口。窗口可以被挡住，但不能最小化。

### 3. 从电脑控制

```powershell
pip install -r requirements.txt
$env:PHONE_PORT = "COM5"

# 检查板子和蓝牙连接
python tools\serial_cmd.py --port COM5 PING VER STATUS

# 打开搜索、输入文字，最后截一张图
python tools\step.py search.jpg "KEY cmd+space" "WAIT 800" "TYPE settings"

# 点击画面坐标 (200, 400)，再向下滚动
python tools\phone.py result.jpg tap 200 400 scroll 5
```

坐标以截图为准（最长边 900 像素）。截图默认存到用户文件夹下的 `esp32-phone-shots`，可用环境变量 `PHONE_SHOTS` 改位置。

## 串口指令

115200 波特率，一行一条，回复 `OK ...` 或 `ERR ...`。

| 指令 | 作用 |
|---|---|
| `PING` / `VER` / `STATUS` | 测试 / 固件版本 / 蓝牙连接状态 |
| `TYPE 文本` | 打字，只支持英文、数字和符号 |
| `KEY 组合键` | 如 `KEY enter`、`KEY cmd+space` |
| `MEDIA 名称` | `playpause` `next` `prev` `volup` `voldown` `mute` 等 |
| `MOVE dx dy` | 相对移动指针 |
| `CLICK [left\|right\|middle]` | 点击 |
| `DOWN [键]` / `UP [键]` | 按下 / 松开，用于拖动 |
| `WHEEL n` | 滚动 |
| `UNPAIR` | 清除配对信息 |

## 为什么带了一份 BLE 库

`firmware/libraries/BLE` 来自 [arduino-esp32](https://github.com/espressif/arduino-esp32) 3.3.12，改了两处（代码里标了 `Local fix`），没有放它的示例：

1. `BLEService.cpp`：原版会丢掉 UUID 相同的特征。键盘、鼠标、媒体键的报告 UUID 都是 `0x2A4D`，结果只有键盘能注册，一发媒体键板子就崩溃重启。
2. `BLEHIDDevice.cpp`：给 HID 特征加上加密要求。不加的话 iPhone 能连上，但按键没有反应，重启后也不会自动重连。

## 安全提醒

- 只用来控制自己的手机，或得到手机主人同意的手机。
- 密码、验证码、支付和登录请自己动手，不要交给脚本或 AI。
- `phone.py` 默认拒绝点击画面最底部（Y 大于 780），避免误点购物 App 的下单按钮。这只是简单保护，操作前仍要看清画面。
- 截图里有手机隐私，用完记得删，不要上传。

## 许可

本项目自己的代码使用 [MIT](LICENSE) 许可。例外：`firmware/libraries/BLE` 使用 Apache License 2.0，见该目录的 `LICENSE` 和 `NOTICE`。
