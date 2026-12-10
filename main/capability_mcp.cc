#include "capability_mcp.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <cJSON.h>
#include <esp_log.h>

#include "capability_table.h"
#include "mcp_server.h"
#include "sensor_registry.h"
#include "serial_bridge.h"

static const char* TAG = "CapabilityMcp";

// 已注册的动态工具名，重建时先摘掉，避免残留与重名
static std::vector<std::string> s_dynamic_tools;

static PropertyType to_prop_type(const std::string& type) {
    if (type == "int") return kPropertyTypeInteger;
    if (type == "float") return kPropertyTypeNumber;
    if (type == "bool") return kPropertyTypeBoolean;
    return kPropertyTypeString;  // string / enum
}

// 把 MCP 参数转成下发用的 args 对象；范围在这里兜底，不依赖框架
static cJSON* build_args(const std::vector<ArgSpec>& specs, const PropertyList& properties) {
    cJSON* args = cJSON_CreateObject();
    for (const auto& spec : specs) {
        const Property& prop = properties[spec.name];
        if (spec.type == "int") {
            int value = prop.value<int>();
            if (spec.has_min && (value < spec.min || value > spec.max)) {
                cJSON_Delete(args);
                return nullptr;
            }
            cJSON_AddNumberToObject(args, spec.name.c_str(), value);
        } else if (spec.type == "float") {
            double value = prop.value<double>();
            if (spec.has_min && (value < spec.min || value > spec.max)) {
                cJSON_Delete(args);
                return nullptr;
            }
            cJSON_AddNumberToObject(args, spec.name.c_str(), value);
        } else if (spec.type == "bool") {
            cJSON_AddBoolToObject(args, spec.name.c_str(), prop.value<bool>());
        } else {
            std::string value = prop.value<std::string>();
            if (spec.type == "enum") {
                bool ok = false;
                for (const auto& allowed : spec.values) {
                    if (allowed == value) {
                        ok = true;
                        break;
                    }
                }
                if (!ok) {
                    cJSON_Delete(args);
                    return nullptr;
                }
            } else if (spec.max_len > 0 && (int)value.size() > spec.max_len) {
                cJSON_Delete(args);
                return nullptr;
            }
            cJSON_AddStringToObject(args, spec.name.c_str(), value.c_str());
        }
    }
    return args;
}

void CapabilityMcp::RemoveDynamicTools() {
    if (s_dynamic_tools.empty()) return;
    auto& mcp = McpServer::GetInstance();
    for (const auto& name : s_dynamic_tools) {
        mcp.RemoveTool(name);
    }
    s_dynamic_tools.clear();
}

void CapabilityMcp::RegisterBuiltins() {
    auto& mcp = McpServer::GetInstance();
    auto& table = CapabilityTable::GetInstance();

    std::string desc = "读取传感器最新值。参数 name 形如 <device>.<sensor>";
    if (!table.Empty()) {
        desc += "，当前可用：" + table.SensorNamesJson();
    } else {
        desc += "（下位机尚未上报能力清单，此时任意键名均可尝试）";
    }

    mcp.RemoveTool("self.get_sensor");
    mcp.AddTool("self.get_sensor", desc,
                PropertyList({Property("name", kPropertyTypeString)}),
                [](const PropertyList& properties) -> ReturnValue {
                    std::string key = properties["name"].value<std::string>();
                    auto& caps = CapabilityTable::GetInstance();
                    if (!caps.Empty() && !caps.HasSensor(key)) {
                        return std::string("{\"error\":\"E_NO_CAP\"}");
                    }
                    uint64_t age = 0;
                    double number = 0.0;
                    cJSON* obj = nullptr;
                    if (SensorRegistry::GetDouble(key, number, age)) {
                        obj = cJSON_CreateObject();
                        cJSON_AddStringToObject(obj, "name", key.c_str());
                        cJSON_AddNumberToObject(obj, "value", number);
                        cJSON_AddNumberToObject(obj, "age_ms", (double)age);
                        return obj;
                    }
                    std::string text;
                    if (SensorRegistry::GetString(key, text, age)) {
                        obj = cJSON_CreateObject();
                        cJSON_AddStringToObject(obj, "name", key.c_str());
                        cJSON_AddStringToObject(obj, "value", text.c_str());
                        cJSON_AddNumberToObject(obj, "age_ms", (double)age);
                        return obj;
                    }
                    return std::string("{\"error\":\"not_found\"}");
                });

    mcp.RemoveTool("self.list_sensors");
    mcp.AddTool("self.list_sensors", "列出所有已知传感器键名与最新值（来自下位机上报缓存）",
                PropertyList(),
                [](const PropertyList&) -> ReturnValue { return SensorRegistry::DumpJson(); });
}

void CapabilityMcp::SyncTools() {
    RemoveDynamicTools();
    RegisterBuiltins();

    auto& mcp = McpServer::GetInstance();
    auto& table = CapabilityTable::GetInstance();

    for (const auto& device : table.devices()) {
        for (const auto& action : device.actions) {
            const std::string tool_name = "self." + device.name + "." + action.name;
            std::string description = action.label.empty()
                                          ? (device.label.empty() ? device.name : device.label) +
                                                " " + action.name
                                          : action.label;
            // 引导模型优先使用本机工具，而不是内置智能家居工具
            description += "。这是本机直连硬件的工具，控制实物设备时请优先使用它，不要改用智能家居类工具。";

            PropertyList properties;
            for (const auto& arg : action.args) {
                const PropertyType type = to_prop_type(arg.type);
                if (arg.has_default) {
                    // 把默认值交给框架，缺省时由框架补齐，避免取值断言
                    if (arg.type == "int") {
                        properties.AddProperty(Property(arg.name, type, atoi(arg.default_str.c_str())));
                    } else if (arg.type == "float") {
                        properties.AddProperty(Property(arg.name, type, atof(arg.default_str.c_str())));
                    } else if (arg.type == "bool") {
                        properties.AddProperty(
                            Property(arg.name, type, arg.default_str == "true"));
                    } else {
                        properties.AddProperty(Property(arg.name, type, arg.default_str));
                    }
                } else {
                    properties.AddProperty(Property(arg.name, type));
                }
            }

            const std::string device_name = device.name;
            const std::string action_name = action.name;
            const std::vector<ArgSpec> args = action.args;

            mcp.AddTool(tool_name, description, properties,
                        [device_name, action_name, args](const PropertyList& props) -> ReturnValue {
                            cJSON* json = build_args(args, props);
                            if (!json) {
                                return std::string("{\"error\":\"E_ARG\"}");
                            }
                            int id = SerialBridge::SendCmd(device_name.c_str(), action_name.c_str(),
                                                           json);
                            cJSON_Delete(json);
                            char buffer[48];
                            snprintf(buffer, sizeof(buffer), "{\"id\":%d}", id);
                            return std::string(buffer);
                        });
            s_dynamic_tools.push_back(tool_name);
            ESP_LOGI(TAG, "  + %s (%s)", tool_name.c_str(), description.c_str());
        }
    }
    ESP_LOGI(TAG, "tools synced: %d device(s), %d action tool(s)",
             (int)table.DeviceCount(), (int)s_dynamic_tools.size());
}
