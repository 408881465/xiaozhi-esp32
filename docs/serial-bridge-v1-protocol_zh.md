# 串口桥 v1 协议规格（第 1 步：manifest 与注册）

> 状态：草案 v0.9 · 2026-12-10
> 范围：**仅覆盖「能力清单（manifest）上报 + 注册」与承载它的统一信封**。
> 不含：ACK/重试、请求-响应式采样、心跳与安全护栏（后续步骤）。

---

## 0. 约定

| 项 | 约定 |
|---|---|
| 编码 | UTF-8，单行 JSON，`\n` 结尾，禁止裸换行与注释 |
| 单行长度 | **≤ 2048 字节**（含 `\n`）。当前 RX 行缓冲上限 1024，本步需同步提升 |
| 数值 | 整数为十进制；浮点仅用于传感器读数 |
| 时间 | `ts` 为发送方开机毫秒数（uint32，溢出回绕），不要求双方对时 |
| 未知字段 | **必须忽略**，不得因未知字段报错（前向兼容） |
| 未知 `type` | 回 `{"type":"nack","code":"E_UNSUPPORTED"}`，连接不断开 |

---

## 1. Manifest 协议定义

### 1.1 版本与兼容原则

- `v` 为协议版本，当前 `1`。
- 版本只做**加法演进**：新增字段对旧解析器不可见；不删除、不改语义、不改类型。
- 破坏性变更必须提升 `v`；ESP 侧收到高于自支持的 `v` 时：**降级解析**（只看已知字段）并回 `manifest_ack.status = "partial"`。

### 1.2 顶层字段

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `v` | int | ✅ | `=1` | 协议版本 |
| `type` | string | ✅ | `"manifest"` | 消息类型 |
| `id` | uint32 | ✅ | `1..4294967295` | 本次上报的关联键，用于 ack 配对 |
| `ts` | uint32 | ⭕ | — | 发送方毫秒时间戳 |
| `src` | string | ⭕ | `"mcu"` | 发送方；缺省视为 `mcu` |
| `seq` | uint32 | ✅ | 单调递增 | 清单版本号；ESP 侧只接受 ≥ 当前值 |
| `full` | bool | ✅ | — | `true` 全量（替换）；`false` 增量（按 `device.name` 合并） |
| `part` / `parts` | int | ⭕ | `1..parts`，`parts ≤ 8` | 分片；缺省表示单条完整 |
| `model` | string | ⭕ | ≤ 24 字符 | MCU 型号，仅日志 |
| `fw` | string | ⭕ | ≤ 16 字符 | MCU 固件版本，仅日志 |
| `devices` | array | ✅ | `0..8` 个 | 设备列表；`full=true` 时允许为空表示"无任何能力" |

### 1.3 Device

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `name` | string | ✅ | `^[a-z][a-z0-9_]{0,15}$`，列表内唯一 | 设备标识，进入 MCP 工具名 |
| `label` | string | ⭕ | ≤ 16 字符 | 人类可读名，如 `"灯带"` |
| `actions` | array | ⭕ | `0..16` 个 | 可执行动作 |
| `sensors` | array | ⭕ | `0..8` 个 | 可读传感器 |

`name` 与 `actions` / `sensors` 同时为空视为无效设备（`E_EMPTY`）。

### 1.4 Action

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `name` | string | ✅ | `^[a-z][a-z0-9_]{0,23}$`，设备内唯一 | 动作标识 |
| `label` | string | ⭕ | ≤ 20 字符 | 供 LLM 参考的描述 |
| `mode` | string | ✅ | `"cmd"` \| `"query"` | `cmd` 有副作用；`query` 只读返回值 |
| `danger` | string | ⭕ | `"normal"`(缺省) \| `"safety"` | `safety` 留给后续二次确认机制 |
| `args` | object | ⭕ | 键 `^[a-z][a-z0-9_]{0,15}$`，≤ 8 个 | 参数规格表 |

### 1.5 ArgSpec

| 字段 | 类型 | 必填 | 约束 |
|---|---|---|---|
| `type` | string | ✅ | `int` \| `float` \| `bool` \| `string` \| `enum` |
| `required` | bool | ⭕ | 缺省 `true` |
| `default` | 同 `type` | ⭕ | 必须落在约束范围内 |
| `min` / `max` | int/float | int/float 必填 | `min ≤ max` |
| `step` | int/float | ⭕ | `> 0` |
| `max_len` | int | string 必填 | `1..64` |
| `values` | array | enum 必填 | `1..16` 项，字符串，互不重复 |
| `unit` | string | ⭕ | ≤ 8 字符，如 `"%"` |

