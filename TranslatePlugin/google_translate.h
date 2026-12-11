#pragma once

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <poll.h>
#include <string>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace translate_plugin {

class GoogleTranslateClient {
public:
    bool translate(const std::string& text, const std::string& source_language,
                   const std::string& target_language, std::string& translation,
                   std::string& error) const {
        if (text.empty()) {
            error = "There is no text to translate";
            return false;
        }
        if (text.size() > kMaximumQueryBytes) {
            error = "Text exceeds the free endpoint request limit";
            return false;
        }
        if (text.find('\0') != std::string::npos ||
            source_language.find('\0') != std::string::npos ||
            target_language.find('\0') != std::string::npos) {
            error = "Translation input contains a null byte";
            return false;
        }

        std::string response;
        if (!run_wget(text, source_language, target_language, response, error)) {
            return false;
        }
        if (!parse_response(response, translation)) {
            error = "Google Translate returned an unexpected response";
            return false;
        }
        return true;
    }

private:
    static constexpr size_t kMaximumQueryBytes = 5000;
    static constexpr size_t kMaximumResponseBytes = 1024 * 1024;
    static constexpr int kRequestTimeoutMs = 25000;
    static constexpr const char* kUserAgent =
        "Mozilla/5.0 (X11; Linux armv7l) AppleWebKit/537.36 Chrome/120 Safari/537.36";

    static bool wait_for_child(pid_t child, int& status) {
        while (true) {
            const pid_t result = waitpid(child, &status, 0);
            if (result == child) return true;
            if (result < 0 && errno == EINTR) continue;
            return false;
        }
    }

    static std::string url_encode(const std::string& value) {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string encoded;
        encoded.reserve(value.size() * 3);
        for (unsigned char byte : value) {
            const bool unreserved =
                (byte >= 'A' && byte <= 'Z') ||
                (byte >= 'a' && byte <= 'z') ||
                (byte >= '0' && byte <= '9') ||
                byte == '-' || byte == '_' || byte == '.' || byte == '~';
            if (unreserved) {
                encoded.push_back(static_cast<char>(byte));
            } else {
                encoded.push_back('%');
                encoded.push_back(hex[byte >> 4]);
                encoded.push_back(hex[byte & 0x0F]);
            }
        }
        return encoded;
    }

