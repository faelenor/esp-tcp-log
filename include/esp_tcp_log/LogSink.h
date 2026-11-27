#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>

namespace esp_tcp_log
{
    // Mirrors console output (Log() and esp_log) into a static internal-RAM ring served over TCP.
    // Console output is unaffected by ring/socket state; Emit() never blocks, and slow clients
    // trigger rate-limited drop notices rather than stalling callers.
    class LogSink
    {
    public:
        static constexpr uint16_t kDefaultPort = 3333;
        static constexpr size_t kRingBytes = 16 * 1024;

        // Announces the sink; ring is static and active before Init(), socket opens once networkUp is true.
        static void Init(uint16_t port = kDefaultPort);

        // Formats to console and ring; registered with esp_log_set_vprintf().
        static int Vprintf(const char* format, va_list args);

        // Writes pre-formatted bytes to console and ring without blocking.
        static void Emit(const char* text, size_t length);

        // Main-loop poll: binds/accepts when networkUp is true, tears down when false, and drains non-blockingly.
        static void Update(bool networkUp);

        // Thread-safe ring reader for HTTP/Web UI polling: clamps `since` to OldestPos(),
        // copies up to maxBytes into `out`, advances `since`, and returns bytes copied.
        static size_t Read(size_t& since, char* out, size_t maxBytes);

        static bool HasClient();

    private:
        static void StartListening();
        static void StopListening();
        static void AcceptClient();
        static void Drain();
    };
}
