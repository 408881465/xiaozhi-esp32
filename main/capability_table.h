#ifndef CAPABILITY_TABLE_H
#define CAPABILITY_TABLE_H

#include <cstdint>
#include <string>
#include <vector>

#include <cJSON.h>

// 串口桥 v1：MCU 能力清单（manifest）的内存模型
// 见 docs/serial-bridge-v1-protocol_zh.md

struct ArgSpec {
    std::string name;
    std::string type;  // int | float | bool | string | enum
    bool required = true;
    bool has_min = false;
    bool has_max = false;
    double min = 0;
    double max = 0;
    int max_len = 0;
    std::vector<std::string> values;  // enum 取值
    std::string unit;
    bool has_default = false;
    std::string default_str;
};

struct ActionSpec {
    std::string name;
    std::string label;
    std::string mode;    // cmd | query
    std::string danger;  // normal | safety
    std::vector<ArgSpec> args;
};

struct SensorSpec {
    std::string name;
    std::string label;
    std::string type;  // int | float | string | bool
    std::string mode;  // periodic | event | ondemand
    std::string unit;
    int ttl_ms = 0;
    bool has_range = false;
    double range_min = 0;
    double range_max = 0;
};

struct DeviceSpec {
    std::string name;
    std::string label;
    std::vector<ActionSpec> actions;
    std::vector<SensorSpec> sensors;
};

struct ManifestError {
    std::string device;
    std::string item;
    std::string code;
    std::string msg;
};

class CapabilityTable {
public:
    static CapabilityTable& GetInstance();

    // 校验并原子替换当前能力表。
    // 返回成功注册的设备数；errors 收集被跳过的设备/动作/传感器。
    int ApplyManifest(const cJSON* root, std::vector<ManifestError>& errors);

    void Clear();
    bool Empty() const { return devices_.empty(); }
    size_t DeviceCount() const { return devices_.size(); }

    uint32_t seq() const { return seq_; }
    void SetSeq(uint32_t s) { seq_ = s; }

    const std::vector<DeviceSpec>& devices() const { return devices_; }
    const DeviceSpec* FindDevice(const std::string& name) const;

    // "climate.temperature" 形式
    bool HasSensor(const std::string& qualified) const;
    std::string SensorNamesJson() const;  // ["a.b","c.d"]

private:
    CapabilityTable() = default;
    std::vector<DeviceSpec> devices_;
    uint32_t seq_ = 0;
};

#endif  // CAPABILITY_TABLE_H
