#include "esp_tcp_log/LogSink.h"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "lwip/sockets.h"

#include "esp_tcp_log/LogRing.h"

namespace esp_tcp_log
{
    namespace
    {
        // Cap bytes sent per Update() so a slow TCP client cannot stall the main loop.
        constexpr size_t kDrainChunk = 4 * 1024;

        // Static internal-RAM ring so early boot lines before Init() are captured.
        // Guarded by s_mux; never held across socket calls.
        LogRing<LogSink::kRingBytes> s_ring;
        portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

        uint32_t     s_dropped = 0;
        bool         s_dropPending = false;   // Set in Emit(), reported in Update() outside the lock.
        bool         s_reporting = false;     // Suppresses drop counting while writing the drop notice.

        // Rate-limit drop notices and ignore self-evictions to prevent a recursive drop loop.
        constexpr uint32_t kReportPeriodMs = 5000;
        uint32_t     s_lastReportMs = 0;

        uint16_t     s_port = LogSink::kDefaultPort;
        int          s_listener = -1;
        int          s_client = -1;
        size_t       s_sent = 0;              // Absolute stream offset already sent to the client.

        bool         s_announced = false;
        constexpr const char* kTag = "LogSink";

        void SetNonBlocking(int fd)
        {
            const int flags = fcntl(fd, F_GETFL, 0);
            if (flags >= 0)
            {
                fcntl(fd, F_SETFL, flags | O_NONBLOCK);
            }
        }
    }

    void LogSink::Init(uint16_t port)
    {
        s_port = port;
        ESP_LOGI(kTag, "ring %u bytes; will listen on TCP port %u once network is up",
                 static_cast<unsigned>(kRingBytes), static_cast<unsigned>(s_port));
    }

    void LogSink::Emit(const char* text, size_t length)
    {
        if (!text || length == 0)
        {
            return;
        }

        // Write to the USB console first so ring wraparound never affects console output.
        fwrite(text, 1, length, stdout);
        fflush(stdout);

        portENTER_CRITICAL(&s_mux);
        (void)s_ring.Write(text, length);
        portEXIT_CRITICAL(&s_mux);
    }

    int LogSink::Vprintf(const char* format, va_list args)
    {
        char line[256];

        const int written = vsnprintf(line, sizeof(line), format, args);
        if (written <= 0)
        {
            return 0;
        }

        const size_t length = (static_cast<size_t>(written) < sizeof(line))
                                  ? static_cast<size_t>(written)
                                  : sizeof(line) - 1;

        Emit(line, length);
        return static_cast<int>(length);
    }

    bool LogSink::HasClient()
    {
        return s_client >= 0;
    }

    size_t LogSink::Read(size_t& since, char* out, size_t maxBytes)
    {
        if (!out || maxBytes == 0)
        {
            return 0;
        }

        size_t avail = 0;
        portENTER_CRITICAL(&s_mux);
        const size_t oldest = s_ring.OldestPos();
        if (since < oldest)
        {
            since = oldest;
        }
        const size_t writePos = s_ring.WritePos();
        if (since < writePos)
        {
            avail = writePos - since;
            if (avail > maxBytes)
            {
                avail = maxBytes;
            }
            s_ring.Copy(out, since, avail);
            since += avail;
        }
        portEXIT_CRITICAL(&s_mux);
        return avail;
    }

    void LogSink::Update(bool networkUp)
    {
        // Report drops outside the lock so Emit() cannot recurse.
        bool report = false;
        uint32_t dropped = 0;
        const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        portENTER_CRITICAL(&s_mux);
        if (s_dropPending && (now - s_lastReportMs) >= kReportPeriodMs)
        {
            s_dropPending = false;
            dropped = s_dropped;
            s_dropped = 0;
            s_lastReportMs = now;
            s_reporting = true;
            report = true;
        }
        portEXIT_CRITICAL(&s_mux);

        if (report)
        {
            ESP_LOGW(kTag, "TCP client lagged; skipped %u bytes",
                     static_cast<unsigned>(dropped));

            portENTER_CRITICAL(&s_mux);
            s_reporting = false;
            s_dropped = 0;
            s_dropPending = false;
            portEXIT_CRITICAL(&s_mux);
        }

        // Tear down sockets on network drop so they rebind cleanly on reconnect.
        if (!networkUp)
        {
            if (s_client >= 0)
            {
                close(s_client);
                s_client = -1;
            }
            StopListening();
            s_announced = false;
            return;
        }

        if (s_listener < 0)
        {
            static uint32_t s_lastBindAttemptMs = 0;
            if (s_lastBindAttemptMs == 0 || (now - s_lastBindAttemptMs) >= 5000u)
            {
                s_lastBindAttemptMs = now;
                StartListening();
            }
            return;
        }

        AcceptClient();
        Drain();
    }

