#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

extern "C" {
#include "fbink.h"
}

#include "utils.h"
#include "text_display.h"

using namespace std;

namespace {

struct Rect {
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
};

int open_touch_fd() {

    const char* devs[] = {
        "/dev/input/event1",
        "/dev/input/event0",
        "/dev/input/event2",
        "/dev/input/event3"
    };

    for (const char* dev : devs) {
        int fd = open(dev, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) return fd;
    }

    return -1;
}

bool point_in_rect(int px, int py, uint16_t rx, uint16_t ry, uint16_t rw, uint16_t rh, int pad = 0) {
    return px >= static_cast<int>(rx) - pad &&
           px <= static_cast<int>(rx + rw) + pad &&
           py >= static_cast<int>(ry) - pad &&
           py <= static_cast<int>(ry + rh) + pad;
}

void draw_rect_border(int fbfd, const FBInkConfig& base_cfg, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t thickness) {
    if (w < thickness * 2 || h < thickness * 2) return;
    FBInkConfig border_cfg = base_cfg;
    border_cfg.is_inverted = true;

    FBInkRect top { .left = x, .top = y, .width = w, .height = thickness };
    FBInkRect bot { .left = x, .top = static_cast<uint16_t>(y + h - thickness), .width = w, .height = thickness };
    FBInkRect left { .left = x, .top = y, .width = thickness, .height = h };
    FBInkRect right { .left = static_cast<uint16_t>(x + w - thickness), .top = y, .width = thickness, .height = h };

    fbink_cls(fbfd, &border_cfg, &top, false);
    fbink_cls(fbfd, &border_cfg, &bot, false);
    fbink_cls(fbfd, &border_cfg, &left, false);
    fbink_cls(fbfd, &border_cfg, &right, false);
}

void draw_scrollbar(int fbfd,
                    const FBInkConfig& base_cfg,
                    const Rect& sb,
                    int total_lines,
                    int visible_lines,
                    int scroll_offset) {
    if (total_lines <= visible_lines || visible_lines <= 0 || sb.h < 12) return;

    FBInkConfig bg_cfg = base_cfg;
    bg_cfg.is_inverted = false;
    FBInkRect clear_r { .left = sb.x, .top = sb.y, .width = sb.w, .height = sb.h };
    fbink_cls(fbfd, &bg_cfg, &clear_r, false);

    FBInkConfig track_cfg = base_cfg;
    track_cfg.is_inverted = true;
    uint16_t track_w = 4;
    uint16_t track_x = static_cast<uint16_t>(sb.x + (sb.w > track_w ? (sb.w - track_w) / 2 : 0));
    FBInkRect track_r { .left = track_x, .top = sb.y, .width = track_w, .height = sb.h };
    fbink_cls(fbfd, &track_cfg, &track_r, false);

    int max_scroll = max(1, total_lines - visible_lines);
    int clamped_offset = clamp(scroll_offset, 0, max_scroll);

    uint16_t thumb_h = static_cast<uint16_t>(
        max(18, (sb.h * visible_lines) / max(1, total_lines))
    );
    thumb_h = min(thumb_h, sb.h);

    uint16_t travel = static_cast<uint16_t>(sb.h > thumb_h ? sb.h - thumb_h : 0);
    uint16_t thumb_y = static_cast<uint16_t>(sb.y + (travel * clamped_offset) / max_scroll);

    uint16_t thumb_w = max<uint16_t>(10, sb.w > 4 ? static_cast<uint16_t>(sb.w - 4) : sb.w);
    uint16_t thumb_x = static_cast<uint16_t>(sb.x + (sb.w > thumb_w ? (sb.w - thumb_w) / 2 : 0));
    FBInkRect thumb_r { .left = thumb_x, .top = thumb_y, .width = thumb_w, .height = thumb_h };
    fbink_cls(fbfd, &track_cfg, &thumb_r, false);
}

void draw_content_and_scrollbar(int fbfd,
                                const FBInkConfig& base_cfg,
                                uint16_t cell_w,
                                uint16_t cell_h,
                                uint16_t line_step,
                                const Rect& text_area,
                                const Rect& sb,
                                const vector<string>& lines,
                                int visible_lines,
                                int scroll_offset) {
    FBInkConfig bg_cfg = base_cfg;
    bg_cfg.is_inverted = false;
    FBInkRect clear_txt { .left = text_area.x, .top = text_area.y, .width = text_area.w, .height = text_area.h };
    fbink_cls(fbfd, &bg_cfg, &clear_txt, false);

    int total = static_cast<int>(lines.size());
    int count = min(visible_lines, max(0, total - scroll_offset));
    uint16_t block_h = static_cast<uint16_t>(count * static_cast<int>(line_step));
    uint16_t start_y = static_cast<uint16_t>(
        text_area.y + (text_area.h > block_h ? (text_area.h - block_h) / 2 : 0)
    );

    for (int i = 0; i < count; ++i) {
        const string& s = lines[static_cast<size_t>(scroll_offset + i)];
        uint16_t line_w_px = static_cast<uint16_t>(s.size() * static_cast<size_t>(cell_w));
        uint16_t line_x_px = static_cast<uint16_t>(
            text_area.x + (text_area.w > line_w_px ? (text_area.w - line_w_px) / 2 : 0)
        );
        uint16_t line_y_px = static_cast<uint16_t>(start_y + static_cast<uint16_t>(i) * line_step);

        FBInkConfig line_cfg = base_cfg;
        line_cfg.halign = NONE;
        line_cfg.valign = NONE;
        line_cfg.col = static_cast<uint16_t>(line_x_px / cell_w);
        line_cfg.row = static_cast<uint16_t>(line_y_px / cell_h);
        fbink_print(fbfd, s.c_str(), &line_cfg);
    }

    draw_scrollbar(fbfd, base_cfg, sb, total, visible_lines, scroll_offset);
    fbink_refresh(fbfd, text_area.y, text_area.x,
                  static_cast<uint16_t>((sb.x + sb.w) - text_area.x),
                  text_area.h, &base_cfg);
}

} // namespace