    static bool run_wget(const std::string& text,
                         const std::string& source_language,
                         const std::string& target_language,
                         std::string& response, std::string& error) {
        const std::string url =
            "https://translate.googleapis.com/translate_a/single?client=gtx&dt=t&sl=" +
            url_encode(source_language) + "&tl=" + url_encode(target_language) +
            "&q=" + url_encode(text);
        const char* const arguments[] = {
            "wget",
            "-q",
            "-O", "-",
            "-U", kUserAgent,
            "-T", "20",
            "-t", "1",
            url.c_str(),
            nullptr
        };
        char* argv[sizeof(arguments) / sizeof(arguments[0])];
        for (size_t i = 0; i < sizeof(arguments) / sizeof(arguments[0]); ++i) {
            argv[i] = const_cast<char*>(arguments[i]);
        }

        int pipe_fds[2];
        if (pipe(pipe_fds) < 0) {
            error = std::string("Could not create wget output pipe: ") +
                    std::strerror(errno);
            return false;
        }

        posix_spawn_file_actions_t actions;
        int setup_result = posix_spawn_file_actions_init(&actions);
        const bool actions_initialized = setup_result == 0;
        if (setup_result == 0) {
            setup_result = posix_spawn_file_actions_adddup2(
                &actions, pipe_fds[1], STDOUT_FILENO);
        }
        if (setup_result == 0) {
            setup_result = posix_spawn_file_actions_addclose(&actions, pipe_fds[0]);
        }
        if (setup_result == 0) {
            setup_result = posix_spawn_file_actions_addclose(&actions, pipe_fds[1]);
        }
        if (setup_result != 0) {
            if (actions_initialized) posix_spawn_file_actions_destroy(&actions);
            close(pipe_fds[0]);
            close(pipe_fds[1]);
            error = std::string("Could not configure wget process: ") +
                    std::strerror(setup_result);
            return false;
        }

        pid_t child = -1;
        const int spawn_result = posix_spawnp(
            &child, "wget", &actions, nullptr, argv, environ);
        posix_spawn_file_actions_destroy(&actions);
        close(pipe_fds[1]);
        if (spawn_result != 0) {
            close(pipe_fds[0]);
            error = std::string("Could not start wget: ") +
                    std::strerror(spawn_result);
            return false;
        }

        response.clear();
        bool response_too_large = false;
        bool read_failed = false;
        bool timed_out = false;
        int read_error = 0;
        char buffer[4096];
        const auto deadline = std::chrono::steady_clock::now() +
            std::chrono::milliseconds(kRequestTimeoutMs);
        while (true) {
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) {
                timed_out = true;
                break;
            }
            pollfd pipe_event {pipe_fds[0], POLLIN | POLLHUP, 0};
            const int poll_result = poll(&pipe_event, 1,
                static_cast<int>(std::min<long long>(remaining, 250)));
            if (poll_result == 0) continue;
            if (poll_result < 0) {
                if (errno == EINTR) continue;
                read_failed = true;
                read_error = errno;
                break;
            }
            if (pipe_event.revents & (POLLERR | POLLNVAL)) {
                read_failed = true;
                read_error = EIO;
                break;
            }
            const ssize_t count = read(pipe_fds[0], buffer, sizeof(buffer));
            if (count == 0) break;
            if (count < 0) {
                if (errno == EINTR) continue;
                read_failed = true;
                read_error = errno;
                break;
            }
            const size_t bytes = static_cast<size_t>(count);
            if (bytes > kMaximumResponseBytes - response.size()) {
                response_too_large = true;
                break;
            }
            try {
                response.append(buffer, bytes);
            } catch (const std::bad_alloc&) {
                response_too_large = true;
                break;
            }
        }
        close(pipe_fds[0]);

