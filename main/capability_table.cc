#include "capability_table.h"

#include <cstdio>
#include <cstring>

#include <esp_log.h>

static const char* TAG = "CapabilityTable";

namespace {

constexpr size_t kMaxDevices = 8;
constexpr size_t kMaxActionsPerDevice = 16;
constexpr size_t kMaxSensorsPerDevice = 8;
constexpr size_t kMaxArgsPerAction = 8;
constexpr size_t kMaxEnumValues = 16;

bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

// ^[a-z][a-z0-9_]*$ 且长度不超过 max_len
bool valid_ident(const std::string& s, size_t max_len) {
    if (s.empty() || s.size() > max_len) return false;
    if (!is_lower(s[0])) return false;
    for (size_t i = 1; i < s.size(); ++i) {
        char c = s[i];
        if (!is_lower(c) && !is_digit(c) && c != '_') return false;
    }
    return true;
}

const char* json_string(const cJSON* obj, const char* key) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(item) ? item->valuestring : nullptr;
}

bool json_bool(const cJSON* obj, const char* key, bool fallback) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsBool(item) ? cJSON_IsTrue(item) : fallback;
}

double json_number(const cJSON* obj, const char* key, bool* found) {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(item)) {
        if (found) *found = true;
        return item->valuedouble;
    }
    if (found) *found = false;
    return 0;
}

bool parse_type(const char* type, bool allow_float) {
    if (!type) return false;
    if (strcmp(type, "int") == 0) return true;
    if (strcmp(type, "bool") == 0) return true;
    if (strcmp(type, "string") == 0) return true;
    if (strcmp(type, "enum") == 0) return true;
    if (allow_float && strcmp(type, "float") == 0) return true;
    return false;
}

// 参数规格自洽性校验：范围、默认值、枚举
bool validate_arg(const cJSON* arg, const char* key_name, ArgSpec* out, std::string* err) {
    if (!key_name || !valid_ident(key_name, 16)) {
        *err = "bad arg name";
        return false;
    }
    out->name = key_name;

    const char* type = json_string(arg, "type");
    if (!parse_type(type, true)) {
        *err = "bad arg type";
        return false;
    }
    out->type = type;
    out->required = json_bool(arg, "required", true);
    {
        const cJSON* def_probe = cJSON_GetObjectItemCaseSensitive(arg, "default");
        if (!out->required && !def_probe) {
            *err = "optional arg must provide default";
            return false;
        }
    }

    const char* unit = json_string(arg, "unit");
    if (unit) out->unit = unit;

    if (out->type == "int" || out->type == "float") {
        bool has_min = false, has_max = false;
        out->min = json_number(arg, "min", &has_min);
        out->max = json_number(arg, "max", &has_max);
        if (!has_min || !has_max) {
            *err = "int/float arg needs min and max";
            return false;
        }
        if (out->min > out->max) {
            *err = "min > max";
            return false;
        }
        out->has_min = out->has_max = true;
    } else if (out->type == "string") {
        bool found = false;
        double max_len = json_number(arg, "max_len", &found);
        if (!found || max_len < 1 || max_len > 64) {
            *err = "string arg needs max_len 1..64";
            return false;
        }
        out->max_len = static_cast<int>(max_len);
    } else if (out->type == "enum") {
        const cJSON* values = cJSON_GetObjectItemCaseSensitive(arg, "values");
        if (!cJSON_IsArray(values) || cJSON_GetArraySize(values) == 0 ||
            cJSON_GetArraySize(values) > static_cast<int>(kMaxEnumValues)) {
            *err = "enum arg needs 1..16 values";
            return false;
        }
        const cJSON* v = nullptr;
        cJSON_ArrayForEach(v, values) {
            if (!cJSON_IsString(v)) {
                *err = "enum value must be string";
                return false;
            }
            for (const auto& existing : out->values) {
                if (existing == v->valuestring) {
                    *err = "duplicate enum value";
                    return false;
                }
            }
            out->values.emplace_back(v->valuestring);
        }
    }

    // 默认值必须落在约束内
    const cJSON* def = cJSON_GetObjectItemCaseSensitive(arg, "default");
    if (def) {
        out->has_default = true;
        if (cJSON_IsNumber(def)) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%g", def->valuedouble);
            out->default_str = buf;
            if (out->has_min && (def->valuedouble < out->min || def->valuedouble > out->max)) {
                *err = "default out of range";
                return false;
            }
        } else if (cJSON_IsBool(def)) {
            out->default_str = cJSON_IsTrue(def) ? "true" : "false";
        } else if (cJSON_IsString(def)) {
            out->default_str = def->valuestring;
            if (out->type == "enum") {
                bool found = false;
                for (const auto& v : out->values) {
                    if (v == out->default_str) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    *err = "default not in enum values";
                    return false;
                }
            }
        }
    }
    return true;
}

