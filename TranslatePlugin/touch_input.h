#pragma once

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include <vector>

extern "C" {
#include "fbink.h"
}

#include "geometry.h"

namespace translate_plugin {

struct Gesture {
    int start_x = -1;
    int start_y = -1;
    int end_x = -1;
    int end_y = -1;
    int delta_y = 0;
    bool moved = false;
};

enum class InputResult {
    Gesture,
    SleepRequested,
    Error
};

struct PowerInputDevice {
    int fd;
    INPUT_DEVICE_TYPE_T type;
};

class TouchInput {
public:
    TouchInput() = default;
    TouchInput(const TouchInput&) = delete;
    TouchInput& operator=(const TouchInput&) = delete;

    ~TouchInput() { close_device(); }

    bool open_device(const FBInkState& state) {
        size_t count = 0;
        FBInkInputDevice* devices =
            fbink_input_scan(INPUT_TOUCHSCREEN, 0, NO_RECAP, &count);
        if (!devices) return false;

        for (size_t i = 0; i < count; ++i) {
            if (devices[i].matched && devices[i].fd >= 0 && fd_ < 0) {
                fd_ = devices[i].fd;
                devices[i].fd = -1;
            }
            if (devices[i].fd >= 0) close(devices[i].fd);
        }
        std::free(devices);
        if (fd_ < 0) return false;

        if (ioctl(fd_, EVIOCGRAB, 1) < 0) {
            std::fprintf(stderr, "Unable to exclusively grab touchscreen: %s\n",
                         std::strerror(errno));
            close_device();
            return false;
        }

        state_ = state;
        has_x_ = get_axis(ABS_MT_POSITION_X, ABS_X, x_info_);
        has_y_ = get_axis(ABS_MT_POSITION_Y, ABS_Y, y_info_);
        if (!open_sleep_devices()) {
            std::fprintf(stderr, "Unable to monitor the power button or sleep cover\n");
            close_device();
            return false;
        }
        return true;
    }

