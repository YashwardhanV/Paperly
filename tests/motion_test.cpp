#include "motion.h"
#include <limits>
using namespace paperly;
using enum MotionMode;

static_assert(Motion::resolve(windows, true, false) == full);
static_assert(Motion::resolve(windows, false, false) == off);
static_assert(Motion::resolve(full, false, false) == full);
static_assert(Motion::resolve(off, true, false) == off);
static_assert(Motion::resolve(reduced, true, false) == reduced);
static_assert(Motion::resolve(full, true, true) == off);
static_assert(Motion::bytes(0, 1080) == 0);
static_assert(Motion::bytes(1920, 1080) == 1921 * 1080 * 4);
static_assert(Motion::bytes(2047, 1536) == Motion::budget);
static_assert(Motion::bytes(2048, 1536) == 0);
static_assert(Motion::bytes(3840, 2160) == 0);
static_assert(Motion::bytes(INT_MAX, INT_MAX) == 0);

int main() {
    for (int height = 1; height <= 8192; ++height) {
        const int width = Motion::budget / 4 / height - 1;
        if (!Motion::bytes(width, height) || Motion::bytes(width + 1, height)) return 1;
    }
}
