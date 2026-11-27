# esp-tcp-log

Non-blocking internal-RAM log ring buffer (`esp_tcp_log::LogRing`) and TCP streamer (`esp_tcp_log::LogSink`) for ESP-IDF.

## Features
- Captures early boot logs in a static internal-RAM ring before Wi-Fi or TCP starts.
- Replays the surviving backlog immediately when a client connects (`nc <device>.local 3333`).
- `Emit()` never blocks on sockets; slow clients trigger rate-limited drop notices.
- `LogRing<Capacity>` is header-only and host-testable with zero ESP-IDF dependencies.
