#pragma once

#include "platform.h"

#include <string>
#include <thread>

namespace paperly {
constexpr UINT activationMessage = WM_APP + 1;
enum class Launch : unsigned char { normal = 1, quick = 2 };

class Activation {
public:
    explicit Activation(const std::wstring& profile);
    ~Activation();
    bool primary() const { return primary_; }
    bool forward(Launch command) const;
    void listen(HWND window);
    void stop();

private:
    void serve(HANDLE pipe, HWND window);

    std::wstring name_;
    std::wstring acl_;
    Handle mutex_;
    bool primary_;
    Handle stop_;
    std::thread thread_;
};
}
