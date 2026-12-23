#pragma once
// One background thread that runs library queries for chrome=new. Each channel
// keeps only its newest request: an older one still running is interrupted, and
// its result is dropped, so a stale page is never applied.

#include "library.h"

#include <windows.h>

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>

namespace paperly {
constexpr UINT readerMessage = WM_APP + 21;  // wParam: channel. lParam: serial.

// links: the title search behind [[. backlinks: what links to the open note, and where its links lead.
// sort: the notebook Sort Inbox suggests. versions: an earlier version against the note now.
enum class Channel : unsigned char { list, palette, links, backlinks, sort, versions };
constexpr std::size_t channelCount = 6;

struct ReaderResult {
    std::optional<Page> page;  // Empty when the query failed.
    std::uint64_t serial{};
    std::chrono::microseconds elapsed{};
    bool append{};             // The request asked for the next page of the same query.
};

class Reader {
public:
    Reader() = default;
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    void start(HWND target, std::filesystem::path directory);
    // Queues query on channel and returns its serial. Earlier requests on the channel are abandoned.
    std::uint64_t request(Channel channel, const LibraryQuery& query, bool append = false);
    // Abandons every request on channel.
    void cancel(Channel channel);
    // The result for serial, only when it is still the channel's newest request.
    std::optional<ReaderResult> take(Channel channel, std::uint64_t serial);
    std::uint64_t latest(Channel channel) const;
    // Results the reader finished but dropped because a newer request replaced them.
    unsigned discarded() const { return discarded_; }

private:
    void run();
    struct Slot {
        std::optional<LibraryQuery> pending;
        bool append{};
        std::uint64_t serial{}, pendingSerial{};
        std::optional<ReaderResult> done;
    };
    HWND target_{};
    std::filesystem::path directory_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::array<Slot, channelCount> slots_{};
    bool stopping_{};
    unsigned discarded_{};
    std::thread thread_;
};
}
