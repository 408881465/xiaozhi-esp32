# DF-K10 拍照过曝排查记录（GC2145 / esp_cam_sensor）

> 记录时间：2026-12-09
> 硬件：DFRobot DF-K10（ESP32-S3 + GC2145 DVP 摄像头，8MB PSRAM，16MB Flash）
> 现象关键词：拍照大面积惨白、LLM 描述"过曝"、旧固件（2025-09）正常

---

## TL;DR

**根因**：新版相机栈（`esp_video` + `esp_cam_sensor`）里 GC2145 的 AEC（自动曝光）
使能位是开的，但**闭环实际不动作**，图像亮度一直停在参数表的初始曝光值
`0x0462`(1122)，该值对室内场景偏亮约 3 倍。

**修复**：关闭 AEC（`0xb6=0x00`）+ 手动把曝光降到 `0x0176`(374，出厂值的 1/3)。

**效果**：`mean` 232→115，削顶率 67%→5.4%，直方图从"97% 挤在最亮档"变成全动态范围均匀分布。

---

## 1. 现象

- 对小智说"拍个照片看看"，LCD 预览和上传给视觉模型的图片都大面积发白。
- 云端模型反馈："大部分地方都过曝成白色了，只能隐约看到键盘和鼠标的轮廓"。
- 换第二块 DF-K10 开发板，同样过曝 → 与摄像头模组个体差异无关。

## 2. 关键背景

| 时间 | 相机栈 | 拍照效果 |
|---|---|---|
| 2025-09 之前 | `espressif/esp32-camera`（自带 GC2145 参数表） | **正常** |
| 2026-12 当前 | `espressif/esp_video` + `espressif/esp_cam_sensor` | 严重过曝 |

两块固件都是 RGB565 / 640×480，差别在驱动与寄存器表。

---

## 3. 排查过程：六个假设，五个被否证

| # | 假设 | 做法 | 结果 | 结论 |
|---|---|---|---|---|
| 1 | 模组个体偏亮 | 换另一块 DF-K10 测 | 同样过曝 | ❌ 否证 |
| 2 | 字节序 / 格式解释错 | 统计 R/G/B 分通道均值 | 229/223/216，三通道均衡且有结构 | ❌ 否证（不是噪声，是真实的亮画面） |
| 3 | AE 目标值偏高 | 改 `0x13`: 0x40 → 0x30 → 0x22（三轮） | mean 几乎不变 | ❌ 否证；**说明 AE 输出不随目标变化** |
| 4 | AE 收敛来不及 | 取帧前丢 14 帧（0.9s） | 235 / 70.8%，无改善 | ❌ 否证 |
| 5 | AE 测光窗口偏小（新表窗口只有旧表 1/2） | 追加覆盖写入，把 `0xec~0xef`、p1 `0x02~0x08` 恢复成旧表值 | 232→223，削顶 67%→59% | ⚠️ 有影响但非根因 |
| 6 | AEC 完全没闭环 | **关 AEC（`0xb6=0x00`）+ 曝光 1/3** | mean 115、削顶 5.4% | ✅ **命中** |

第 5 步的数据至为关键：窗口错配确实让亮度掉了一点，但幅度远小于 3 倍，
说明"测光区域偏暗导致补偿过度"不足以解释现象。

第 6 步是判据实验：**曝光寄存器本身完全能控制亮度**（给对值画面就正常），
说明执行机构没坏，坏的是控制环路。

---

## 4. 根因分析

```
AEC 使能位 0xb6 = 0x01（写着"开"）
        ↓
但闭环不动作：改目标值 0x13 三轮无响应，是最直接的证明
        ↓
曝光停在参数表初始值 0x0462 = 1122 行
        ↓
该值对室内照明偏亮约 3 倍 → 大面积削顶
```

旧固件为什么正常：`esp32-camera` 的 AEC 能把曝光自动降下来，所以同一张表也出好图。

**证据边界（必须说清）**：能证明的是"AEC 行为上没生效"，但它在驱动内部**为什么**
不生效（寄存器表与 windowing 模式不匹配？esp_video 没触发 AE 更新节拍？）
尚属推断。要坐实需读 AEC 的 luma 反馈寄存器（`0xef`，只读）观察其是否跳动。

---

## 5. 修复步骤

```bash
cd /Users/tom/xiaozhi-server/xiaozhi-esp32-me

# 1) 曝光降到出厂 1/3（脚本自带备份与 --check/--restore）
python3 scripts/patch_gc2145_exposure.py --exposure 0x0176

# 2) 关闭 AEC（在参数表末尾追加一行覆盖写入）
#    参数表是"顺序执行、后写覆盖"，追加在 `};` 之前即最后生效
#    {0xb6, 0x00}, // [TEST] AEC off -> fixed exposure

# 3) 编译 + 烧写（只刷 app 分区，保住 NVS 里的 WiFi 配置）
python3 scripts/build.py dfrobot/df-k10 --name df-k10 --language zh-CN
esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX -b 460800 \
        write-flash 0x20000 build/xiaozhi.bin
```

涉及的寄存器（GC2145，page 0）：

| 寄存器 | 出厂值 | 修复值 | 含义 |
|---|---|---|---|
| `0x03/0x04` | `0x04/0x62` (1122) | `0x01/0x76` (374) | 曝光时间 |
| `0xb6` [0] | `0x01` | `0x00` | AEC 使能 |

**验证数据**（同场景、同板）：

| 指标 | 修复前 | 修复后 |
|---|---|---|
| mean | 232 ~ 247 | **115** |
| 削顶率（≥250） | 67% ~ 84% | **5.4%** |
| 过暗率（<32） | 0% | 19.3% |
| 直方图（8 桶，暗→亮） | 0/95/158/…/17384 | **3710/2984/2186/1392/1446/3324/2741/1417** |

