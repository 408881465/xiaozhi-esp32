#!/usr/bin/env python3
"""修复 DF-K10 拍照过曝：恢复 GC2145 的 AE 测光窗口 / AEC 窗口几何

背景（2026-12-09 实测）：
  旧固件（esp32-camera 组件）拍照正常；换成 esp_video + esp_cam_sensor 后，
  同一块板、同一颗 GC2145 拍出的照片 sat>67%（大面积削顶）。
  逐寄存器 diff 两张初始化表，发现差异集中在 page0 0xec~0xef（AE 测光窗口）
  和 page1 0x02~0x08（AEC 窗口边界/中心），新表把窗口尺寸整体缩小了一半：
      0xee 列宽 0x60 -> 0x30 ；0xef 行宽 0x90 -> 0x48 ；p1 0x02 0xc0 -> 0x60
  AE 只在一个偏小的区域测光，若该区域偏暗就会把整体曝光拉高，导致大面积过白。
  这也解释了为什么只调 AE 目标值（0x13）始终无效——测光区域本身是错的。

做法：在新表尾部追加一组覆盖写入，把窗口恢复到旧表的值（NVS 初始化表是
“顺序执行、后写覆盖”，所以追加在 `};` 之前即最后生效）。只改窗口与 AEC 相关
寄存器，不动曝光时间和增益，便于单独归因。

用法：
    python3 scripts/patch_gc2145_aec_window.py --check
    python3 scripts/patch_gc2145_aec_window.py --apply
    python3 scripts/patch_gc2145_aec_window.py --restore
"""
import argparse
import shutil
import sys
from pathlib import Path

HEADER = (
    "managed_components/espressif__esp_cam_sensor/sensors/gc2145/private_include/"
    "gc2145_dvp_8bit_20Minput_640x480_rgb565_be_15fps_windowing.h"
)
MARK = "// [PATCH] AEC window restore"

TAIL_ORIG = """    {0x21, 0x14},
    {GC2145_REG_RESET_RELATED, 0x00},
};"""

BLOCK = """    {0x21, 0x14},
    {GC2145_REG_RESET_RELATED, 0x00},
    // %s ---- 恢复 AE 测光窗口 / AEC 窗口（对照 esp32-camera 旧表）----
    {0xec, 0x06}, // measure window start
    {0xed, 0x04},
    {0xee, 0x60}, // measure window col width
    {0xef, 0x90}, // measure window row width
    {GC2145_REG_RESET_RELATED, 0x01},
    {0x02, 0xc0}, // AEC X2
    {0x03, 0x04}, // AEC Y1
    {0x04, 0x90}, // AEC Y2
    {0x05, 0x30}, // AEC center X1
    {0x06, 0x90}, // AEC center X2
    {0x07, 0x20}, // AEC center Y1
    {0x08, 0x70}, // AEC center Y2
    {0x0a, 0xc2}, // AEC col gain enable
    {GC2145_REG_RESET_RELATED, 0x00},
};""" % MARK


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--apply", action="store_true")
    ap.add_argument("--restore", action="store_true")
    args = ap.parse_args()

    path = Path(HEADER)
    if not path.exists():
        sys.exit(f"头文件不存在：{path}")

    text = path.read_text(encoding="utf-8")
    applied = MARK in text

    if args.check or (not args.apply and not args.restore):
        print("状态：已打补丁（AE 窗口已恢复）" if applied else "状态：未打补丁（新表默认，窗口偏小）")
        if applied:
            print("回滚：--restore")
        else:
            print("应用：--apply")
        return

    if args.restore:
        if not applied:
            print("当前未打补丁，无需还原")
            return
        if BLOCK not in text:
            sys.exit("文件内容与预期不符（表可能已被截断或大改），请从 .bak-aecwin 备份恢复")
        path.write_text(text.replace(BLOCK, TAIL_ORIG, 1), encoding="utf-8")
        print("已还原为新表默认值")
        return

    if applied:
        print("补丁已在，无需重复应用")
        return
    if TAIL_ORIG not in text:
        sys.exit("未找到表尾锚点（{0x21,0x14} + page0 切换 + };），请检查头文件版本")

    backup = path.with_suffix(path.suffix + ".bak-aecwin")
    if not backup.exists():
        shutil.copy2(path, backup)
        print(f"已备份 -> {backup.name}")

    path.write_text(text.replace(TAIL_ORIG, BLOCK, 1), encoding="utf-8")
    print("已应用：AE 测光窗口恢复为旧表几何")
    print("接下来：python3 scripts/build.py dfrobot/df-k10 --language zh-CN")


if __name__ == "__main__":
    main()