### 1.6 Sensor

| 字段 | 类型 | 必填 | 约束 | 说明 |
|---|---|---|---|---|
| `name` | string | ✅ | `^[a-z][a-z0-9_]{0,15}$`，设备内唯一 | 进入 `self.get_sensor` 的限定名 `<device>.<name>` |
| `label` | string | ⭕ | ≤ 16 字符 | |
| `type` | string | ✅ | `int` \| `float` \| `string` \| `bool` | 值类型 |
| `mode` | string | ✅ | `"periodic"` \| `"event"` \| `"ondemand"` | 决定取值策略 |
| `ttl_ms` | int | periodic 必填 | `100..60000` | 超过则判定为陈旧 |
| `unit` | string | ⭕ | ≤ 8 字符 | |
| `range` | object | ⭕ | `{min,max}` 同 `type` | 越界值视为无效读数 |

`mode` 语义（本步只登记，取值逻辑在后续步骤实现）：

- `periodic`：MCU 定时上报，ESP 缓存，超 `ttl_ms` 标 `stale`
- `event`：仅状态变化时上报，无"当前值"语义
- `ondemand`：必须现问 MCU 才有值

### 1.7 校验规则与错误码

校验分三层，**失败粒度到 device**，不整包拒绝（fail-soft）：

| 层 | 规则 | 失败错误码 |
|---|---|---|
| 包级 | JSON 可解析 | `E_JSON` |
| 包级 | `v` 可识别 | `E_VER` |
| 包级 | 单行 ≤ 2048 字节 | `E_SIZE` |
| 包级 | `devices` ≤ 8 | `E_LIMIT` |
| 包级 | `part`/`parts` 合法且不缺片 | `E_PART` |
| 设备级 | `name` 合法且不重复 | `E_NAME` / `E_DUP` |
| 设备级 | 有 action 或 sensor | `E_EMPTY` |
| 动作级 | `mode` 合法 | `E_MODE` |
| 动作级 | `args` 规格自洽（范围、默认值、枚举） | `E_ARG` |
| 传感器级 | `type`/`mode` 合法；periodic 有 `ttl_ms` | `E_ARG` |
| 全局 | MCP 工具名 `self.<device>.<action>` ≤ 64 字符 | `E_NAME` |

### 1.8 典型示例（完整）

```json
{"v":1,"type":"manifest","id":21,"seq":3,"full":true,"model":"df-k10-mcu","fw":"1.2.0",
 "devices":[
  {"name":"led","label":"灯带",
   "actions":[
    {"name":"set_brightness","label":"设置亮度","mode":"cmd","danger":"normal",
     "args":{"level":{"type":"int","min":0,"max":8,"default":3,"unit":null}}},
    {"name":"set_color","mode":"cmd",
     "args":{"r":{"type":"int","min":0,"max":255},
             "g":{"type":"int","min":0,"max":255},
             "b":{"type":"int","min":0,"max":255}}}
   ]},
  {"name":"climate","label":"环境",
   "sensors":[
    {"name":"temperature","label":"室温","type":"float","mode":"periodic","ttl_ms":2000,"unit":"C","range":{"min":-10,"max":60}},
    {"name":"humidity","label":"湿度","type":"float","mode":"periodic","ttl_ms":2000,"unit":"%","range":{"min":0,"max":100}}
   ]},
  {"name":"garbage","label":"垃圾桶",
   "actions":[
    {"name":"sort","label":"投放分类","mode":"cmd",
     "args":{"category":{"type":"enum","values":["recyclable","kitchen","hazardous","other"]}}}
   ]}
 ]}
```

注册后 LLM 侧可见：

```
self.led.set_brightness        self.led.set_color
self.garbage.sort              self.get_sensor("climate.temperature")
self.get_sensor("climate.humidity")
```

### 1.9 体量与分片

- 单条 ≤ 2048 字节。估算：每 device 约 120~300 字节。
- 超过时按 `part` 分片（`parts` 固定），ESP 收齐后按 `seq` 合并；缺片超时（3s）整包丢弃并请求重发。
- **不建议**为了省字节裁剪 `label`——它是 LLM 选择工具的重要依据。

---

## 2. 注册流程