        if (response_too_large || read_failed || timed_out) kill(child, SIGKILL);
        int child_status = 0;
        if (!wait_for_child(child, child_status)) {
            error = std::string("Could not wait for wget process: ") +
                    std::strerror(errno);
            return false;
        }
        if (response_too_large) {
            error = "Google Translate response exceeded the size limit";
            return false;
        }
        if (timed_out) {
            error = "wget request timed out";
            return false;
        }
        if (read_failed) {
            error = std::string("Could not read wget response: ") +
                    std::strerror(read_error);
            return false;
        }
        if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0) {
            error = WIFEXITED(child_status)
                ? "wget command failed with exit status " +
                      std::to_string(WEXITSTATUS(child_status))
                : "wget command terminated unexpectedly";
            return false;
        }
        return true;
    }

    class JsonReader {
    public:
        explicit JsonReader(const std::string& input) : input_(input) {}

        bool read_translation(std::string& output) {
            if (!consume('[') || !consume('[')) return false;
            bool first = true;
            while (peek() != ']') {
                if (!first && !consume(',')) return false;
                first = false;
                if (!consume('[')) return false;
                std::string segment;
                if (!read_string(segment)) return false;
                output += segment;
                while (consume(',')) {
                    if (!skip_value(0)) return false;
                }
                if (!consume(']')) return false;
            }
            return consume(']') && !output.empty();
        }

    private:
        char peek() {
            skip_whitespace();
            return position_ < input_.size() ? input_[position_] : '\0';
        }

        bool consume(char expected) {
            skip_whitespace();
            if (position_ >= input_.size() || input_[position_] != expected) return false;
            ++position_;
            return true;
        }

        void skip_whitespace() {
            while (position_ < input_.size() &&
                   (input_[position_] == ' ' || input_[position_] == '\t' ||
                    input_[position_] == '\r' || input_[position_] == '\n')) {
                ++position_;
            }
        }

        static int hex_value(char value) {
            if (value >= '0' && value <= '9') return value - '0';
            if (value >= 'a' && value <= 'f') return value - 'a' + 10;
            if (value >= 'A' && value <= 'F') return value - 'A' + 10;
            return -1;
        }

        bool read_hex_quad(uint32_t& value) {
            if (position_ + 4 > input_.size()) return false;
            value = 0;
            for (int i = 0; i < 4; ++i) {
                const int digit = hex_value(input_[position_++]);
                if (digit < 0) return false;
                value = (value << 4) | static_cast<uint32_t>(digit);
            }
            return true;
        }

        static void append_utf8(std::string& output, uint32_t value) {
            if (value <= 0x7F) {
                output.push_back(static_cast<char>(value));
            } else if (value <= 0x7FF) {
                output.push_back(static_cast<char>(0xC0 | (value >> 6)));
                output.push_back(static_cast<char>(0x80 | (value & 0x3F)));
            } else if (value <= 0xFFFF) {
                output.push_back(static_cast<char>(0xE0 | (value >> 12)));
                output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (value & 0x3F)));
            } else {
                output.push_back(static_cast<char>(0xF0 | (value >> 18)));
                output.push_back(static_cast<char>(0x80 | ((value >> 12) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3F)));
                output.push_back(static_cast<char>(0x80 | (value & 0x3F)));
            }
        }

        bool read_string(std::string& output) {
            if (!consume('"')) return false;
            while (position_ < input_.size()) {
                const char value = input_[position_++];
                if (value == '"') return true;
                if (value != '\\') {
                    output.push_back(value);
                    continue;
                }
                if (position_ >= input_.size()) return false;
                const char escaped = input_[position_++];
                switch (escaped) {
                    case '"': output.push_back('"'); break;
                    case '\\': output.push_back('\\'); break;
                    case '/': output.push_back('/'); break;
                    case 'b': output.push_back('\b'); break;
                    case 'f': output.push_back('\f'); break;
                    case 'n': output.push_back('\n'); break;
                    case 'r': output.push_back('\r'); break;
                    case 't': output.push_back('\t'); break;
                    case 'u': {
                        uint32_t codepoint;
                        if (!read_hex_quad(codepoint)) return false;
                        if (codepoint >= 0xD800 && codepoint <= 0xDBFF &&
                            position_ + 6 <= input_.size() &&
                            input_[position_] == '\\' && input_[position_ + 1] == 'u') {
                            position_ += 2;
                            uint32_t low;
                            if (!read_hex_quad(low) || low < 0xDC00 || low > 0xDFFF) {
                                return false;
                            }
                            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) +
                                        (low - 0xDC00);
                        } else if (codepoint >= 0xD800 && codepoint <= 0xDFFF) {
                            codepoint = 0xFFFD;
                        }
                        append_utf8(output, codepoint);
                        break;
                    }
                    default: return false;
                }
            }
            return false;
        }

        bool skip_value(unsigned depth) {
            if (depth > 64) return false;
            const char value = peek();
            if (value == '"') {
                std::string ignored;
                return read_string(ignored);
            }
            if (value == '[') {
                consume('[');
                if (peek() == ']') return consume(']');
                do {
                    if (!skip_value(depth + 1)) return false;
                } while (consume(','));
                return consume(']');
            }
            if (value == '{') {
                consume('{');
                if (peek() == '}') return consume('}');
                do {
                    std::string key;
                    if (!read_string(key) || !consume(':') ||
                        !skip_value(depth + 1)) return false;
                } while (consume(','));
                return consume('}');
            }
            const size_t start = position_;
            while (position_ < input_.size() && input_[position_] != ',' &&
                   input_[position_] != ']' && input_[position_] != '}' &&
                   input_[position_] != ' ' && input_[position_] != '\t' &&
                   input_[position_] != '\r' && input_[position_] != '\n') {
                ++position_;
            }
            return position_ > start;
        }

        const std::string& input_;
        size_t position_ = 0;
    };

    static bool parse_response(const std::string& body, std::string& translation) {
        translation.clear();
        JsonReader reader(body);
        return reader.read_translation(translation);
    }

    bool global_ready_;
};

} // namespace translate_plugin
