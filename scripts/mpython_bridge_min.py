# DF-K10 <-> 掌控板 串口桥最小处理器（MicroPython / mPython）
# 接线：掌控板 P16(TX) -> DF-K10 P1(RX)；掌控板 P6(RX) <- DF-K10 P0(TX)；共地
from machine import UART, Pin
import ujson
import mpython

uart = UART(2, baudrate=115200, rx=Pin.P6, tx=Pin.P16, timeout=10)

MANIFEST = {
    "v": 1, "type": "manifest", "id": 1, "seq": 3, "full": True,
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


def run():
    send(MANIFEST)
    while True:
        line = uart.readline()
        if not line:
            continue
        try:
            msg = ujson.loads(line)
        except Exception:
            continue
        handle(msg)


if __name__ == "__main__":
    run()
