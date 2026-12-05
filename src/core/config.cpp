// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/config.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <map>

namespace dcdu {
namespace {

std::string trim(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::optional<long long> to_int(const std::string& s) {
    long long v = 0;
    const char* end = s.data() + s.size();
    auto [p, ec] = std::from_chars(s.data(), end, v);
    if (ec != std::errc{} || p != end) return std::nullopt;
    return v;
}

std::optional<double> to_double(const std::string& s) {
    if (s.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size()) return std::nullopt;
    return v;
}

std::optional<bool> to_bool(const std::string& s) {
    const std::string v = lower(s);
    if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
    if (v == "false" || v == "0" || v == "no" || v == "off") return false;
    return std::nullopt;
}

std::optional<Crop> to_crop(const std::string& s) {
    std::vector<int> parts;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t comma = s.find(',', start);
        const std::string piece =
            trim(std::string_view(s).substr(start, comma == std::string::npos ? std::string::npos
                                                                               : comma - start));
        const auto v = to_int(piece);
        if (!v || *v < 0 || *v > 65535) return std::nullopt;  // panel textures are < 64k px
        parts.push_back(static_cast<int>(*v));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    if (parts.size() != 4 || parts[0] < 0 || parts[1] < 0 || parts[2] <= 0 || parts[3] <= 0)
        return std::nullopt;
    return Crop{parts[0], parts[1], parts[2], parts[3]};
}

class Parser {
public:
    std::variant<Config, std::vector<ConfigError>> run(std::string_view text) {
        int line_no = 0;
        size_t pos = 0;
        while (pos <= text.size()) {
            const size_t nl = text.find('\n', pos);
            const std::string_view raw =
                text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
            ++line_no;
            handle_line(raw, line_no);
            if (nl == std::string_view::npos) break;
            pos = nl + 1;
        }
        if (cfg_.panel.empty()) error(0, "glassout.panel is required (DCDU panel id or name)");
        if (cfg_.esp_host.empty()) error(0, "esp.host is required (display IP or host name)");
        for (int i = 0; i < kButtonCount; ++i)
            if (cfg_.buttons[i] && cfg_.buttons[i]->lvar.empty())
                error(button_line_[i], "[button." + std::to_string(i) + "] needs an lvar");
        if (!errors_.empty()) return errors_;
        return cfg_;
    }

private:
    Config cfg_;
    std::vector<ConfigError> errors_;
    std::string section_;
    int button_ = -1;
    std::array<int, kButtonCount> button_line_{};

    void error(int line, std::string msg) { errors_.push_back({line, std::move(msg)}); }

    void handle_line(std::string_view raw, int line) {
        std::string s(raw);
        // A comment starts at ; or # at the start of a line or after whitespace, so values
        // such as an app key may contain those characters.
        for (size_t i = 0; i < s.size(); ++i) {
            if ((s[i] == ';' || s[i] == '#') &&
                (i == 0 || std::isspace(static_cast<unsigned char>(s[i - 1])))) {
                s.erase(i);
                break;
            }
        }
        s = trim(s);
        if (s.empty()) return;
        if (s.front() == '[') {
            if (s.back() != ']') {
                error(line, "section header is missing ']'");
                return;
            }
            enter_section(lower(trim(std::string_view(s).substr(1, s.size() - 2))), line);
            return;
        }
        const size_t eq = s.find('=');
        if (eq == std::string::npos) {
            error(line, "expected 'key = value'");
            return;
        }
        set(lower(trim(std::string_view(s).substr(0, eq))), trim(std::string_view(s).substr(eq + 1)),
            line);
    }

    void enter_section(const std::string& name, int line) {
        section_ = name;
        button_ = -1;
        if (name.rfind("button.", 0) != 0) return;
        const auto idx = to_int(name.substr(7));
        if (!idx || *idx < 0 || *idx >= kButtonCount) {
            error(line, "[" + name + "]: button index must be 0-" + std::to_string(kButtonCount - 1));
            section_ = "invalid-button";
            return;
        }
        button_ = static_cast<int>(*idx);
        cfg_.buttons[button_] = ButtonMap{};
        button_line_[button_] = line;
    }

    void int_in_range(const std::string& key, const std::string& v, int line, long long lo,
                      long long hi, const std::function<void(long long)>& store) {
        const auto n = to_int(v);
        if (!n || *n < lo || *n > hi) {
            error(line, key + " must be a whole number from " + std::to_string(lo) + " to " +
                            std::to_string(hi));
            return;
        }
        store(*n);
    }

    void set(const std::string& key, const std::string& v, int line) {
        if (section_ == "glassout") return set_glassout(key, v, line);
        if (section_ == "esp") return set_esp(key, v, line);
        if (section_ == "image") return set_image(key, v, line);
        if (section_ == "log") return set_log(key, v, line);
        if (button_ >= 0) return set_button(key, v, line);
        // Unknown sections/keys are ignored so newer config files work with older builds.
    }

    void set_glassout(const std::string& key, const std::string& v, int line) {
        if (key == "host") cfg_.glassout_host = v;
        else if (key == "port")
            int_in_range(key, v, line, 1, 65535,
                         [&](long long n) { cfg_.glassout_port = static_cast<uint16_t>(n); });
        else if (key == "app_key") cfg_.app_key = v;
        else if (key == "connection_type") {
            const std::string t = lower(v);
            if (t == "viewer") cfg_.connection_type = ConnectionType::Viewer;
            else if (t == "process") cfg_.connection_type = ConnectionType::Process;
            else error(line, "connection_type must be 'viewer' or 'process'");
        } else if (key == "panel") cfg_.panel = v;
        else if (key == "candidate_pick")
            int_in_range(key, v, line, 0, 255,
                         [&](long long n) { cfg_.candidate_pick = static_cast<int>(n); });
        else if (key == "target_fps")
            int_in_range(key, v, line, 10, 120,
                         [&](long long n) { cfg_.target_fps = static_cast<int>(n); });
    }

    void set_esp(const std::string& key, const std::string& v, int line) {
        if (key == "host") cfg_.esp_host = v;
        else if (key == "port")
            int_in_range(key, v, line, 1, 65535,
                         [&](long long n) { cfg_.esp_port = static_cast<uint16_t>(n); });
    }

    void set_image(const std::string& key, const std::string& v, int line) {
        if (key == "encoding") {
            const std::string t = lower(v);
            if (t == "raw") cfg_.encoding = Encoding::Raw;
            else if (t == "jpeg") cfg_.encoding = Encoding::Jpeg;
            else error(line, "encoding must be 'raw' or 'jpeg'");
        } else if (key == "jpeg_quality")
            int_in_range(key, v, line, 1, 100,
                         [&](long long n) { cfg_.jpeg_quality = static_cast<int>(n); });
        else if (key == "crop") {
            if (v.empty()) {
                cfg_.crop.reset();
                return;
            }
            const auto c = to_crop(v);
            if (!c) error(line, "crop must be 'x, y, width, height' with width and height > 0");
            else cfg_.crop = c;
        } else if (key == "diff_tolerance")
            int_in_range(key, v, line, 0, 255,
                         [&](long long n) { cfg_.diff_tolerance = static_cast<int>(n); });
        else if (key == "min_send_interval_ms")
            int_in_range(key, v, line, 0, 60000,
                         [&](long long n) { cfg_.min_send_interval_ms = static_cast<int>(n); });
        else if (key == "full_refresh_s")
            int_in_range(key, v, line, 1, 3600,
                         [&](long long n) { cfg_.full_refresh_s = static_cast<int>(n); });
        else if (key == "esp_idle_release_s")
            int_in_range(key, v, line, 1, 3600,
                         [&](long long n) { cfg_.esp_idle_release_s = static_cast<int>(n); });
    }

    void set_log(const std::string& key, const std::string& v, int line) {
        if (key == "level") {
            const std::string t = lower(v);
            if (t == "quiet") cfg_.log_level = LogLevel::Quiet;
            else if (t == "normal") cfg_.log_level = LogLevel::Normal;
            else if (t == "verbose") cfg_.log_level = LogLevel::Verbose;
            else error(line, "level must be 'quiet', 'normal' or 'verbose'");
        } else if (key == "file") cfg_.log_file = v;
    }

    void set_button(const std::string& key, const std::string& v, int line) {
        ButtonMap& b = *cfg_.buttons[button_];
        const std::string where = "[button." + std::to_string(button_) + "] ";
        if (key == "lvar") {
            std::string name = v;
            if (name.size() > 2 && (name[0] == 'L' || name[0] == 'l') && name[1] == ':')
                name.erase(0, 2);
            b.lvar = name;
        } else if (key == "value_press" || key == "value_release") {
            const auto d = to_double(v);
            if (!d) {
                error(line, where + key + " must be a number");
                return;
            }
            (key == "value_press" ? b.value_press : b.value_release) = *d;
        } else if (key == "send_release") {
            const auto t = to_bool(v);
            if (!t) error(line, where + "send_release must be true or false");
            else b.send_release = *t;
        }
    }
};

}  // namespace

std::variant<Config, std::vector<ConfigError>> parse_config(std::string_view text) {
    return Parser{}.run(text);
}

}  // namespace dcdu
