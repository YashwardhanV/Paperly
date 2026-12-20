#pragma once

#include "surface.h"
#include <array>
#include <chrono>
#include <functional>

namespace paperly {
enum class MotionMode { windows, full, reduced, off };
enum class Effect { turn, create, highlight, locate, focus, sidebar, cover };

class Motion {
public:
    using Clock = std::chrono::steady_clock;
    using Trace = std::function<void(const char*)>;
    Motion() = default;
    Motion(const Motion&) = delete;
    Motion& operator=(const Motion&) = delete;
    ~Motion() { stop("shutdown"); }

    static constexpr unsigned budget = 12 * 1024 * 1024;
    static constexpr unsigned bytes(int width, int height) {
        // One extra source column supplies the solid pixel for alpha blending.
        if (width <= 0 || height <= 0 || width >= int(budget / 4) ||
            unsigned(height) > budget / 4 / (width + 1)) return 0;
        return (width + 1) * height * 4;
    }
    static constexpr MotionMode resolve(MotionMode mode, bool enabled, bool restricted) {
        if (restricted) return MotionMode::off;
        if (mode == MotionMode::windows) return enabled ? MotionMode::full : MotionMode::off;
        return mode;
    }

    void attach(HWND frame, HWND editor, Trace trace);
    void settings(MotionMode mode);
    void input(UINT message);
    void stop(const char* reason);
    void wait(NoteId current);
    void paintMarker() const;

    // Capture before replacing the model. Present only after the live editor is ready.
    void capture(Effect effect, NoteId target, const Surface& paper, const EditorDocument& doc,
                 bool reverse = false);
    void chrome(Effect effect, NoteId target, int width, HBRUSH background, bool entering);
    void present(NoteId current);
    void mark(NoteId target, const Surface& paper, const EditorDocument& doc, TextRange range, bool highlight);
    void deviceLost();
    void simulateFailure(bool pressure);
    // True when Full motion is in effect after Follow Windows, high contrast and remote sessions.
    bool animated() const { return mode_ == MotionMode::full && !deviceLost_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM w, LPARAM l);
    bool prepare(Effect effect, NoteId target, RECT bounds, bool reverse);
    void event(const char* label, long long value = 0) const;
    void frame();
    bool paint(HDC dc) const;
    void ranges(TextRange range, int lineHeight);

    HWND owner_{}, editor_{}, overlay_{};
    HBITMAP bitmap_{};
    HDC snapshot_{};
    RECT bounds_{};
    std::array<RECT, 128> lines_{};
    int count_{}, width_{}, height_{}, dip_{}, duration_{}, slow_{};
    bool reverse_{}, failed_{}, simplify_{}, deviceLost_{}, pressure_{}, staticMark_{};
    MotionMode mode_{};
    Effect effect_{};
    NoteId target_{};
    HANDLE timer_{};
    UINT_PTR generation_{};
    unsigned allocated_{};
    Clock::time_point start_{}, last_{};
    double progress_{};
    Trace trace_;
};
}