bool validate_action(const cJSON* action, ActionSpec* out, std::string* err) {
    const char* name = json_string(action, "name");
    if (!name || !valid_ident(name, 24)) {
        *err = "bad action name";
        return false;
    }
    out->name = name;

    const char* mode = json_string(action, "mode");
    if (!mode || (strcmp(mode, "cmd") != 0 && strcmp(mode, "query") != 0)) {
        *err = "mode must be cmd|query";
        return false;
    }
    out->mode = mode;

    const char* danger = json_string(action, "danger");
    out->danger = (danger && strcmp(danger, "safety") == 0) ? "safety" : "normal";
    const char* label = json_string(action, "label");
    if (label) out->label = label;

    const cJSON* args = cJSON_GetObjectItemCaseSensitive(action, "args");
    if (args) {
        if (!cJSON_IsObject(args)) {
            *err = "args must be object";
            return false;
        }
        if (cJSON_GetArraySize(args) > static_cast<int>(kMaxArgsPerAction)) {
            *err = "too many args";
            return false;
        }
        const cJSON* arg = nullptr;
        cJSON_ArrayForEach(arg, args) {
            ArgSpec spec;
            if (!validate_arg(arg, arg->string, &spec, err)) return false;
            out->args.push_back(std::move(spec));
        }
    }

    // MCP 工具名长度：self.<device>.<action> <= 64
    return true;
}

bool validate_sensor(const cJSON* sensor, SensorSpec* out, std::string* err) {
    const char* name = json_string(sensor, "name");
    if (!name || !valid_ident(name, 16)) {
        *err = "bad sensor name";
        return false;
    }
    out->name = name;

    const char* type = json_string(sensor, "type");
    if (!parse_type(type, true) || strcmp(type, "enum") == 0) {
        *err = "bad sensor type";
        return false;
    }
    out->type = type;

    const char* mode = json_string(sensor, "mode");
    if (!mode || (strcmp(mode, "periodic") != 0 && strcmp(mode, "event") != 0 &&
                  strcmp(mode, "ondemand") != 0)) {
        *err = "mode must be periodic|event|ondemand";
        return false;
    }
    out->mode = mode;

    if (strcmp(mode, "periodic") == 0) {
        bool found = false;
        double ttl = json_number(sensor, "ttl_ms", &found);
        if (!found || ttl < 100 || ttl > 60000) {
            *err = "periodic sensor needs ttl_ms 100..60000";
            return false;
        }
        out->ttl_ms = static_cast<int>(ttl);
    }

    const char* label = json_string(sensor, "label");
    if (label) out->label = label;
    const char* unit = json_string(sensor, "unit");
    if (unit) out->unit = unit;

    const cJSON* range = cJSON_GetObjectItemCaseSensitive(sensor, "range");
    if (cJSON_IsObject(range)) {
        bool has_min = false, has_max = false;
        out->range_min = json_number(range, "min", &has_min);
        out->range_max = json_number(range, "max", &has_max);
        if (has_min && has_max) {
            if (out->range_min > out->range_max) {
                *err = "range min > max";
                return false;
            }
            out->has_range = true;
        }
    }
    return true;
}

}  // namespace

CapabilityTable& CapabilityTable::GetInstance() {
    static CapabilityTable instance;
    return instance;
}

