#pragma once

#include <stdexcept>

namespace paperly {
enum class StoreProblem { busy, full, access, conflict, invalid, other };

class StoreError : public std::runtime_error {
public:
    explicit StoreError(StoreProblem reason)
        : std::runtime_error("Paperly storage operation failed"), problem(reason) {}
    StoreProblem problem;
};
}
