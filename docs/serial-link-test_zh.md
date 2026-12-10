# DF-K10 ↔ 掌控板 串口桥实测报告

> 日期：2026-12-10 · 硬件：DF-K10（ESP32-S3） + 掌控板（ESP32，mPython）
> 固件：DF-K10 `feature/serial-bridge` commit `ad4d570`；掌控板 mPython v2.6.0 release

## 1. 接线（已验证）

| 掌控板 | 方向 | DF-K10 |
|---|---|---|
| P16（GPIO5，TX） | → | P1（GPIO2，RX） |
| P6（GPIO16，RX） | ← | P0（GPIO1，TX） |
| GND | — | GND |

DF-K10 板子丝印 P0/P1 = 固件里的 GPIO1/GPIO2（115200 8N1）。
掌控板的 `P<n>` 不等于 GPIO 号：P6=GPIO16、P16=GPIO5；P17 不存在。

## 2. 链路验证结果

| # | 链路 | 结果 |
|---|---|---|
| 1 | 掌控板 → DF-K10 文本 prompt | ✅ 56B 完整到达，进入 LLM 链路，小智播报 |
| 2 | 179B manifest 分两次接收（128+51） | ✅ 行重组正确，工具注册成功 |
| 3 | DF-K10 → 掌控板 manifest_ack | ✅ `status=ok count=1` |
| 4 | 显式工具名 → tool_call → cmd 下发 | ✅ 收到 v1 `cmd` 帧，小智播报确认 |
| 5 | 自然语言 + 强化 label → 工具选择 | ❌ 仍选中内置 `control_devices`，无 `cmd` 下发 |

## 3. 关键发现

**a. 双向串口通讯完全正常**，包括跨多次 `uart_read_bytes` 的 JSON 行重组。

**b. manifest 机制工作正常**：`manifest applied 0 error`、`MCP: Add tool`、`tools synced`、ack 回传，全部符合设计。

**c. 工具选择是真实瓶颈**。同一个工具 `self.led.set_brightness`：

| Prompt | label | 结果 |
|---|---|---|
| `call self.led.set_brightness with level=3` | `led set_brightness`（旧） | ✅ 命中，下发 cmd |
| `set led brightness to 3` | `led set_brightness`（旧） | ❌ 走内置 Hass 工具 |
| `set led brightness to 5` | `设置RGB灯带亮度，范围0到8`（新） | ❌ 走内置 `control_devices` |

**结论**：只改 manifest 的 label（方案 1）**不足以**让 LLM 在自然语言下优先选择动态注册的工具。内置的 Home Assistant / `control_devices` 工具在语义匹配上更强势。

## 4. 建议的后续方向

| 优先级 | 方案 | 做法 |
|---|---|---|
| 高 | **提示词侧偏好** | 在设备 system prompt 加："控制用户设备时，优先调用 `self.*` 工具，不要使用内置智能家居工具" |
| 高 | **工具命名语义化** | manifest 的 device/action 直接生成更明确的工具名，如 `self.set_rgb_brightness` |
| 中 | 协议加 `description` 长描述 | 替代目前只有短 label 的做法（需改协议 + 代码） |
| 中 | 冲突检测 | DF-K10 检测到 `control_devices` 等内置工具命中时，提示用户明确指定 |

## 5. 已交付资产

- `scripts/mpython_bridge_min.py`：掌控板最小处理器，已写入设备 `main.py`
  - 上电自动上报 manifest（seq=2，中文 label）
  - 响应 `manifest_req`
  - 收到 `cmd` → 点亮 3 颗板载 RGB（亮度按 level 0~8 映射）→ 回 `ack`
- `docs/serial-bridge-v1-protocol_zh.md`：协议规格 + 实现状态
- `docs/camera-overexposure-gc2145_zh.md`：此前的相机过曝排查记录

## 6. 备注

- MicroPython REPL 手工发 JSON 必须写成 `m=b'{...}\n'`，否则 `true` 被当成变量名
- 重发 manifest 时 `seq` 必须递增，否则被 DF-K10 按幂等规则忽略
- 掌控板 v2.2.0 固件无法初始化此板 OLED（ENODEV），需用 v2.6.0
