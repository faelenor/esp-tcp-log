# esp-tcp-log

[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-5.x-blue.svg)](#integration)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](#integration)

Non-blocking internal-RAM log ring buffer (`esp_tcp_log::LogRing`) and live TCP / HTTP log streamer (`esp_tcp_log::LogSink`) for ESP-IDF.

```mermaid
flowchart LR
    IDF["ESP_LOG* / tinylog"] --> Vprintf["LogSink::Vprintf"]
    Vprintf --> USB["USB-Serial-JTAG / UART stdout"]
    Vprintf --> Ring["Static 16 KB Internal-RAM LogRing"]
    Ring --> TCP["TCP Server (:3333) — nc device.local 3333"]
    Ring --> HTTP["LogSink::Read(cursor, ...) — GET /api/logs"]
```

---

## Key Features

- **Captures early boot logs** — static internal-RAM ring (`LogRing<16384>`) retains boot messages before Wi-Fi or TCP is even initialized.
- **Instant backlog replay** — connecting with `nc <device>.local 3333` replays the surviving boot backlog immediately and continues streaming live.
- **Incremental HTTP reader** — thread-safe `LogSink::Read(size_t& since, char* out, size_t maxBytes)` powers browser log viewers (`GET /api/logs?since=<cursor>`) with zero extra buffering.
- **Never blocks callers** — `Emit()` / `Vprintf()` write to `stdout` and the lock-protected ring only; non-blocking socket `accept()` / `send()` runs in `Update(networkUp)`.
- **Host-testable ring** — `LogRing<Capacity>` is header-only with zero ESP-IDF dependencies.

## Quick Start

```cpp
#include "esp_log.h"
#include "esp_tcp_log/LogSink.h"

// Install early in app_main() before Wi-Fi starts
esp_log_set_vprintf(&esp_tcp_log::LogSink::Vprintf);
esp_tcp_log::LogSink::Init(3333);

// Call periodically from your main loop
esp_tcp_log::LogSink::Update(wifiConnected);
```

Stream live logs from any machine on your LAN:
```sh
nc my-device.local 3333
```

## Examples

- **[`examples/tcp_log_server.cpp`](examples/tcp_log_server.cpp)** — complete ESP-IDF `app_main()` hooking `esp_log_set_vprintf`, streaming over TCP port 3333, and demonstrating incremental `LogSink::Read()`.

## Integration

Add as an ESP-IDF component (includes `CMakeLists.txt` and `idf_component.yml`), or include `include/` and `src/LogSink.cpp` in your project's `CMakeLists.txt`.