---

## 6. 怎么量化验证（不要靠肉眼判断"白不白"）

在 `main/boards/common/esp_video.cc` 的 `EspVideo::Capture()` 里，帧拷入
`frame_` 之后加一段统计（RGB565，每 16 像素采一个）：

```cpp
const uint16_t* px = (const uint16_t*)frame_.data;
size_t total = (size_t)frame_.width * frame_.height;
uint64_t sum = 0; uint32_t cnt = 0, sat = 0, dark = 0; uint32_t hist[8] = {0};
for (size_t i = 0; i < total; i += 16) {
    uint16_t p = px[i];
    int r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
    int y = (77 * (r << 3) + 150 * (g << 2) + 29 * (b << 3)) >> 8;
    sum += y; cnt++;
    if (y >= 250) sat++;
    if (y <  32) dark++;
    hist[y >> 5]++;
}
ESP_LOGW(TAG, "EXPO mean=%d sat=%.1f%% dark=%.1f%% hist=%u/%u/%u/%u/%u/%u/%u/%u", ...);
```

判读标准：

| mean | 削顶 sat | 判断 |
|---|---|---|
| > 200 | > 40% | 严重过曝 |
| 100 ~ 150 | < 10% | 正常 |
| < 60 | 暗部 > 40% | 欠曝，曝光调回去 |

---

## 7. 踩过的坑（重要）

1. **`managed_components` 不受 git 跟踪**
   组件在 `idf.py build` 时下载，重新下载就还原成原厂表。修复不会随仓库走，
   换机器/重装组件后必须重跑 `patch_gc2145_exposure.py`。这也是为什么把修复
   做成脚本而不是手改。

2. **改长寄存器表用"首个出现位置"定位会截断文件（真实事故）**
   `0x21, 0x14` 这类寄存器在表中多次出现（ASDE 区块也有）。用
   `text.index("{0x21, 0x14}")` 配 `rindex("};")` 做还原，把 19243 字节的头文件
   截断成 7542 字节，gamma/SDE 整段丢失。**正确做法**：整块字符串精确替换，
   或用 `rpartition("};")` 只在文件真正的末尾插入，并加内容校验拒绝执行。

3. **串口残留进程会导致烧写"静默失败"**
   监听脚本被 kill 后子进程仍占着 `/dev/cu.usbmodem1201`，esptool 只输出
   `Hard resetting via RTS pin...`，没有 `Wrote ... bytes` 和
   `Hash of data verified`。**烧写后必须核对这两行**；怀疑被占用用
   `lsof -t /dev/cu.usbmodem1201` 查。

4. **开机阶段强行取帧得到的是纯色空帧**
   在 `Initialize()` 里加定时任务调 `Capture()`，拿到的是全 `0x0000` 或全
   `0xFFBF` 的帧（每个像素相同），据此判断曝光会得出完全错误的结论。
   只在真实拍照路径（`self.camera.take_photo`）里采样。

5. **整片烧写会清掉 NVS**
   `merged-binary.bin` 从 `0x0` 连续覆盖，包含 `0x9000` NVS 区域的 `0xFF`
   填充 → WiFi 配置与自定义 OTA 地址全丢。日常只刷 `0x20000 build/xiaozhi.bin`。
   完整分区表（16MB）：`0x0` bootloader / `0x8000` 分区表 / `0xd000` ota_data /
   `0x9000` NVS(0x4000) / `0x20000` app / `0x800000` assets(8M)。

---

## 8. 回滚

```bash
python3 scripts/patch_gc2145_exposure.py --restore   # 曝光回 0x0462
# AEC 恢复：删掉参数表末尾的 {0xb6, 0x00} 那一行
python3 scripts/build.py dfrobot/df-k10 --language zh-CN
```

备份文件：`gc2145_..._windowing.h.bak-exposure`、`.bak-aecwin`（同目录）。

---

## 9. 后续可做

- [ ] 亮度是否合适待主观确认；偏暗可试 `0x0231`（1/2）或 `0x01C2`（0.45）
- [ ] 固定曝光在暗环境会欠曝，可做"室内/暗光"两档，用 `settings` 持久化 + 语音切换
- [ ] 坐实 AEC 失效原因：读 `0xef`（AEC luma，只读）观察是否随光照变化
- [ ] 给上游提 issue：`esp_cam_sensor` 的 GC2145 windowing 表下 AEC 不生效，
      同一颗传感器在 `esp32-camera` 栈下正常

## 10. 待上游确认的问题（issue 草案）

> **标题**：GC2145 DVP RGB565 (df-k10) overexposed — AEC enabled but not converging
>
> **现象**：`CONFIG_CAMERA_GC2145_AUTO_DETECT_DVP_INTERFACE_SENSOR=y`，
> 使用 `gc2145_dvp_8bit_20Minput_640x480_rgb565_be_15fps_windowing.h` 参数表，
> 室内场景拍照 mean≈232/255、67% 像素削顶到 255。
>
> **对比**：同一颗传感器在 `espressif/esp32-camera` 栈下同一场景正常（mean≈115）。
>
> **已验证**：`0xb6` [0] AEC en = 1；修改 `0x13`（AEC Y target）0x40→0x30→0x22
> 画面亮度无变化，说明 AE 闭环未实际调节；关闭 AEC 并手动设
> `0x03/0x04 = 0x0176` 后画面正常，说明曝光寄存器可控。
>
> **疑问**：windowing 表下 AEC 是否需要额外的触发/同步？`0xec~0xef` 与
> `0x01~0x08` 的窗口坐标是否与 windowing 输出不匹配？
