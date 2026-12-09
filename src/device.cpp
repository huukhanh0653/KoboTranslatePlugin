#include "device.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <stdexcept>
#include <sys/ioctl.h>
#include <system_error>
#include <unistd.h>

namespace {

void requireFbInk(int result, const char* message) {
    if (result < 0) throw std::runtime_error(std::string(message) + " (FBInk " + std::to_string(result) + ")");
}

[[noreturn]] void inputError(const std::string& message) {
    throw std::system_error(errno, std::generic_category(), message);
}

bool sameBounds(Rectangle first, Rectangle second) {
    return first.x == second.x && first.y == second.y &&
           first.width == second.width && first.height == second.height;
}

class InputDevice {
public:
    explicit InputDevice(const std::filesystem::path& path)
        : path_(path), descriptor_(open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)) {}
    ~InputDevice() {
        if (descriptor_ >= 0) close(descriptor_);  // Closing evdev also releases EVIOCGRAB.
    }
    InputDevice(const InputDevice&) = delete;
    InputDevice& operator=(const InputDevice&) = delete;

    bool readable() const { return descriptor_ >= 0; }
    int descriptor() const { return descriptor_; }
    const std::filesystem::path& path() const { return path_; }

    bool has(unsigned type, unsigned code) const {
        std::array<unsigned char, (KEY_MAX + 8) / 8> bits{};
        return ioctl(descriptor_, EVIOCGBIT(type, bits.size()), bits.data()) >= 0 &&
               code / 8 < bits.size() && (bits[code / 8] & (1U << (code % 8))) != 0;
    }

    bool directTouch() const {
        std::array<unsigned char, (INPUT_PROP_MAX + 8) / 8> bits{};
        return ioctl(descriptor_, EVIOCGPROP(bits.size()), bits.data()) >= 0 &&
               (bits[INPUT_PROP_DIRECT / 8] & (1U << (INPUT_PROP_DIRECT % 8))) != 0;
    }

    bool hasCoordinates() const {
        return (has(EV_ABS, ABS_MT_POSITION_X) && has(EV_ABS, ABS_MT_POSITION_Y)) ||
               (has(EV_ABS, ABS_X) && has(EV_ABS, ABS_Y));
    }

    void grab() const {
        if (ioctl(descriptor_, EVIOCGRAB, 1) < 0) inputError("Cannot lock input device " + path_.string());
    }

private:
    std::filesystem::path path_;
    int descriptor_;
};

struct Axis {
    int minimum = 0, maximum = 0, value = 0;

    int toPixel(int position, int pixels) const {
        const auto offset = 1LL * std::clamp(position, minimum, maximum) - minimum;
        return static_cast<int>(offset * (pixels - 1) / (1LL * maximum - minimum));
    }
};

Axis readAxis(int descriptor, unsigned code) {
    input_absinfo information{};
    if (ioctl(descriptor, EVIOCGABS(code), &information) < 0) inputError("Cannot read touch calibration");
    if (information.maximum <= information.minimum) throw std::runtime_error("Invalid touch calibration");
    return {information.minimum, information.maximum, information.value};
}

}  // namespace

Framebuffer::Framebuffer() : descriptor_(fbink_open()) {
    requireFbInk(descriptor_, "Cannot open the Kobo framebuffer");
    config_.is_quiet = true;
    config_.no_viewport = true;
    config_.ignore_alpha = true;
    const int status = fbink_init(descriptor_, &config_);
    if (status < 0) {
        fbink_close(descriptor_);
        requireFbInk(status, "Cannot initialize FBInk");
    }
    fbink_get_state(&config_, &state_);
}

Framebuffer::~Framebuffer() {
    try {
        restore();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
    }
    discardSnapshot();
    fbink_close(descriptor_);
}

void Framebuffer::discardSnapshot() noexcept {
    if (snapshot_.data) fbink_free_dump_data(&snapshot_);
}

bool Framebuffer::updateState() {
    const int changes = fbink_reinit(descriptor_, &config_);
    requireFbInk(changes, "Cannot query the Kobo framebuffer");
    if (changes == 0) return false;

    // The saved pixels belong to the previous layout or pixel format.
    discardSnapshot();
    fbink_get_state(&config_, &state_);
    return true;
}

void Framebuffer::restore() {
    if (!snapshot_.data) return;
    requireFbInk(fbink_restore(descriptor_, &config_, &snapshot_), "Cannot restore the book page");
    discardSnapshot();
}

void Framebuffer::present(const TranslationPopup& popup) {
    const auto bounds = popup.bounds();
    if (state_.is_sunxi) throw std::runtime_error("This device does not expose Nickel's framebuffer to FBInk");
    if (!snapshot_.data || !sameBounds(snapshotBounds_, bounds)) {
        restore();
        requireFbInk(fbink_region_dump(descriptor_, static_cast<short>(bounds.x), static_cast<short>(bounds.y),
                                     static_cast<uint16_t>(bounds.width), static_cast<uint16_t>(bounds.height),
                                     &config_, &snapshot_), "Cannot save the book page");
        snapshotBounds_ = bounds;
    }
    const auto frame = popup.render();
    requireFbInk(fbink_print_raw_data(descriptor_, frame.pixels().data(), bounds.width, bounds.height,
                                     frame.pixels().size(), static_cast<short>(bounds.x),
                                     static_cast<short>(bounds.y), &config_), "Cannot show the translation popup");
}