int CapabilityTable::ApplyManifest(const cJSON* root, std::vector<ManifestError>& errors) {
    const cJSON* devices = cJSON_GetObjectItemCaseSensitive(root, "devices");
    if (!devices || !cJSON_IsArray(devices)) {
        errors.push_back({"", "", "E_JSON", "devices missing or not array"});
        return 0;
    }
    if (cJSON_GetArraySize(devices) > static_cast<int>(kMaxDevices)) {
        errors.push_back({"", "", "E_LIMIT", "devices > 8"});
        return 0;
    }
    const bool full = json_bool(root, "full", true);

    std::vector<DeviceSpec> incoming;
    const cJSON* dev = nullptr;
    cJSON_ArrayForEach(dev, devices) {
        std::string dev_err;
        const char* name = json_string(dev, "name");
        if (!name || !valid_ident(name, 16)) {
            errors.push_back({"", "", "E_NAME", "bad device name"});
            continue;
        }
        for (const auto& existing : incoming) {
            if (existing.name == name) {
                errors.push_back({name, "", "E_DUP", "duplicate device"});
                goto next_device;
            }
        }
        {
            DeviceSpec spec;
            spec.name = name;
            const char* label = json_string(dev, "label");
            if (label) spec.label = label;

            const cJSON* actions = cJSON_GetObjectItemCaseSensitive(dev, "actions");
            const cJSON* sensors = cJSON_GetObjectItemCaseSensitive(dev, "sensors");
            int action_count = cJSON_IsArray(actions) ? cJSON_GetArraySize(actions) : 0;
            int sensor_count = cJSON_IsArray(sensors) ? cJSON_GetArraySize(sensors) : 0;
            if (action_count > static_cast<int>(kMaxActionsPerDevice) ||
                sensor_count > static_cast<int>(kMaxSensorsPerDevice)) {
                errors.push_back({name, "", "E_LIMIT", "too many actions/sensors"});
                goto next_device;
            }
            if (action_count == 0 && sensor_count == 0) {
                errors.push_back({name, "", "E_EMPTY", "no actions and no sensors"});
                goto next_device;
            }

            if (cJSON_IsArray(actions)) {
                const cJSON* action = nullptr;
                cJSON_ArrayForEach(action, actions) {
                    ActionSpec a;
                    std::string err;
                    if (!validate_action(action, &a, &err)) {
                        errors.push_back({name, a.name.empty() ? "?" : a.name, "E_ARG", err});
                        continue;
                    }
                    if (spec.name.size() + a.name.size() + 6 > 64) {
                        errors.push_back({name, a.name, "E_NAME", "tool name > 64"});
                        continue;
                    }
                    bool dup = false;
                    for (const auto& existing : spec.actions) {
                        if (existing.name == a.name) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) {
                        errors.push_back({name, a.name, "E_DUP", "duplicate action"});
                        continue;
                    }
                    spec.actions.push_back(std::move(a));
                }
            }

            if (cJSON_IsArray(sensors)) {
                const cJSON* sensor = nullptr;
                cJSON_ArrayForEach(sensor, sensors) {
                    SensorSpec s;
                    std::string err;
                    if (!validate_sensor(sensor, &s, &err)) {
                        errors.push_back({name, s.name.empty() ? "?" : s.name, "E_ARG", err});
                        continue;
                    }
                    bool dup = false;
                    for (const auto& existing : spec.sensors) {
                        if (existing.name == s.name) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) {
                        errors.push_back({name, s.name, "E_DUP", "duplicate sensor"});
                        continue;
                    }
                    spec.sensors.push_back(std::move(s));
                }
            }

            if (spec.actions.empty() && spec.sensors.empty()) {
                errors.push_back({name, "", "E_EMPTY", "all items rejected"});
                goto next_device;
            }
            incoming.push_back(std::move(spec));
        }
    next_device:;
    }

    // 原子替换：校验全做完才动全局状态
    if (full) {
        devices_ = std::move(incoming);
    } else {
        for (auto& dev_spec : incoming) {
            bool merged = false;
            for (auto& existing : devices_) {
                if (existing.name == dev_spec.name) {
                    existing = dev_spec;
                    merged = true;
                    break;
                }
            }
            if (!merged) devices_.push_back(dev_spec);
        }
    }

    ESP_LOGI(TAG, "manifest applied: %d device(s), %d error(s)",
             static_cast<int>(devices_.size()), static_cast<int>(errors.size()));
    for (const auto& e : errors) {
        ESP_LOGW(TAG, "  reject %s/%s [%s] %s", e.device.c_str(), e.item.c_str(),
                 e.code.c_str(), e.msg.c_str());
    }
    return static_cast<int>(devices_.size());
}

void CapabilityTable::Clear() {
    devices_.clear();
    seq_ = 0;
}

const DeviceSpec* CapabilityTable::FindDevice(const std::string& name) const {
    for (const auto& dev : devices_) {
        if (dev.name == name) return &dev;
    }
    return nullptr;
}

bool CapabilityTable::HasSensor(const std::string& qualified) const {
    size_t dot = qualified.find('.');
    if (dot == std::string::npos) return false;
    const DeviceSpec* dev = FindDevice(qualified.substr(0, dot));
    if (!dev) return false;
    const std::string sensor = qualified.substr(dot + 1);
    for (const auto& s : dev->sensors) {
        if (s.name == sensor) return true;
    }
    return false;
}

std::string CapabilityTable::SensorNamesJson() const {
    std::string out = "[";
    bool first = true;
    for (const auto& dev : devices_) {
        for (const auto& s : dev.sensors) {
            if (!first) out += ",";
            out += "\"";
            out += dev.name;
            out += ".";
            out += s.name;
            out += "\"";
            first = false;
        }
    }
    out += "]";
    return out;
}
