# DF-K10 <-> 掌控板 串口桥最小处理器（MicroPython / mPython）
# 接线：掌控板 P16(TX) -> DF-K10 P1(RX)；掌控板 P6(RX) <- DF-K10 P0(TX)；共地
from machine import UART, Pin
import ujson
import mpython
import time

uart = UART(2, baudrate=115200, rx=Pin.P6, tx=Pin.P16, timeout=10)

MANIFEST = {
    "v": 1, "type": "manifest", "id": 1, "seq": 4, "full": True,
    "devices": [{
        "name": "led",
        "label": "RGB灯带",
        "actions": [{
            "name": "set_brightness",
            "label": "设置RGB灯带亮度，范围0到8",
            "mode": "cmd",
            "args": {"level": {"type": "int", "min": 0, "max": 8}}
        }, {
            "name": "set_color",
            "label": "设置RGB灯带颜色，参数r/g/b范围0到255",
            "mode": "cmd",
            "args": {
                "r": {"type": "int", "min": 0, "max": 255},
                "g": {"type": "int", "min": 0, "max": 255},
                "b": {"type": "int", "min": 0, "max": 255}
            }
        }]
    }, {
        "name": "mpython",
        "label": "掌控板",
        "sensors": [
            {"name": "light", "label": "光线", "type": "int", "mode": "periodic", "ttl_ms": 3000},
            {"name": "sound", "label": "声音", "type": "int", "mode": "periodic", "ttl_ms": 3000},
            {"name": "ax", "type": "float", "mode": "periodic", "ttl_ms": 3000},
            {"name": "ay", "type": "float", "mode": "periodic", "ttl_ms": 3000},
            {"name": "az", "type": "float", "mode": "periodic", "ttl_ms": 3000},
            {"name": "mx", "type": "float", "mode": "periodic", "ttl_ms": 5000},
            {"name": "my", "type": "float", "mode": "periodic", "ttl_ms": 5000},
            {"name": "mz", "type": "float", "mode": "periodic", "ttl_ms": 5000}
        ]
    }]
}


def send(obj):
    uart.write(ujson.dumps(obj) + "\n")


def set_brightness(level):
    level = max(0, min(8, int(level)))
    value = int(level * 255 / 8)
    mpython.rgb.brightness(80)
    for i in range(3):
        mpython.rgb[i] = (value, value, value)
    mpython.rgb.write()
    return level


# 上电主动上报能力（覆盖 DF-K10 启动时发送的 manifest_req）
send(MANIFEST)

def handle(msg):
    kind = msg.get("type")
    if kind == "manifest_req":
        send(MANIFEST)
    elif kind == "cmd" and msg.get("device") == "led":
        args = msg.get("args") or {}
        if msg.get("action") == "set_brightness":
            level = set_brightness(args.get("level", 0))
            print("RGB_LEVEL", level)
            send({"v": 1, "type": "ack", "id": msg.get("id", 0), "status": "ok", "level": level})
        elif msg.get("action") == "set_color":
            r = max(0, min(255, int(args.get("r", 0))))
            g = max(0, min(255, int(args.get("g", 0))))
            b = max(0, min(255, int(args.get("b", 0))))
            mpython.rgb.brightness(80)
            for i in range(3):
                mpython.rgb[i] = (r, g, b)
            mpython.rgb.write()
            print("RGB_COLOR", r, g, b)
            send({"v": 1, "type": "ack", "id": msg.get("id", 0), "status": "ok",
                  "r": r, "g": g, "b": b})


def read_sensors():
    data = {}
    try:
        data["mpython.light"] = mpython.light.read()
    except Exception:
        pass
    try:
        data["mpython.sound"] = mpython.sound.read()
    except Exception:
        pass
    try:
        data["mpython.ax"] = round(mpython.accelerometer.get_x(), 3)
        data["mpython.ay"] = round(mpython.accelerometer.get_y(), 3)
        data["mpython.az"] = round(mpython.accelerometer.get_z(), 3)
    except Exception:
        pass
    try:
        data["mpython.mx"] = round(mpython.magnetic.get_x(), 1)
        data["mpython.my"] = round(mpython.magnetic.get_y(), 1)
        data["mpython.mz"] = round(mpython.magnetic.get_z(), 1)
    except Exception:
        pass
    return data


def run():
    send(MANIFEST)
    last = time.ticks_ms()
    while True:
        line = uart.readline()
        if line:
            try:
                handle(ujson.loads(line))
            except Exception:
                pass
        now = time.ticks_ms()
        if time.ticks_diff(now, last) >= 2000:
            last = now
            send({"v": 1, "type": "telemetry", "data": read_sensors()})
        try:
            msg = ujson.loads(line)
        except Exception:
            continue
        handle(msg)


if __name__ == "__main__":
    run()
