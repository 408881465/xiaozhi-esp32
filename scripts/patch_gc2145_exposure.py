#!/usr/bin/env python3
"""GC2145 静态曝光调节（DF-K10 过曝实验用）

背景：AE 目标值（0x13）与预热丢帧都试过，对过曝无效，故改为直接改寄存器表里的
初始曝光时间，用真实拍照结果反推。

用法：
    python3 scripts/patch_gc2145_exposure.py --check          # 只看当前值
    python3 scripts/patch_gc2145_exposure.py --exposure 0x0176
    python3 scripts/patch_gc2145_exposure.py --restore         # 还原出厂 0x0462

改动落在 managed_components 里（不受 git 跟踪），组件重新下载后需重新执行本脚本。
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

HEADER = (
    "managed_components/espressif__esp_cam_sensor/sensors/gc2145/private_include/"
    "gc2145_dvp_8bit_20Minput_640x480_rgb565_be_15fps_windowing.h"
)
FACTORY = 0x0462
PAT_HI = re.compile(r"\{0x03, 0x([0-9a-fA-F]{2})\},(\s*//\s*exp time)")
PAT_LO = re.compile(r"\{0x04, 0x([0-9a-fA-F]{2})\},(\s*//\s*exp time)")


def read_current(text):
    hi = PAT_HI.search(text)
    lo = PAT_LO.search(text)
    if not hi or not lo:
        sys.exit("未找到曝光寄存器行（0x03/0x04 带 //exp time 注释），请检查头文件版本")
    return (int(hi.group(1), 16) << 8) | int(lo.group(1), 16)


def write_value(text, value):
    hi, lo = (value >> 8) & 0xFF, value & 0xFF
    text = PAT_HI.sub(lambda m: "{0x03, 0x%02x},%s" % (hi, m.group(2)), text, count=1)
    text = PAT_LO.sub(lambda m: "{0x04, 0x%02x},%s" % (lo, m.group(2)), text, count=1)
    return text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--restore", action="store_true")
    ap.add_argument("--exposure", type=lambda s: int(s, 0))
    args = ap.parse_args()

    path = Path(HEADER)
    if not path.exists():
        sys.exit(f"头文件不存在：{path}（是否已执行 idf.py build 下载组件？）")

    text = path.read_text(encoding="utf-8")
    current = read_current(text)

    if args.check or (args.exposure is None and not args.restore):
        print(f"当前曝光 = 0x{current:04x} ({current})  出厂 0x{FACTORY:04x} ({FACTORY})")
        if current == FACTORY:
            print("状态：出厂默认")
        else:
            print(f"状态：已修改（约为出厂的 {current / FACTORY:.2f} 倍）")
        return

    target = FACTORY if args.restore else args.exposure
    if not (0 < target <= 0x0FFF):
        sys.exit("曝光值需在 1..0x0FFF 之间")

    backup = path.with_suffix(path.suffix + ".bak-exposure")
    if not backup.exists():
        shutil.copy2(path, backup)
        print(f"已备份原始头文件 -> {backup.name}")

    path.write_text(write_value(text, target), encoding="utf-8")
    print(f"曝光 0x{current:04x} -> 0x{target:04x}"
          f"（出厂值的 {target / FACTORY:.2f} 倍）")
    print("接下来：python3 scripts/build.py dfrobot/df-k10 --language zh-CN")


if __name__ == "__main__":
    main()