int main(int argc, char* argv[]) {
    string msg = (argc > 1 && argv[1][0] != '\0')
        ? string(argv[1])
        : string(
            "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
            "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
             "Day la doan van ban dai dung de kiem tra scroll-bar tren Kobo Libra Colour. "
            "Khi so dong vuot qua pham vi hien thi cua khung pop-up, thanh scroll-bar o ben phai "
            "se xuat hien va cho phep cham cuon len xuong de doc het noi dung ma khong bi tran khung."
        );

    FBInkConfig cfg {};
    cfg.wfm_mode = WFM_GL16;
    cfg.is_flashing = true;
    cfg.is_quiet = true;
    cfg.no_refresh = true;
    cfg.fontmult = 3;

    int fbfd = fbink_open();
    if (fbfd < 0) return 1;
    if (fbink_init(fbfd, &cfg) < 0) {
        fbink_close(fbfd);
        return 1;
    }

    FBInkState state {};
    fbink_get_state(&cfg, &state);

    uint16_t w = state.screen_width > 0 ? state.screen_width : 1264;
    uint16_t h = state.screen_height > 0 ? state.screen_height : 1680;
    uint16_t gw = state.glyph_width > 0 ? state.glyph_width : 8;
    uint16_t gh = state.glyph_height > 0 ? state.glyph_height : 8;

    uint16_t cell_w = max<uint16_t>(1, static_cast<uint16_t>(gw * cfg.fontmult));
    uint16_t cell_h = max<uint16_t>(1, static_cast<uint16_t>(gh * cfg.fontmult));
    uint16_t line_step = static_cast<uint16_t>(cell_h + 6);

    uint16_t min_w = static_cast<uint16_t>(w * 0.45);
    uint16_t max_w = static_cast<uint16_t>(w * 0.90);
    uint16_t min_h = static_cast<uint16_t>(h * 0.16);
    uint16_t max_h = static_cast<uint16_t>(h * 0.65);

    uint16_t btn_size = 56;
    uint16_t sb_w = 18;
    uint16_t pad_x = 28;
    uint16_t pad_y = 24;

    int usable_w_max = static_cast<int>(max_w) - static_cast<int>(pad_x * 2) - static_cast<int>(btn_size) - static_cast<int>(sb_w) - 24;
    int max_cols = max(8, usable_w_max / static_cast<int>(cell_w));

    vector<string> lines = wrap_text(msg, max_cols, kMaxLines);
    if (lines.empty()) lines.emplace_back("Empty");

    int longest_len = 0;
    for (const auto& s : lines) {
        longest_len = max(longest_len, static_cast<int>(s.size()));
    }

    uint16_t content_w = static_cast<uint16_t>(longest_len * static_cast<int>(cell_w));
    uint16_t box_w = clamp<uint16_t>(
        static_cast<uint16_t>(content_w + pad_x * 2 + btn_size + sb_w + 24),
        min_w, max_w
    );

    int max_inner_h = static_cast<int>(max_h) - static_cast<int>(pad_y * 2);
    int visible_lines = max(2, max_inner_h / static_cast<int>(line_step));
    int shown_lines = min<int>(static_cast<int>(lines.size()), visible_lines);

    uint16_t content_h = static_cast<uint16_t>(shown_lines * static_cast<int>(line_step));
    uint16_t box_h = clamp<uint16_t>(
        static_cast<uint16_t>(content_h + pad_y * 2),
        min_h, max_h
    );

    uint16_t box_x = static_cast<uint16_t>((w - box_w) / 2);
    uint16_t box_y = static_cast<uint16_t>((h - box_h) / 2);

    FBInkConfig bg_cfg = cfg;
    bg_cfg.is_inverted = false;
    FBInkRect box_rect { .left = box_x, .top = box_y, .width = box_w, .height = box_h };
    fbink_cls(fbfd, &bg_cfg, &box_rect, false);
    draw_rect_border(fbfd, cfg, box_x, box_y, box_w, box_h, 4);

    uint16_t btn_x = static_cast<uint16_t>(box_x + box_w - btn_size - 12);
    uint16_t btn_y = static_cast<uint16_t>(box_y + 12);
    draw_rect_border(fbfd, cfg, btn_x, btn_y, btn_size, btn_size, 3);

    FBInkConfig x_cfg = cfg;
    x_cfg.halign = NONE;
    x_cfg.valign = NONE;
    x_cfg.col = static_cast<uint16_t>((btn_x + (btn_size - cell_w) / 2) / cell_w);
    x_cfg.row = static_cast<uint16_t>((btn_y + (btn_size - cell_h) / 2) / cell_h);
    fbink_print(fbfd, "X", &x_cfg);

    uint16_t inner_top = static_cast<uint16_t>(btn_y + btn_size + 12);
    uint16_t inner_h = static_cast<uint16_t>((box_y + box_h > inner_top + 12) ? (box_y + box_h - inner_top - 12) : cell_h);
    uint16_t sb_x = static_cast<uint16_t>(box_x + box_w - sb_w - 14);
    uint16_t text_w = static_cast<uint16_t>(sb_x > (box_x + pad_x + 8) ? (sb_x - (box_x + pad_x + 8)) : cell_w);

    Rect text_area { .x = static_cast<uint16_t>(box_x + pad_x), .y = inner_top, .w = text_w, .h = inner_h };
    Rect sb_area { .x = sb_x, .y = inner_top, .w = sb_w, .h = inner_h };

    int scroll_offset = 0;
    int max_scroll = max(0, static_cast<int>(lines.size()) - visible_lines);

    draw_content_and_scrollbar(fbfd, cfg, cell_w, cell_h, line_step,
                               text_area, sb_area, lines, visible_lines, scroll_offset);
    fbink_refresh(fbfd, box_y, box_x, box_w, box_h, &cfg);

    int touch_fd = open_touch_fd();
    int closed_by_tap = 0;

    if (touch_fd < 0) {
        usleep(15000000U);
    } else {
        long deadline = now_ms() + 20000L;
        int last_x = -1, last_y = -1;
        int start_y = -1;

        while (true) {
            long rem = deadline - now_ms();
            if (rem <= 0) break;

            struct pollfd pfd { .fd = touch_fd, .events = POLLIN, .revents = 0 };
            if (poll(&pfd, 1, static_cast<int>(min<long>(rem, 250L))) <= 0) continue;

            struct input_event ev {};
            while (read(touch_fd, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
                if (ev.type == EV_ABS) {
                    if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) last_x = ev.value;
                    else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) last_y = ev.value;
                } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
                    if (ev.value == 1) {
                        start_y = last_y;
                    } else if (ev.value == 0) {
                        int px = last_x;
                        int py = last_y;
                        int sy = start_y;
                        if (px > static_cast<int>(w)) px = (px * static_cast<int>(w)) / 4096;
                        if (py > static_cast<int>(h)) py = (py * static_cast<int>(h)) / 4096;
                        if (sy > static_cast<int>(h)) sy = (sy * static_cast<int>(h)) / 4096;

                        if (state.current_rota == 1) {
                            int tmp_x = px;
                            px = py;
                            py = static_cast<int>(h) - tmp_x;
                            if (sy >= 0) sy = static_cast<int>(h) - ((last_x > static_cast<int>(w)) ? (last_x * static_cast<int>(w)) / 4096 : last_x);
                        }

                        if (point_in_rect(px, py, btn_x, btn_y, btn_size, btn_size, 16)) {
                            closed_by_tap = 1;
                            goto done;
                        }

                        if (max_scroll > 0) {
                            int next_offset = scroll_offset;
                            if (point_in_rect(px, py, sb_area.x, sb_area.y, sb_area.w, sb_area.h, 16)) {
                                int mid_y = static_cast<int>(sb_area.y + sb_area.h / 2);
                                next_offset = (py < mid_y) ? scroll_offset - 2 : scroll_offset + 2;
                            } else if (point_in_rect(px, py, box_x, box_y, box_w, box_h, 8) && sy >= 0) {
                                int dy = py - sy;
                                if (dy < -24) next_offset = scroll_offset + 2;
                                else if (dy > 24) next_offset = scroll_offset - 2;
                            }

                            next_offset = clamp(next_offset, 0, max_scroll);
                            if (next_offset != scroll_offset) {
                                scroll_offset = next_offset;
                                deadline = now_ms() + 20000L;
                                draw_content_and_scrollbar(fbfd, cfg, cell_w, cell_h, line_step,
                                                           text_area, sb_area, lines, visible_lines, scroll_offset);
                            }
                        }
                    }
                }
            }
        }
    }

done:
    if (touch_fd >= 0) close(touch_fd);
    fprintf(stderr, "total_lines=%zu visible=%d offset=%d closed_by_tap=%d\n",
                 lines.size(), visible_lines, scroll_offset, closed_by_tap);
    fflush(stderr);

    fbink_close(fbfd);
    return 0;
}