### 2.1 参与方与职责

| 参与方 | 职责 |
|---|---|
| **MCU** | 持有真实能力；上电/变化时上报 manifest；保证 `seq` 单调递增 |
| **ESP 侧桥（`bridge` 组件）** | 校验、去重、状态机管理、生成 MCP 工具、维护能力表生命周期 |
| **宿主（xiaozhi `main`）** | 提供 MCP 注册入口与工具执行回调；不参与协议解析 |
| **LLM / MCP 客户端** | 通过工具列表感知能力；调用工具 |

### 2.2 触发条件

| 触发 | 方向 | 说明 |
|---|---|---|
| MCU 上电/复位 | MCU → ESP | 主动上报 `full=true`，ESP 尚在启动时会缓存最后一次 |
| ESP 桥初始化完成 | ESP → MCU | 发 `manifest_req`，解决"ESP 比 MCU 晚启动"的时序竞争 |
| MCU 能力变化（插拔模块） | MCU → ESP | 重新上报；`full=false` 仅受影响的 device |
| 心跳发现 `seq` 不一致 | ESP → MCU | 请求 `full=true` 重发（后续步骤实现） |
| ESP 侧工具被禁用/恢复 | ESP 内部 | 不动 manifest，仅切换工具可见性 |

### 2.3 消息序列

```
ESP → MCU   {"v":1,"type":"manifest_req","id":31,"full":true}
MCU → ESP   {"v":1,"type":"manifest","id":21,"seq":3,"full":true,"devices":[...]}
ESP → MCU   {"v":1,"type":"manifest_ack","id":21,"status":"ok","count":3,"errors":[]}
```

应答内容：

| 字段 | 类型 | 说明 |
|---|---|---|
| `id` | uint32 | 对应 manifest 的 `id` |
| `status` | string | `ok` \| `partial` \| `reject` |
| `count` | int | 成功注册的设备数 |
| `errors` | array | `[{device, action/sensor, code, msg}]`，可为空 |

### 2.4 状态流转

```
        ┌──────────────────────────────────────────┐
        ▼                                          │
   INIT ──发 manifest_req(重试3次,间隔1s)──► REQUESTING
                                                  │ 收到 manifest
                                                  ▼
                                            VALIDATING
                                     ┌────────────┴────────────┐
                                全部通过                    部分/失败
                                     ▼                        ▼
                               REGISTERED              DEGRADED(部分注册)
                                     │                        │
                        收到 seq 更大的 manifest     重试耗尽/全失败
                                     │                        ▼
                                     └──────────► 更新/重注册   REJECTED(仅兜底工具)
```

| 状态 | MCP 侧表现 | 退出条件 |
|---|---|---|
| `INIT` | 只有内置工具（如 `self.get_sensor`） | 进入 `REQUESTING` |
| `REQUESTING` | 只有内置工具 | 收到 manifest → `VALIDATING`；3 次超时 → `REJECTED` |
| `VALIDATING` | 只有内置工具（避免暴露半成品） | 校验完成 → `REGISTERED` / `DEGRADED` / `REJECTED` |
| `REGISTERED` | 全量设备工具可见 | `seq` 变化 → 回 `VALIDATING` |
| `DEGRADED` | 仅校验通过的设备可见 | 收到全量清单 → 重走校验 |
| `REJECTED` | 仅内置工具 + 一次性告警日志 | 收到合法 manifest → `VALIDATING` |

**关键约定**：工具注册是**原子替换**——新清单校验通过前，旧工具保持可用；通过后一次性切换，不做逐个增删，避免 LLM 处于"能力列表半更新"状态。

### 2.5 错误处理

| 场景 | 处理 |
|---|---|
| 单设备校验失败 | 跳过该设备，其余注册，回 `status=partial` + `errors[]` |
| 全部设备失败 | `status=reject`，进入 `REJECTED`，保留内置工具 |
| 包级错误（JSON/版本/体积） | `status=reject`，`errors[0].code` 为包级码 |
| `seq` 回退（≤ 当前值） | 静默丢弃并回 `ack status=ok`（幂等，避免重传风暴） |
| 分片缺失 | 3s 后丢弃，回 `status=reject code=E_PART`，由 MCU 重发 |
| 重启 | ESP 重启后能力表清空，必须重新走注册（MCP 工具随进程消失） |

### 2.6 失效与摘除

