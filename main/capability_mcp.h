#ifndef CAPABILITY_MCP_H
#define CAPABILITY_MCP_H

// 按 CapabilityTable 动态重建 MCP 工具。
// 约定：
//   - action  → self.<device>.<action>
//   - sensor  → 统一走内置 self.get_sensor("<device>.<sensor>")
// 注册是原子替换：先摘旧工具再挂新工具，避免 LLM 看到半更新的能力列表。
class CapabilityMcp {
public:
    static void SyncTools();

    // 只挂内置工具（能力表为空或 manifest 尚未上报时使用）
    static void RegisterBuiltins();

private:
    static void RemoveDynamicTools();
};

#endif  // CAPABILITY_MCP_H
