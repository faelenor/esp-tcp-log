// Minimal ESP-IDF example capturing early boot esp_log output in LogSink's
// internal-RAM ring and streaming it over TCP port 3333 (and via LogSink::Read).

#include "esp_tcp_log/LogSink.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace
{
    constexpr const char* kTag = "TcpLogDemo";
}

extern "C" void app_main(void)
{
    // Install Vprintf hook first so every subsequent ESP_LOG* line enters the static ring.
    esp_log_set_vprintf(&esp_tcp_log::LogSink::Vprintf);
    esp_tcp_log::LogSink::Init(3333);

    ESP_LOGI(kTag, "Early boot log captured before Wi-Fi starts");

    // ... initialize your Wi-Fi / Ethernet station here ...
    const bool networkUp = true; // replace with your actual link-up state

    size_t readerCursor = 0;
    uint32_t tick = 0;

    for (;;)
    {
        // Non-blocking: accepts TCP clients, replays backlog, drains chunks.
        esp_tcp_log::LogSink::Update(networkUp);

        if (++tick % 200 == 0)
        {
            ESP_LOGI(kTag, "Heartbeat #%u (tcp_client=%d)",
                     static_cast<unsigned>(tick / 200),
                     esp_tcp_log::LogSink::HasClient() ? 1 : 0);

            // Optional: read incremental log bytes (e.g. for an HTTP /api/logs endpoint).
            char buf[256];
            const size_t n = esp_tcp_log::LogSink::Read(readerCursor, buf, sizeof(buf));
            (void)n;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