    InputResult next_gesture(Gesture& gesture) {
        std::vector<pollfd> descriptors;
        descriptors.reserve(power_devices_.size() + 1);
        descriptors.push_back({fd_, POLLIN, 0});
        for (const PowerInputDevice& device : power_devices_) {
            descriptors.push_back({device.fd, POLLIN, 0});
        }

        timespec previous_boottime {};
        timespec previous_monotonic {};
        if (!read_clocks(previous_boottime, previous_monotonic)) {
            std::fprintf(stderr, "Unable to read system clocks for sleep detection\n");
            return InputResult::Error;
        }

        while (true) {
            int ready;
            do {
                ready = poll(descriptors.data(), descriptors.size(), 500);
            } while (ready < 0 && errno == EINTR);
            if (ready < 0) return InputResult::Error;

            timespec current_boottime {};
            timespec current_monotonic {};
            if (!read_clocks(current_boottime, current_monotonic)) {
                std::fprintf(stderr, "Unable to read system clocks for sleep detection\n");
                return InputResult::Error;
            }
            const int64_t sleep_gap =
                elapsed_ns(previous_boottime, current_boottime) -
                elapsed_ns(previous_monotonic, current_monotonic);
            previous_boottime = current_boottime;
            previous_monotonic = current_monotonic;
            if (sleep_gap > 1000000000LL) return InputResult::SleepRequested;
            if (ready == 0) continue;

            for (size_t i = 1; i < descriptors.size(); ++i) {
                if (descriptors[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    std::fprintf(stderr, "Power/sleep input stopped unexpectedly\n");
                    return InputResult::Error;
                }
                if (!(descriptors[i].revents & POLLIN)) continue;

                input_event event {};
                while (true) {
                    const ssize_t bytes = read(descriptors[i].fd, &event, sizeof(event));
                    if (bytes == static_cast<ssize_t>(sizeof(event))) {
                        if (event.type == EV_KEY && event.value > 0 &&
                            ((power_devices_[i - 1].type & INPUT_POWER_BUTTON) ||
                             event.code == KEY_POWER || event.code == KEY_SLEEP ||
                             event.code == KEY_SUSPEND || event.code == KEY_H)) {
                            return InputResult::SleepRequested;
                        }
                        continue;
                    }
                    if (bytes < 0 && errno == EINTR) continue;
                    if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                    if (bytes < 0) {
                        std::fprintf(stderr, "Power/sleep input read failed: %s\n",
                                     std::strerror(errno));
                        return InputResult::Error;
                    }
                    break;
                }
            }

            if (descriptors[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                return InputResult::Error;
            }
            if (!(descriptors[0].revents & POLLIN)) continue;

            input_event event {};
            while (true) {
                const ssize_t bytes = read(fd_, &event, sizeof(event));
                if (bytes == static_cast<ssize_t>(sizeof(event))) {
                    if (consume(event, gesture)) return InputResult::Gesture;
                    continue;
                }
                if (bytes < 0 && errno == EINTR) continue;
                if (bytes < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                if (bytes < 0) {
                    std::fprintf(stderr, "Touchscreen read failed: %s\n",
                                 std::strerror(errno));
                    return InputResult::Error;
                }
                break;
            }
        }
    }

private:
    static bool read_clocks(timespec& boottime, timespec& monotonic) {
        return clock_gettime(CLOCK_BOOTTIME, &boottime) == 0 &&
               clock_gettime(CLOCK_MONOTONIC, &monotonic) == 0;
    }

    static int64_t elapsed_ns(const timespec& start, const timespec& end) {
        return static_cast<int64_t>(end.tv_sec - start.tv_sec) * 1000000000LL +
               end.tv_nsec - start.tv_nsec;
    }

    bool open_sleep_devices() {
        size_t count = 0;
        FBInkInputDevice* devices =
            fbink_input_scan(INPUT_POWER_BUTTON | INPUT_SLEEP_COVER | INPUT_KEY, 0,
                             NO_RECAP, &count);
        if (!devices) return false;

        for (size_t i = 0; i < count; ++i) {
            if (devices[i].matched && devices[i].fd >= 0) {
                power_devices_.push_back({devices[i].fd, devices[i].type});
                devices[i].fd = -1;
            }
            if (devices[i].fd >= 0) close(devices[i].fd);
        }
        std::free(devices);
        return !power_devices_.empty();
    }

    static bool get_axis(int fd, unsigned int mt_code, unsigned int code,
                         input_absinfo& info) {
        if (ioctl(fd, EVIOCGABS(mt_code), &info) == 0 &&
            info.maximum > info.minimum) return true;
        return ioctl(fd, EVIOCGABS(code), &info) == 0 &&
               info.maximum > info.minimum;
    }

    bool get_axis(unsigned int mt_code, unsigned int code, input_absinfo& info) const {
        return get_axis(fd_, mt_code, code, info);
    }

    static int scale(int value, const input_absinfo& info, bool valid, int extent) {
        if (!valid || extent <= 1) return value;
        const long long range = static_cast<long long>(info.maximum) - info.minimum;
        const long long clamped = std::max<long long>(info.minimum,
            std::min<long long>(info.maximum, value));
        return static_cast<int>((clamped - info.minimum) * (extent - 1) / range);
    }

    struct Transform {
        bool swap;
        bool mirror_x;
        bool mirror_y;
    };

    Transform transform(bool touch_up) const {
        Transform value {state_.touch_swap_axes, state_.touch_mirror_x,
                         state_.touch_mirror_y};
        if (touch_up && state_.device_id == DEVICE_KOBO_TOUCH_B) {
            value.swap = !value.swap;
            value.mirror_x = !value.mirror_x;
        }
        switch (fbink_rota_native_to_canonical(state_.current_rota)) {
            case FB_ROTATE_CW:
                value.swap = !value.swap;
                value.mirror_y = !value.mirror_y;
                break;
            case FB_ROTATE_UD:
                value.mirror_x = !value.mirror_x;
                value.mirror_y = !value.mirror_y;
                break;
            case FB_ROTATE_CCW:
                value.swap = !value.swap;
                value.mirror_x = !value.mirror_x;
                break;
            default:
                break;
        }
        return value;
    }

    void map_point(int& x, int& y, bool touch_up) const {
        const Transform orientation = transform(touch_up);
        const int screen_width = static_cast<int>(state_.screen_width);
        const int screen_height = static_cast<int>(state_.screen_height);
        x = scale(x, x_info_, has_x_, orientation.swap ? screen_height : screen_width);
        y = scale(y, y_info_, has_y_, orientation.swap ? screen_width : screen_height);
        if (orientation.swap) std::swap(x, y);
        if (orientation.mirror_x) x = screen_width - 1 - x;
        if (orientation.mirror_y) y = screen_height - 1 - y;
        x = std::max(0, std::min(screen_width - 1, x));
        y = std::max(0, std::min(screen_height - 1, y));
    }

    bool consume(const input_event& event, Gesture& gesture) {
        if (event.type == EV_ABS) {
            if (event.code == ABS_MT_POSITION_X || event.code == ABS_X) x_ = event.value;
            else if (event.code == ABS_MT_POSITION_Y || event.code == ABS_Y) y_ = event.value;
            else if (event.code == ABS_MT_TRACKING_ID) {
                if (event.value >= 0) begin_touch();
                else finish_touch();
            } else if (event.code == ABS_PRESSURE || event.code == ABS_MT_PRESSURE) {
                if (event.value > 0) begin_touch();
                else finish_touch();
            }
        } else if (event.type == EV_KEY && event.code == BTN_TOUCH) {
            if (event.value > 0) begin_touch();
            else finish_touch();
        } else if (event.type == EV_SYN && event.code == SYN_REPORT) {
            if (touching_ && start_pending_ && x_ >= 0 && y_ >= 0) {
                start_x_ = x_;
                start_y_ = y_;
                start_pending_ = false;
            }
            if (release_pending_) {
                release_pending_ = false;
                if (x_ >= 0 && y_ >= 0 && start_x_ >= 0 && start_y_ >= 0) {
                    gesture = {start_x_, start_y_, x_, y_};
                    map_point(gesture.start_x, gesture.start_y, false);
                    map_point(gesture.end_x, gesture.end_y, true);
                    gesture.delta_y = gesture.end_y - gesture.start_y;
                    gesture.moved = std::abs(gesture.end_x - gesture.start_x) > 12 ||
                                    std::abs(gesture.delta_y) > 12;
                    start_x_ = start_y_ = -1;
                    return true;
                }
            }
        }
        return false;
    }

    void begin_touch() {
        if (touching_) return;
        touching_ = true;
        start_pending_ = true;
        start_x_ = start_y_ = -1;
    }

    void finish_touch() {
        if (!touching_) return;
        touching_ = false;
        release_pending_ = true;
    }

    void close_device() {
        for (const PowerInputDevice& device : power_devices_) {
            close(device.fd);
        }
        power_devices_.clear();
        if (fd_ >= 0) {
            ioctl(fd_, EVIOCGRAB, 0);
            close(fd_);
            fd_ = -1;
        }
    }

    int fd_ = -1;
    std::vector<PowerInputDevice> power_devices_;
    FBInkState state_ {};
    input_absinfo x_info_ {};
    input_absinfo y_info_ {};
    bool has_x_ = false;
    bool has_y_ = false;
    int x_ = -1;
    int y_ = -1;
    int start_x_ = -1;
    int start_y_ = -1;
    bool touching_ = false;
    bool start_pending_ = false;
    bool release_pending_ = false;
};

} // namespace translate_plugin
