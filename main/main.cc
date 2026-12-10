#include <esp_log.h>
#include <esp_err.h>
#include <nvs.h>
#include <nvs_flash.h>
#include <driver/gpio.h>
#include <esp_event.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "application.h"
#include "system_info.h"
#include "serial_bridge.h"
#include "capability_mcp.h"

#define TAG "main"


extern "C" void app_main(void)
{
    // Initialize NVS flash for WiFi configuration
    esp_err_t ret = nvs_flash_init();
    // Log last reset reason to help diagnose reboots
    esp_reset_reason_t rr = esp_reset_reason();
    ESP_LOGW(TAG, "Last reset reason: %d", (int)rr);

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "Erasing NVS flash to fix corruption");
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();


    }
    ESP_ERROR_CHECK(ret);

    // Initialize downstream serial bridge if pins are defined
#ifndef SERIAL_BRIDGE_BAUDRATE
#define SERIAL_BRIDGE_BAUDRATE 115200
#endif
#ifdef SERIAL_BRIDGE_TX_PIN
    SerialBridge::Initialize(UART_NUM_1, SERIAL_BRIDGE_TX_PIN,
#ifdef SERIAL_BRIDGE_RX_PIN
                             SERIAL_BRIDGE_RX_PIN,
#else
                             -1,
#endif
                             SERIAL_BRIDGE_BAUDRATE);
#endif

    // 能力表尚未收到 manifest 时，先挂内置传感器工具（manifest 到达后会原子替换）
    CapabilityMcp::RegisterBuiltins();

    // Initialize and run the application
    auto& app = Application::GetInstance();
    app.Initialize();
    app.Run();  // This function runs the main event loop and never returns
}