    void LogSink::StartListening()
    {
        s_listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s_listener < 0)
        {
            ESP_LOGE(kTag, "socket failed (%d)", errno);
            return;
        }

        const int reuse = 1;
        setsockopt(s_listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        SetNonBlocking(s_listener);

        sockaddr_in address = {};
        address.sin_family      = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port        = htons(s_port);

        if (bind(s_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            listen(s_listener, 1) != 0)
        {
            ESP_LOGE(kTag, "bind/listen on %u failed (%d)", static_cast<unsigned>(s_port), errno);
            StopListening();
            return;
        }

        if (!s_announced)
        {
            s_announced = true;
            ESP_LOGI(kTag, "listening on TCP port %u", static_cast<unsigned>(s_port));
        }
    }

    void LogSink::StopListening()
    {
        if (s_listener >= 0)
        {
            close(s_listener);
            s_listener = -1;
        }
    }

    void LogSink::AcceptClient()
    {
        sockaddr_in client = {};
        socklen_t clientLength = sizeof(client);

        const int fd = accept(s_listener, reinterpret_cast<sockaddr*>(&client), &clientLength);
        if (fd < 0)
        {
            return;
        }

        if (s_client >= 0)
        {
            close(s_client);
        }

        SetNonBlocking(fd);
        s_client = fd;

        // Start at the oldest retained byte so late-attaching clients get the boot backlog.
        portENTER_CRITICAL(&s_mux);
        s_sent = s_ring.OldestPos();
        const size_t backlog = s_ring.Count();
        portEXIT_CRITICAL(&s_mux);

        char ip[16] = {};
        inet_ntoa_r(client.sin_addr, ip, sizeof(ip));

        ESP_LOGI(kTag, "client %s attached, replaying %u bytes",
                 ip, static_cast<unsigned>(backlog));
    }

    void LogSink::Drain()
    {
        if (s_client < 0)
        {
            return;
        }

        for (size_t done = 0; done < kDrainChunk;)
        {
            char chunk[512];
            size_t available = 0;
            size_t from = 0;

            portENTER_CRITICAL(&s_mux);

            const size_t oldest = s_ring.OldestPos();
            if (s_sent < oldest)
            {
                if (!s_reporting)
                {
                    s_dropped += static_cast<uint32_t>(oldest - s_sent);
                    s_dropPending = true;
                }
                s_sent = oldest;
            }

            available = s_ring.WritePos() - s_sent;
            if (available > sizeof(chunk))
            {
                available = sizeof(chunk);
            }
            if (available > (kDrainChunk - done))
            {
                available = kDrainChunk - done;
            }

            if (available > 0)
            {
                from = s_sent;
                s_ring.Copy(chunk, from, available);
            }

            portEXIT_CRITICAL(&s_mux);

            if (available == 0)
            {
                return;
            }

            const int sent = send(s_client, chunk, available, 0);
            if (sent < 0)
            {
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                {
                    return;
                }

                ESP_LOGD(kTag, "client disconnected (%d)", errno);
                close(s_client);
                s_client = -1;
                return;
            }

            portENTER_CRITICAL(&s_mux);
            s_sent += static_cast<size_t>(sent);
            portEXIT_CRITICAL(&s_mux);

            done += static_cast<size_t>(sent);

            if (static_cast<size_t>(sent) < available)
            {
                return;
            }
        }
    }
}
