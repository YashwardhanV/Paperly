#include "reader.h"

namespace paperly {
Reader::~Reader() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        for (auto& slot : slots_) ++slot.serial;
    }
    ready_.notify_one();
    if (thread_.joinable()) thread_.join();
}

void Reader::start(HWND target, std::filesystem::path directory) {
    target_ = target;
    directory_ = std::move(directory);
}

std::uint64_t Reader::request(Channel channel, const LibraryQuery& query, bool append) {
    std::uint64_t serial{};
    {
        std::lock_guard lock(mutex_);
        auto& slot = slots_[static_cast<std::size_t>(channel)];
        serial = ++slot.serial;
        slot.pending = query;
        slot.pendingSerial = serial;
        slot.append = append;
        slot.done.reset();
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }
    ready_.notify_one();
    return serial;
}

void Reader::cancel(Channel channel) {
    std::lock_guard lock(mutex_);
    auto& slot = slots_[static_cast<std::size_t>(channel)];
    ++slot.serial;
    slot.pending.reset();
    slot.done.reset();
}

std::optional<ReaderResult> Reader::take(Channel channel, std::uint64_t serial) {
    std::lock_guard lock(mutex_);
    auto& slot = slots_[static_cast<std::size_t>(channel)];
    if (!slot.done || slot.done->serial != serial || serial != slot.serial) return std::nullopt;
    auto result = std::move(slot.done);
    slot.done.reset();
    return result;
}

std::uint64_t Reader::latest(Channel channel) const {
    std::lock_guard lock(mutex_);
    return slots_[static_cast<std::size_t>(channel)].serial;
}

void Reader::run() {
    for (;;) {
        LibraryQuery query;
        std::size_t channel{};
        std::uint64_t serial{};
        bool append{};
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [&] {
                if (stopping_) return true;
                for (const auto& slot : slots_) if (slot.pending) return true;
                return false;
            });
            if (stopping_) return;
            // What answers typing goes first.
            for (const auto next : {Channel::palette, Channel::links, Channel::versions, Channel::list, Channel::backlinks, Channel::sort}) {
                const auto i = static_cast<std::size_t>(next);
                auto& slot = slots_[i];
                if (!slot.pending) continue;
                channel = i;
                query = std::move(*slot.pending);
                slot.pending.reset();
                serial = slot.pendingSerial;
                append = slot.append;
                break;
            }
        }
        ReaderResult result;
        result.serial = serial;
        result.append = append;
        const auto started = std::chrono::steady_clock::now();
        try {
            result.page = browse(directory_, query, [&] {
                std::lock_guard lock(mutex_);
                return stopping_ || slots_[channel].serial != serial;
            });
        } catch (...) {
            // An interrupted query ends here too; only a current failure is reported.
        }
        result.elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started);
        {
            std::lock_guard lock(mutex_);
            auto& slot = slots_[channel];
            if (slot.serial != serial) {
                ++discarded_;
                continue;
            }
            slot.done = std::move(result);
        }
        PostMessageW(target_, readerMessage, channel, static_cast<LPARAM>(serial));
    }
}
}
