#pragma once

#include <cstddef>
#include <cstring>

namespace esp_tcp_log
{
    // Fixed-capacity byte ring buffer with monotonically increasing stream offsets.
    // Thread safety is the caller's responsibility (e.g. portENTER_CRITICAL in LogSink).
    template <size_t Capacity>
    class LogRing
    {
    public:
        static constexpr size_t kCapacity = Capacity;

        // Appends text[0..length), keeping only the tail if length > Capacity.
        // Returns the number of bytes dropped (truncated prefix + evicted oldest bytes).
        size_t Write(const char* text, size_t length)
        {
            if (!text || length == 0)
            {
                return 0;
            }

            const size_t start = (length > Capacity) ? (length - Capacity) : 0;
            const size_t keep = length - start;
            size_t dropped = start;

            const size_t room = Capacity - m_count;
            if (keep > room)
            {
                const size_t evict = keep - room;
                m_count -= evict;
                dropped += evict;
            }

            const size_t pos = m_write % Capacity;
            const size_t first = (pos + keep <= Capacity) ? keep : (Capacity - pos);
            memcpy(m_buf + pos, text + start, first);
            if (keep > first)
            {
                memcpy(m_buf, text + start + first, keep - first);
            }

            m_count += keep;
            m_write += keep;
            return dropped;
        }

        // Copies length bytes starting at absolute stream offset from (handles wrap).
        size_t Copy(char* out, size_t from, size_t length) const
        {
            if (!out || length == 0)
            {
                return 0;
            }
            const size_t pos = from % Capacity;
            const size_t first = (pos + length <= Capacity) ? length : (Capacity - pos);
            memcpy(out, m_buf + pos, first);
            if (length > first)
            {
                memcpy(out + first, m_buf, length - first);
            }
            return length;
        }

        [[nodiscard]] size_t WritePos() const { return m_write; }
        [[nodiscard]] size_t Count() const { return m_count; }
        [[nodiscard]] size_t OldestPos() const { return m_write - m_count; }

    private:
        char   m_buf[Capacity] = {};
        size_t m_write = 0;
        size_t m_count = 0;
    };
}