struct ModalInput::Devices {
    std::vector<std::unique_ptr<InputDevice>> handles;
    InputDevice* touch = nullptr;
    Axis xAxis, yAxis;
    int xCode = ABS_X, yCode = ABS_Y;
    int width = 0, height = 0, slot = 0, activeSlot = -1;
    bool tracking = false, touchMajor = false;
    bool swapAxes = false, mirrorX = false, mirrorY = false;
    bool down = false, dropped = false;
    std::vector<Point> slotPositions;
    Point singleTouch{};
    std::optional<Point> start, last;
    std::array<input_event, 32> pending{};
    size_t nextEvent = 0, eventCount = 0;

    Point position(Point raw) const {
        const int first = swapAxes ? yAxis.toPixel(raw.y, width) : xAxis.toPixel(raw.x, width);
        const int second = swapAxes ? xAxis.toPixel(raw.x, height) : yAxis.toPixel(raw.y, height);
        return {mirrorX ? width - 1 - first : first, mirrorY ? height - 1 - second : second};
    }

    void clearContact() {
        down = false;
        activeSlot = -1;
        start.reset();
        last.reset();
    }

    void syncPositions() {
        if (!tracking) {
            singleTouch = {readAxis(touch->descriptor(), xCode).value, readAxis(touch->descriptor(), yCode).value};
            return;
        }

        // Type B reports changes only. Keep the coordinates when the same slot is reused.
        input_absinfo info{};
        if (ioctl(touch->descriptor(), EVIOCGABS(ABS_MT_SLOT), &info) < 0) inputError("Cannot read touch slots");
        if (info.minimum != 0 || info.maximum < 0 || info.maximum > 255) {
            throw std::runtime_error("Invalid touch slot range");
        }
        slot = info.value;
        slotPositions.resize(static_cast<size_t>(info.maximum) + 1);
        std::vector<int> values(slotPositions.size() + 1);
        for (const int axis : {xCode, yCode}) {
            values[0] = axis;
            if (ioctl(touch->descriptor(), EVIOCGMTSLOTS(values.size() * sizeof(int)), values.data()) < 0) {
                inputError("Cannot read touch slot positions");
            }
            for (size_t index = 0; index < slotPositions.size(); ++index) {
                auto& point = slotPositions[index];
                (axis == xCode ? point.x : point.y) = values[index + 1];
            }
        }
    }

    std::optional<Gesture> consume(const input_event& event) {
        if (event.type == EV_SYN && event.code == SYN_DROPPED) {
            clearContact();
            dropped = true;
        }
        if (dropped) {
            if (event.type == EV_SYN && event.code == SYN_REPORT) {
                syncPositions();
                dropped = false;
            }
            return {};
        }

        if (event.type == EV_ABS && event.code == ABS_MT_SLOT) {
            slot = event.value;
        } else if (event.type == EV_ABS && tracking && event.code == ABS_MT_TRACKING_ID) {
            if (!down && !start && event.value >= 0 && slot >= 0 && static_cast<size_t>(slot) < slotPositions.size()) {
                activeSlot = slot;
                down = true;
            } else if (slot == activeSlot && event.value < 0) {
                down = false;
            }
        } else if (!tracking && event.type == EV_KEY && event.code == BTN_TOUCH) {
            down = event.value != 0;
        } else if (!tracking && touchMajor && event.type == EV_ABS && event.code == ABS_MT_TOUCH_MAJOR) {
            down = event.value != 0;
        } else if (event.type == EV_ABS && (event.code == xCode || event.code == yCode)) {
            if (!tracking || (slot >= 0 && static_cast<size_t>(slot) < slotPositions.size())) {
                auto& point = tracking ? slotPositions[static_cast<size_t>(slot)] : singleTouch;
                (event.code == xCode ? point.x : point.y) = event.value;
            }
        }

        if (event.type != EV_SYN || event.code != SYN_REPORT) return {};
        if (down) {
            last = position(tracking ? slotPositions[static_cast<size_t>(activeSlot)] : singleTouch);
            if (!start) start = last;
        } else if (!down) {
            std::optional<Gesture> gesture;
            if (start && last) {
                gesture = Gesture{*start, tracking ? *last : position(singleTouch)};
            }
            clearContact();
            return gesture;
        }
        return {};
    }
};