- MCU 掉线（后续心跳步骤判定）→ 能力表标记 `offline`，工具调用立即返回 `E_OFFLINE`，不阻塞等待。
- 工具从"可见"到"不可见"必须通过 `manifest full=true` 的空 `devices` 显式声明，避免"猜"。

---

## 3. 统一信封调整

### 3.1 字段差异（改造前 → 改造后）

| 概念 | 改造前 | 改造后 | 说明 |
|---|---|---|---|
| 版本 | 无 | `v` | 新增；缺失视为 v0 |
| 发送方 | `tag`（`MCP`/`LedStrip`/`Application`/`MCU`） | `src`（`esp32`/`mcu`） | `tag` 混了"子系统"和"方向"两种语义，拆开 |
| 消息类别 | `type`：`tool_call`/`sensor_update`/`cmd`/`text` | `type`：`cmd`/`req`/`resp`/`telemetry`/`event`/`manifest`/`manifest_req`/`manifest_ack`/`nack` | 收敛为固定枚举 |
| 执行阶段 | `stage`：`exec`/`plan` | `phase`（仅 `cmd`，可选） | 改名以免与 `type` 混淆 |
| 参数 | `params` | `args` | 统一命名 |
| 关联键 | `id` | `id` | 语义扩展为"请求/应答关联键"，uint32 |
| 时间 | `ts` | `ts` | 保留 |
| 业务直呼 | `SendAppMsgWithGarbage(msg, category)` | `event` + `name=assistant_text` + `category` 字段 | 去掉专用函数 |

### 3.2 type 枚举与方向

| type | 方向 | 用途 | 本步是否实现 |
|---|---|---|---|
| `manifest` | MCU → ESP | 能力清单 | ✅ |
| `manifest_req` | ESP → MCU | 请求清单 | ✅ |
| `manifest_ack` | ESP → MCU | 注册结果 | ✅ |
| `nack` | 双向 | 通用拒绝（未知类型/校验失败） | ✅ |
| `telemetry` | MCU → ESP | 周期/事件上报（替代 `sensor_update`） | 结构定义，逻辑后续 |
| `cmd` | ESP → MCU | 动作（替代 `tool_call`） | 结构定义，逻辑后续 |
| `req` / `resp` | 双向 | 按需采样 | 后续步骤 |
| `event` | 双向 | 文本/状态事件 | 结构定义，逻辑后续 |

### 3.3 兼容策略

1. **双解（主策略）**：解码入口先看有无 `v`。
   - 有 `v` → v1 路径
   - 无 `v` → v0 路径：读 `tag`+`type`，映射到内部模型（见 3.4 表），行为与现在一致
2. **v0 映射表**

   | v0 | v1 内部模型 |
   |---|---|
   | `{"tag":"MCU","type":"sensor_update","data":{}}` | `telemetry` |
   | `{"tag":"MCU","type":"cmd|text|chat","text":""}` | `event(name=user_text)` |
   | `{"tag":"MCP","type":"tool_call","stage":"exec"}` | `cmd(phase=exec)` |
   | `{"tag":"MCP","type":"tool_call","stage":"plan"}` | `cmd(phase=plan)` |
   | `{"tag":"LedStrip"|"Application", ...}` | `event(name=<tag 小写>)` |

3. **双发（可选过渡）**：Kconfig `BRIDGE_EMIT_LEGACY=1` 时，ESP 在发 v1 消息后追加一行 v0 格式，供旧版下位机/调试工具使用。默认关闭，v1 稳定后删除。
4. **版本拒绝**：`v > 1` 时按已知字段尽力解析，`manifest_ack.status=partial`；完全无法解析则 `nack(code=E_VER)`。
5. **迁移窗口**：v0 解析保留至 v1 稳定后 2 个版本，届时以编译开关移除。

### 3.4 改造示例

**A. 传感器上报**

```jsonc
// 前
{"tag":"MCU","type":"sensor_update","data":{"temp":26.5,"hum":48}}
// 后
{"v":1,"type":"telemetry","ts":123456,"src":"mcu",
 "data":{"climate.temperature":26.5,"climate.humidity":48}}
```

> 值键改为 `<device>.<sensor>` 全限定，配合 manifest 声明，避免不同设备的 `temp` 撞名。

**B. 动作下发**

```jsonc
// 前
{"ts":10364,"id":1,"tag":"MCP","type":"tool_call","stage":"exec",
 "device":"led_strip","action":"set_brightness","params":{"level":3}}
// 后
{"v":1,"ts":123456,"id":17,"src":"esp32","type":"cmd","phase":"exec",
 "device":"led","action":"set_brightness","args":{"level":3}}
```

