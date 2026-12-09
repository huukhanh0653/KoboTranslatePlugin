#include <vector>
#include <string>

using namespace std;

constexpr int kMaxLines = 64;
constexpr int kMaxLineChars = 128;

vector<string> wrap_text(const string& text, int max_cols, int max_lines) {
    vector<string> lines;
    if (text.empty() || max_cols <= 0 || max_lines <= 0) return lines;
    max_cols = min(max_cols, kMaxLineChars - 1);

    size_t pos = 0;
    const size_t n = text.size();

    while (pos < n && static_cast<int>(lines.size()) < max_lines) {
        
        while (pos < n && (text[pos] == ' ' || text[pos] == '\t')) {
            ++pos;
        }
        if (pos >= n) break;

        if (text[pos] == '\n') {
            lines.emplace_back("");
            ++pos;
            continue;
        }

        int len = 0;
        int last_space = -1;
        size_t scan = pos;

        while (scan < n && text[scan] != '\n' && len < max_cols) {
            if (text[scan] == ' ') last_space = len;
            ++len;
            ++scan;
        }

        int take = len;
        size_t next = pos + static_cast<size_t>(len);

        if (next < n && text[next] == '\n') {
            ++next;
        } else if (next < n && text[next] != ' ' && last_space > 0) {
            take = last_space;
            next = pos + static_cast<size_t>(last_space) + 1;
        }

        lines.push_back(text.substr(pos, static_cast<size_t>(take)));
        pos = next;
    }

    return lines;
}