ModalInput::ModalInput(const Settings::Input& settings, const FBInkState& screen)
    : devices_(std::make_unique<Devices>()) {
    auto& devices = *devices_;
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(settings.deviceDirectory)) {
        if (entry.path().filename().string().rfind("event", 0) == 0) paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    if (!settings.touchDevice.empty()) {
        const std::filesystem::path explicitPath(settings.touchDevice);
        paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const auto& path) {
            std::error_code error;
            return std::filesystem::equivalent(path, explicitPath, error);
        }), paths.end());
        paths.insert(paths.begin(), explicitPath);
    }

    for (const auto& path : paths) {
        auto device = std::make_unique<InputDevice>(path);
        if (!device->readable()) inputError("Cannot read input device " + path.string());

        const bool pen = device->has(EV_KEY, BTN_TOOL_PEN) || device->has(EV_KEY, BTN_STYLUS);
        const bool touchPanel = device->hasCoordinates() && !pen &&
            (device->directTouch() || device->has(EV_KEY, BTN_TOUCH) ||
             device->has(EV_ABS, ABS_MT_TRACKING_ID));
        const bool selected = settings.touchDevice.empty() ? touchPanel : path == settings.touchDevice;
        const bool readerKeys = std::any_of(settings.readerKeys.begin(), settings.readerKeys.end(),
            [&](int code) { return device->has(EV_KEY, static_cast<unsigned>(code)); });

        if (selected && !devices.touch) {
            if (!device->hasCoordinates()) throw std::runtime_error("Configured touch device has no position axes");
            devices.touch = device.get();
        }
        if (selected || touchPanel || pen || readerKeys) {
            device->grab();
            devices.handles.push_back(std::move(device));
        }
    }
    if (!devices.touch) throw std::runtime_error("No touchscreen found. Check input.touch_device.");

    if (devices.touch->has(EV_ABS, ABS_MT_POSITION_X) && devices.touch->has(EV_ABS, ABS_MT_POSITION_Y)) {
        devices.xCode = ABS_MT_POSITION_X;
        devices.yCode = ABS_MT_POSITION_Y;
        devices.tracking = devices.touch->has(EV_ABS, ABS_MT_SLOT) && devices.touch->has(EV_ABS, ABS_MT_TRACKING_ID);
        devices.touchMajor = !devices.touch->has(EV_KEY, BTN_TOUCH) && devices.touch->has(EV_ABS, ABS_MT_TOUCH_MAJOR);
    }
    if (!devices.tracking && !devices.touchMajor && !devices.touch->has(EV_KEY, BTN_TOUCH)) {
        throw std::runtime_error("Unsupported touchscreen contact protocol");
    }
    devices.xAxis = readAxis(devices.touch->descriptor(), devices.xCode);
    devices.yAxis = readAxis(devices.touch->descriptor(), devices.yCode);
    devices.syncPositions();
    setScreen(screen);
}

ModalInput::~ModalInput() = default;

void ModalInput::setScreen(const FBInkState& screen) {
    auto& devices = *devices_;
    devices.width = static_cast<int>(screen.screen_width);
    devices.height = static_cast<int>(screen.screen_height);
    devices.swapAxes = screen.touch_swap_axes;
    devices.mirrorX = screen.touch_mirror_x;
    devices.mirrorY = screen.touch_mirror_y;

    // FBInk reports the panel transform in canonical upright coordinates.
    switch (fbink_rota_native_to_canonical(screen.current_rota)) {
        case FB_ROTATE_CW:
            devices.swapAxes = !devices.swapAxes;
            devices.mirrorY = !devices.mirrorY;
            break;
        case FB_ROTATE_UD:
            devices.mirrorX = !devices.mirrorX;
            devices.mirrorY = !devices.mirrorY;
            break;
        case FB_ROTATE_CCW:
            devices.swapAxes = !devices.swapAxes;
            devices.mirrorX = !devices.mirrorX;
            break;
    }
    devices.clearContact();
}

std::optional<Gesture> ModalInput::waitForGesture(int timeoutMilliseconds) {
    auto& devices = *devices_;
    if (devices.nextEvent == devices.eventCount) {
        pollfd readable{devices.touch->descriptor(), POLLIN, 0};
        const int ready = poll(&readable, 1, timeoutMilliseconds);
        if (ready < 0 && errno != EINTR) inputError("Touch polling failed");
        if (ready <= 0) return {};
        if (readable.revents & (POLLERR | POLLHUP | POLLNVAL)) throw std::runtime_error("Touchscreen disconnected");
        const auto count = read(readable.fd, devices.pending.data(), sizeof(devices.pending));
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) return {};
        if (count < 0) inputError("Cannot read touch input");
        if (count == 0 || count % sizeof(input_event) != 0) throw std::runtime_error("Invalid touch event stream");
        devices.nextEvent = 0;
        devices.eventCount = static_cast<size_t>(count) / sizeof(input_event);
    }
    while (devices.nextEvent < devices.eventCount) {
        if (auto gesture = devices.consume(devices.pending[devices.nextEvent++])) return gesture;
    }
    return {};
}
