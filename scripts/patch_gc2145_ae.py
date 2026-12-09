#!/usr/bin/env python3
"""
调整 DF-K10 摄像头（GC2145 / esp_video DVP 640x480）的 AE 参数，用于抑制照片过曝。

为什么需要这个脚本：
    参数写在 managed_components/espressif__esp_cam_sensor/... 里，
    组件管理器在更新依赖时可能把该目录覆盖回原厂值。用本脚本可在更新后一键恢复。

用法：
    python3 scripts/patch_gc2145_ae.py --check              # 只看当前值
    python3 scripts/patch_gc2145_ae.py                     # 恢复到默认调优值 (0x30 / 0x40)
    python3 scripts/patch_gc2145_ae.py --target 0x28 --high-limit 0x38   # 更暗一档
    python3 scripts/patch_gc2145_ae.py --target 0x40 --high-limit 0x50   # 还原原厂值

寄存器含义（GC2145 page1）：
    0x13  AEC Y target        平均亮度目标，越大越亮（原厂 0x40=64）
    0x15  target_Y_high_limit 高光容忍上限，越大越容易偏亮（原厂 0x50=80）

改完必须重新编译并烧写：
    python3 scripts/build.py dfrobot/df-k10 --name df-k10 --language zh-CN
    esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX -b 460800 \
        --before default-reset --after hard-reset write-flash 0x20000 build/xiaozhi.bin
"""

import argparse
import pathlib
import re
import sys

HEADER = (
    pathlib.Path(__file__).resolve().parents[1]
    / "managed_components/espressif__esp_cam_sensor/sensors/gc2145"
      "/private_include/gc2145_dvp_8bit_20Minput_640x480_rgb565_be_15fps_windowing.h"
)

# 注释锚点用于区分同一寄存器在不同 page 中的出现（0x13/0x15 在文件里各出现两次）
PAT_TARGET = re.compile(r"\{0x13, (0x[0-9a-fA-F]{2})\},//2a")
PAT_HIGH = re.compile(r"\{0x15, (0x[0-9a-fA-F]{2})\}, //target_Y_high_limit")

DEFAULT_TARGET = 0x30
DEFAULT_HIGH = 0x40


def hex2(v):
    return "0x%02x" % (v & 0xFF)


def main():
    ap = argparse.ArgumentParser(description="调整 GC2145 AE 参数")
    ap.add_argument("--target", type=lambda s: int(s, 0), default=DEFAULT_TARGET,
                    help="AE 目标亮度（如 0x30），越小越暗")
    ap.add_argument("--high-limit", dest="high", type=lambda s: int(s, 0), default=DEFAULT_HIGH,
                    help="高光上限（如 0x40），越小越过曝抑制越强")
    ap.add_argument("--check", action="store_true", help="只打印当前值，不修改")
    args = ap.parse_args()

    if not HEADER.is_file():
        print("找不到文件：%s" % HEADER)
        print("（组件目录可能被更新过，请确认 espressif__esp_cam_sensor 已安装）")
        return 2

    text = HEADER.read_text(encoding="utf-8")
    m_t = PAT_TARGET.search(text)
    m_h = PAT_HIGH.search(text)
    if not m_t or not m_h:
        print("未匹配到 AE 寄存器行，文件结构可能已变化，请人工检查：%s" % HEADER)
        return 3

    cur_t, cur_h = int(m_t.group(1), 16), int(m_h.group(1), 16)
    print("当前值：0x13(AE target)=%s  0x15(high limit)=%s" % (hex2(cur_t), hex2(cur_h)))

    if args.check:
        want = (args.target, args.high)
        state = "已是目标值" if (cur_t, cur_h) == want else "与目标值不一致，需执行本脚本"
        print("目标值：0x13=%s  0x15=%s  -> %s" % (hex2(args.target), hex2(args.high), state))
        return 0

    if (cur_t, cur_h) == (args.target, args.high):
        print("无需修改。")
        return 0

    new = PAT_TARGET.sub(lambda m: "{0x13, %s}," % hex2(args.target) + "//2a", text)
    new = PAT_HIGH.sub(lambda m: "{0x15, %s}, " % hex2(args.high) + "//target_Y_high_limit", new)
    HEADER.write_text(new, encoding="utf-8")
    print("已写入：0x13=%s  0x15=%s" % (hex2(args.target), hex2(args.high)))
    print("下一步：重新编译 -> write-flash 0x20000（只烧 app，保留 NVS 中的 WiFi 与 OTA 地址）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
