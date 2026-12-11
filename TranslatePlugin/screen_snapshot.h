#pragma once

#include <cstdio>

extern "C" {
#include "fbink.h"
}

#include "geometry.h"

namespace translate_plugin {

class ScreenSnapshot {
public:
    ScreenSnapshot() = default;
    ScreenSnapshot(const ScreenSnapshot&) = delete;
    ScreenSnapshot& operator=(const ScreenSnapshot&) = delete;

    ~ScreenSnapshot() { release(); }

    bool capture(int framebuffer, const Rect& rect) {
        FBInkRect area {
            static_cast<unsigned short>(rect.x),
            static_cast<unsigned short>(rect.y),
            static_cast<unsigned short>(rect.width),
            static_cast<unsigned short>(rect.height)
        };
        if (fbink_rect_dump(framebuffer, &area, &dump_) < 0) {
            std::fprintf(stderr, "Failed to save framebuffer under popup\n");
            return false;
        }
        captured_ = true;
        return true;
    }

    bool restore_and_refresh(int framebuffer, const FBInkConfig& config) {
        if (!captured_) return true;

        bool success = true;
        if (fbink_restore(framebuffer, &config, &dump_) < 0) {
            std::fprintf(stderr, "Failed to restore framebuffer after popup\n");
            success = false;
        } else if (fbink_refresh(framebuffer, dump_.area.top, dump_.area.left,
                                 dump_.area.width, dump_.area.height,
                                 &config) < 0) {
            std::fprintf(stderr, "Failed to refresh restored framebuffer region\n");
            success = false;
        }
        if (!release()) success = false;
        return success;
    }

private:
    bool release() {
        if (!captured_) return true;
        captured_ = false;
        if (fbink_free_dump_data(&dump_) < 0) {
            std::fprintf(stderr, "Failed to release framebuffer snapshot\n");
            return false;
        }
        return true;
    }

    FBInkDump dump_ {};
    bool captured_ = false;
};

} // namespace translate_plugin
