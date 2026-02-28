# ESP32-C6 AI Companion

基于 ESP32-C6 的 AI 助手连接前端，后端服务器实现语音对话功能。

## 硬件配置

- **开发板**: ESP32-C6
- **显示屏**: 1.69" ST7789 LCD (240x280)
- **触控**: CST816S
- **音频**: ES8311 (I2S)

### GPIO 引脚分配

| 功能 | GPIO |
|------|------|
| LCD SCLK | 1 |
| LCD MOSI | 2 |
| LCD DC | 3 |
| LCD RST | 4 |
| LCD CS | 5 |
| LCD BL | 6 |
| Touch SCL | 7 |
| Touch SDA | 8 |
| Touch INT | 11 |
| I2S MCK | 19 |
| I2S SCK | 20 |
| I2S WS | 21 |
| I2S SD | 22 |
| I2S SDO | 23 |

## 环境准备

### 1. 安装 ESP-IDF

```bash
# 克隆 ESP-IDF
git clone -b v5.5.3 --recursive https://github.com/espressif/esp-idf.git ~/esp-idf

# 安装依赖
cd ~/esp-idf
./install.sh riscv32-esp-elf

# 激活环境
. ~/esp-idf/export.sh
```

或者通过eim安装 https://dl.espressif.cn/dl/eim/

```bash
# macos
source /Users/jacelau/.espressif/v5.5.3/esp-idf/export.sh
```

### 2. 打开本项目

## 配置

编辑 `main/main.c` 中的默认配置：

```c
#define CONFIG_WIFI_SSID     "你的WiFi名称"
#define CONFIG_WIFI_PASS     "你的WiFi密码"
#define CONFIG_SERVER_HOST   "192.168.1.100"
#define CONFIG_SERVER_PORT   9090
```

## 编译

```bash
cd ~/projects/ai-companion

# 清理并重新配置
idf.py fullclean
idf.py reconfigure

# 编译
idf.py build
```

编译成功输出：

```
ai-companion.bin binary size 0x1335e0 bytes. Smallest app partition is 0x1a9000 bytes. 0x75a20 bytes (28%) free.

Project build complete. To flash, run:
 idf.py flash
```

## 烧写

### 1. 查找串口

```bash
# Linux/Mac 查看串口设备
ls -la /dev/cu.*
# 或
ls -la /dev/ttyUSB*
```

常见串口：
- Linux: `/dev/ttyUSB0`
- macOS: `/dev/cu.usbserial-xxx` 或 `/dev/cu.usbmodemxxx`

### 2. 烧写到设备

```bash
# 替换为你的串口设备
idf.py -p /dev/cu.usbmodem11201 flash
```

或手动指定串口：

```bash
idf.py -p /dev/ttyUSB0 flash
```

### 3. 查看日志

烧写完成后查看串口输出：

```bash
idf.py -p /dev/cu.usbmodem11201 monitor
```

或使用 screen：

```bash
screen /dev/cu.usbmodem11201 115200
```

## 功能说明

### 界面特性

- **多会话管理**: 最多支持 4 个会话
- **消息显示**: 用户消息 (蓝色) 和 AI 消息 (灰色) 气泡显示
- **任务进度**: 6 阶段进度显示 (分析中→规划中→执行中→等待结果→总结中→完成)
- **录音按钮**: 按住说话

### 会话管理

- 左右滑动切换会话
- 点击底部 "+" 创建新会话

### 通信协议

- HTTP: 发送录音数据到后端
- WebSocket: 接收任务进度实时更新
- 后端地址: `http://[SERVER_HOST]:[SERVER_PORT]`

## 常见问题

### 1. 串口不存在

```bash
# 检查设备是否连接
ls -la /dev/cu.*

# 可能需要安装驱动 (CH340/CH341)
```

### 2. 编译失败 - 内存不足

如果出现 SRAM 溢出错误，可能需要：
- 减少 `MAX_SESSIONS` 和 `MAX_MESSAGES` 数量
- 禁用不必要的组件

### 3. WiFi 连接失败

检查：
- SSID 和密码是否正确
- WiFi 2.4GHz 是否可用 (ESP32-C6 仅支持 2.4GHz)

### 4. If port 9090 is in use:
```bash
lsof -ti :9090 | xargs kill -9
# or
fuser -k 9090/tcp
```

## 项目结构

```
ai-companion/
├── CMakeLists.txt              # 项目构建文件
├── sdkconfig                   # ESP-IDF 配置
├── main/
│   ├── CMakeLists.txt
│   ├── Kconfig                 # menuconfig 配置
│   ├── main.c                  # 主程序
│   └── idf_component.yml       # 组件依赖
├── components/
│   └── esp_bsp/               # BSP 驱动
│       ├── bsp_display.c/h    # LCD 驱动
│       ├── bsp_touch.c/h      # 触控驱动
│       ├── bsp_es8311.c/h     # 音频驱动
│       └── ...
└── mock_server/
    └── server.py              # 模拟后端服务器
```

## 后端服务器

项目包含一个模拟 WebSocket 服务器用于测试：

```bash
cd mock_server
python3 server.py
```

服务器会监听端口 9090，模拟 AI 对话响应。

## 后续工作

- [ ] 实现真正的 HTTP/WebSocket 客户端
- [ ] 音频录制与传输
- [ ] 优化 UI 交互
