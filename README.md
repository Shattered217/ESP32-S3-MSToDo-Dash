## ESP32-S3 MSToDo Dash

[![Platform](https://img.shields.io/badge/Platform-ESP32--S3-blue)](#) [![Framework](https://img.shields.io/badge/Framework-ESP--IDF%206.0-green)](#) [![UI](https://img.shields.io/badge/UI-LVGL%208.3-purple)](#) [![Backend](https://img.shields.io/badge/Backend-Bridge%20%28HTTP%20%2F%20MQTT%29-orange)](#)

一个基于 **ESP32-S3 + LVGL** 的待办显示面板。设备端不直接访问 Microsoft Graph，不处理 token；只负责：

- 接收 Bridge 下发的任务快照并渲染
- 用户点击后发送 `set_completed` 命令给 Bridge

当前对接后端为 [`MicrosoftToDo-Telegram-AIBot` 的 `claw-next-esp32` 分支](https://github.com/Shattered217/MicrosoftToDo-Telegram-AIBot/tree/claw-next-esp32)。

### 实物展示

![实物展示](https://github.com/user-attachments/assets/11a68bc5-abc1-45bf-9296-c2306b532e7d)

---

### 功能特点

- **双连接模式**
  - HTTP（LAN）：ESP32 主动轮询 Bridge 拉取快照
  - MQTT（WAN）：ESP32 订阅 `tasks`，发布 `cmd`
- **任务展示**
  - 最多显示 `MAX_TODOS = 6` 条
  - 根据完成状态显示不同样式
  - 时间标签支持日期/日期时间
- **交互体验**
  - 短按：完成状态切换（乐观更新，失败自动回退）
  - 长按：弹窗显示 `note`（任务简介）
  - 顶栏点击：触发手动刷新
- **系统能力**
  - WiFi 连接管理 + SNTP 对时
  - HTTP 轮询与 MQTT 订阅均支持断线恢复

---

### 架构说明

- **ESP32 设备**
  - 只渲染快照，不持有 Microsoft 账号凭据
  - 发送用户操作命令给 Bridge
- **Bridge 服务（`claw-next-esp32`）**
  - 负责对接 Microsoft To Do / Graph
  - 提供 HTTP API 与 MQTT Topic
  - 可执行 `set_completed` 并回传新快照

---

### 快照与命令协议

当前固件使用如下字段（已与项目代码一致）：

#### Snapshot（Bridge -> ESP32）

```json
{
  "device_id": "esp32-1",
  "tasks": [
    {
      "task_id": "AQMkADAw...",
      "list_id": "AQMkADAw...",
      "title": "测试任务",
      "status": "notStarted",
      "due": "2026-03-18",
      "reminder": "2026-03-18 18:00",
      "note": "任务简介（可选）"
    }
  ],
  "timestamp": "2026-03-18T08:24:53+08:00"
}
```

#### Command（ESP32 -> Bridge）

```json
{
  "op": "set_completed",
  "task_id": "AQMkADAw...",
  "list_id": "AQMkADAw...",
  "completed": true
}
```

---

### 传输模式

#### HTTP 模式（推荐局域网）

- 快照拉取：`GET <BRIDGE_URL>/api/snapshot?device_id=<id>&limit=6`
- 命令发送：`POST <BRIDGE_URL>/api/cmd`
- 刷新策略：启动后立即拉取 + 按间隔自动拉取 + 顶栏手动触发

#### MQTT 模式（推荐异地/WAN）

- 订阅快照：`mstodo/<device_id>/tasks`
- 发布命令：`mstodo/<device_id>/cmd`
- 可选 ACK：`mstodo/<device_id>/ack`

---

### 目录结构（核心）

- `main/main.c`：应用入口、模式选择、主循环
- `main/todo_ui.c` / `main/todo_ui.h`：LVGL 页面与交互逻辑
- `main/todo_client.c` / `main/todo_client.h`：后端抽象、快照投递
- `main/todo_backend_http.c` / `main/todo_backend_http.h`：HTTP 轮询与 cmd
- `main/todo_backend_mqtt.c` / `main/todo_backend_mqtt.h`：MQTT 订阅与 cmd
- `main/todo_snapshot_parser.c` / `main/todo_snapshot_parser.h`：快照字段解析
- `main/lvgl_driver.*`、`main/lcd_driver.*`、`main/touch_driver.*`：显示与触摸驱动

---

### 硬件需求

- 微雪电子 2.8 寸 ESP32-S3 屏幕套件（240x320 LCD + 电容触摸）

---

### 软件环境

- ESP-IDF `v6.0`（本工程按 v6 API 适配）
- Python 3.8+（仅用于 Bridge 侧）
- UV（Bridge 侧依赖管理，推荐）

---

### Bridge 项目与分支

请使用以下仓库分支作为服务端：

- [`Shattered217/MicrosoftToDo-Telegram-AIBot` `claw-next-esp32`](https://github.com/Shattered217/MicrosoftToDo-Telegram-AIBot/tree/claw-next-esp32)

---

### ESP32 端配置

运行：

```bash
idf.py menuconfig
```

进入 `Component config -> TODO App Configuration` 配置下列项：

| 配置项 | 说明 |
| --- | --- |
| `Connection Mode` | 选择 `HTTP` 或 `MQTT` |
| `WiFi SSID` | 无线网络名称 |
| `WiFi Password` | 无线网络密码 |
| `Device ID` | 设备唯一标识，两种模式都需要 |
| `Bridge Base URL` | HTTP 模式下 Bridge 根地址（如 `http://192.168.1.10:7070`） |
| `HTTP Auto-refresh Interval (seconds)` | HTTP 自动拉取间隔 |
| `MQTT Broker URI` | MQTT 模式下 broker 地址（如 `mqtt://192.168.1.10:1883`） |
| `MQTT Username` | MQTT 用户名（可空） |
| `MQTT Password` | MQTT 密码（可空） |

---

### 构建与烧录

```bash
idf.py build
idf.py -p <PORT> flash monitor
```

---

### 说明

如果这个项目对你有帮助，欢迎 Star / Issue / PR，一起把 ESP32-S3 待办面板做得更稳更好用。