**C. 语音文本回传**

```jsonc
// 前
{"ts":9563,"tag":"Application","type":"<<","msg":"这是可回收物"}
// 后
{"v":1,"ts":123456,"src":"esp32","type":"event","name":"assistant_text",
 "text":"这是可回收物","category":"recyclable"}
```

### 3.5 代码层改动点

| 位置 | 现状 | 改造后 |
|---|---|---|
| 发送入口 | `Sendf` / `SendMcpExecWithParams` / `SendAppMsgWithGarbage` 等 7 个专用函数 | 统一为 `SendEnvelope(type, fields...)`，专用函数变成薄封装或删除 |
| 接收入口 | `handle_rx_line_impl_()` 里按 `tag`+`type` 层层 `strcmp` | `ParseEnvelope()` → 按 `type` 分发到 handler 表 |
| 行缓冲 | `line.size() < 1024` | `< 2048`（与 UART rx buffer 一致） |
| 能力表 | 无 | 新增 `CapabilityTable`（device/action/sensor + 状态） |
| MCP 注册 | 板级文件里硬编码 `AddTool` | 由 `CapabilityTable` 驱动动态注册，板级文件删除硬编码 |

### 3.6 验收标准（本步）

1. MCU 发一条合法 manifest → 30s 内 LLM 能看到对应工具，名字与 manifest 一致
2. 发一条含 1 个坏设备的 manifest → 好设备可用，`manifest_ack.status=partial` 且 errors 指向坏设备
3. 发 v0 格式 `sensor_update` → 行为与改造前完全一致（回归不退化）
4. ESP 先启动、MCU 后启动 → `manifest_req` 生效，能力仍能注册成功
5. 单行 2048 字节的 manifest 能完整接收（验证行缓冲改造）

---

## 附录：实现状态（2026-12-10）

已在 `feature/serial-bridge` 实现第 1 步，实机验证通过（UART 回环注入 manifest）。

| 能力 | 状态 | 代码位置 |
|---|---|---|
| v1 信封解析/发送 + v0 双解兼容 | ✅ 已实现并验证 | `serial_bridge.cc` |
| manifest 解析 + 三层校验 + fail-soft + 幂等 | ✅ 已实现并验证 | `capability_table.cc` |
| 能力表 → MCP 工具动态注册（原子替换） | ✅ 已实现并验证 | `capability_mcp.cc` |
| `manifest_req` 重试 3 次 + 超时降级 | ✅ 已实现并验证 | `serial_bridge.cc` |
| 行缓冲 1024 → 2048 | ✅ 已实现 | `serial_bridge.cc` |
| 板级硬编码工具（`get_sensor`/`list_sensors`/`get_env`） | ✅ 已移除，改由能力表统一生成 | `df_k10_board.cc` |
| `telemetry` 上行（含全限定键名） | ✅ 解析已通（v0 `sensor_update` 仍兼容） | `serial_bridge.cc` |
| `cmd` 下行 + ACK + 重试 | ⬜ 未实现（第 2 步） | — |
| `req`/`resp` 按需采样 | ⬜ 未实现（第 3 步） | — |
| 心跳与安全停机 | ⬜ 未实现（第 4 步） | — |

验证记录（回环注入，同一次上电内）：

```
sent manifest_req full=1 ×3 → no manifest received, keep builtin tools only   # 无 MCU 时优雅降级
manifest applied: 2 device(s), 0 error(s)                                     # 合法清单
CapabilityMcp: + self.led.set_brightness (led set_brightness)                 # 动态注册
tools synced: 2 device(s), 1 action tool(s)
manifest_ack: status=ok count=2                                               # 应答回环可解析
manifest applied: 2 device(s), 2 error(s)                                     # 含坏设备（enum 缺 values）
  reject garbage/sort [E_ARG] enum arg needs 1..16 values
manifest_ack: status=partial count=2                                          # fail-soft 生效
RX complete line: {"tag":"MCU","type":"sensor_update",...}                     # v0 兼容
RESULT sensor_read ok=1 value=27.5                                            # 全限定键名可取
```

**注意**：MCU 端尚未实现 manifest。当前设备行为等价于"能力表为空"——`self.get_sensor` 对任意键名放行，与改造前一致，无回归。
