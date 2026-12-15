#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace snowterm {

namespace {

using json = nlohmann::json;

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string toLower(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::filesystem::path getExecutablePath() {
    namespace fs = std::filesystem;
    std::error_code ec;
#ifdef __APPLE__
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            fs::path p(buf.c_str());
            fs::path resolved = fs::weakly_canonical(p, ec);
            return ec ? p : resolved;
        }
    }
    return {};
#else
    return fs::read_symlink("/proc/self/exe", ec);
#endif
}

std::string findDefaultConfigPath() {
    namespace fs = std::filesystem;

    if (fs::exists("./config.json")) {
        return "./config.json";
    }

    // Check alongside the executable and its parent directory (e.g. running from build/)
    fs::path exe_path = getExecutablePath();
    if (!exe_path.empty()) {
        fs::path exe_dir = exe_path.parent_path();
        if (fs::exists(exe_dir / "config.json")) {
            return (exe_dir / "config.json").string();
        }
        if (fs::exists(exe_dir.parent_path() / "config.json")) {
            return (exe_dir.parent_path() / "config.json").string();
        }
    }

    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        fs::path p = fs::path(xdg) / "snowterm" / "config.json";
        if (fs::exists(p)) return p.string();
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        fs::path p = fs::path(home) / ".config" / "snowterm" / "config.json";
        if (fs::exists(p)) return p.string();
    }

    if (fs::exists("/etc/snowterm/config.json")) {
        return "/etc/snowterm/config.json";
    }

    return {};
}

} // namespace

RgbColor Config::parseColor(const std::string& value, const RgbColor& fallback) {
    std::string s = toLower(value);
    if (s.empty()) return fallback;

    if (s == "white" || s == "bright_white") return {255, 255, 255};
    if (s == "snow") return {250, 250, 255};
    if (s == "ice" || s == "light_blue") return {210, 235, 255};
    if (s == "cyan") return {180, 245, 255};
    if (s == "blue") return {140, 190, 255};
    if (s == "silver" || s == "gray" || s == "grey") return {205, 212, 220};

    if (s[0] == '#') {
        if (s.size() == 7) {
            int r1 = hexVal(s[1]), r2 = hexVal(s[2]);
            int g1 = hexVal(s[3]), g2 = hexVal(s[4]);
            int b1 = hexVal(s[5]), b2 = hexVal(s[6]);
            if (r1 >= 0 && r2 >= 0 && g1 >= 0 && g2 >= 0 && b1 >= 0 && b2 >= 0) {
                return {
                    static_cast<uint8_t>((r1 << 4) | r2),
                    static_cast<uint8_t>((g1 << 4) | g2),
                    static_cast<uint8_t>((b1 << 4) | b2)
                };
            }
        } else if (s.size() == 4) {
            int r = hexVal(s[1]);
            int g = hexVal(s[2]);
            int b = hexVal(s[3]);
            if (r >= 0 && g >= 0 && b >= 0) {
                return {
                    static_cast<uint8_t>((r << 4) | r),
                    static_cast<uint8_t>((g << 4) | g),
                    static_cast<uint8_t>((b << 4) | b)
                };
            }
        }
    }

    return fallback;
}

Config Config::load(const std::string& explicit_path) {
    Config cfg;

    std::string path = explicit_path.empty() ? findDefaultConfigPath() : explicit_path;
    if (path.empty()) {
        return cfg;
    }

    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        if (!explicit_path.empty()) {
            std::cerr << "snowterm: warning: cannot open config '" << path
                      << "', using defaults\n";
        }
        return cfg;
    }

    try {
        json j;
        ifs >> j;

        if (j.contains("fps") && j["fps"].is_number_integer()) {
            cfg.fps = std::clamp(j["fps"].get<int>(), 1, 120);
        }

        if (j.contains("flakes") && j["flakes"].is_object()) {
            const auto& f = j["flakes"];
            if (f.contains("symbols") && f["symbols"].is_array()) {
                std::vector<std::string> syms;
                for (const auto& item : f["symbols"]) {
                    if (item.is_string() && !item.get<std::string>().empty()) {
                        syms.push_back(item.get<std::string>());
                    }
                }
                if (!syms.empty()) {
                    cfg.flakes.symbols = std::move(syms);
                }
            }
            if (f.contains("fall_speed") && f["fall_speed"].is_number()) {
                cfg.flakes.fall_speed = std::clamp(f["fall_speed"].get<float>(), 0.2f, 60.0f);
            }
            if (f.contains("fall_speed_variance") && f["fall_speed_variance"].is_number()) {
                cfg.flakes.fall_speed_variance = std::clamp(f["fall_speed_variance"].get<float>(), 0.0f, 0.9f);
            }
            if (f.contains("horizontal_drift") && f["horizontal_drift"].is_number()) {
                cfg.flakes.horizontal_drift = std::clamp(f["horizontal_drift"].get<float>(), 0.0f, 30.0f);
            }
            if (f.contains("drift_change_frequency") && f["drift_change_frequency"].is_number()) {
                cfg.flakes.drift_change_frequency = std::clamp(f["drift_change_frequency"].get<float>(), 0.0f, 20.0f);
            }
            if (f.contains("spawn_rate") && f["spawn_rate"].is_number()) {
                cfg.flakes.spawn_rate = std::clamp(f["spawn_rate"].get<float>(), 0.0f, 20.0f);
            }
            if (f.contains("max_flakes") && f["max_flakes"].is_number_integer()) {
                cfg.flakes.max_flakes = std::clamp(f["max_flakes"].get<int>(), 0, 2000);
            }
            if (f.contains("color") && f["color"].is_string()) {
                cfg.flakes.color = parseColor(f["color"].get<std::string>(), cfg.flakes.color);
            }
        }

        if (j.contains("snow_caps") && j["snow_caps"].is_object()) {
            const auto& c = j["snow_caps"];
            if (c.contains("max_height") && c["max_height"].is_number_integer()) {
                cfg.snow_caps.max_height = std::clamp(c["max_height"].get<int>(), 1, 64);
            }
            if (c.contains("accumulation_speed") && c["accumulation_speed"].is_number()) {
                cfg.snow_caps.accumulation_speed = std::clamp(c["accumulation_speed"].get<float>(), 0.05f, 8.0f);
            }
            if (c.contains("color") && c["color"].is_string()) {
                cfg.snow_caps.color = parseColor(c["color"].get<std::string>(), cfg.snow_caps.color);
            }
            if (c.contains("rounding") && c["rounding"].is_number_integer()) {
                cfg.snow_caps.rounding = std::clamp(c["rounding"].get<int>(), 1, 8);
            }
            if (c.contains("fall_speed") && c["fall_speed"].is_number()) {
                cfg.snow_caps.fall_speed = std::clamp(c["fall_speed"].get<float>(), 0.2f, 40.0f);
            }
            if (c.contains("melt_rate") && c["melt_rate"].is_number()) {
                cfg.snow_caps.melt_rate = std::clamp(c["melt_rate"].get<float>(), 0.0f, 10.0f);
            }
        }

        if (j.contains("shoveler") && j["shoveler"].is_object()) {
            const auto& s = j["shoveler"];
            if (s.contains("enabled") && s["enabled"].is_boolean()) {
                cfg.shoveler.enabled = s["enabled"].get<bool>();
            }
            if (s.contains("walk_speed") && s["walk_speed"].is_number()) {
                cfg.shoveler.walk_speed = std::clamp(s["walk_speed"].get<float>(), 0.5f, 40.0f);
            }
            if (s.contains("shovel_speed") && s["shovel_speed"].is_number()) {
                cfg.shoveler.shovel_speed = std::clamp(s["shovel_speed"].get<float>(), 0.2f, 15.0f);
            }
            if (s.contains("scoop_amount") && s["scoop_amount"].is_number()) {
                cfg.shoveler.scoop_amount = std::clamp(s["scoop_amount"].get<float>(), 0.5f, 32.0f);
            }
            if (s.contains("clean_height") && s["clean_height"].is_number_integer()) {
                cfg.shoveler.clean_height = std::clamp(s["clean_height"].get<int>(), 1, 16);
            }
            if (s.contains("snow_threshold") && s["snow_threshold"].is_number()) {
                cfg.shoveler.snow_threshold = std::clamp(s["snow_threshold"].get<float>(), 0.1f, 8.0f);
            }
            if (s.contains("throw_snow") && s["throw_snow"].is_boolean()) {
                cfg.shoveler.throw_snow = s["throw_snow"].get<bool>();
            }
            if (s.contains("angry_duration") && s["angry_duration"].is_number()) {
                cfg.shoveler.angry_duration = std::clamp(s["angry_duration"].get<float>(), 0.2f, 15.0f);
            }
            if (s.contains("angry_cooldown") && s["angry_cooldown"].is_number()) {
                cfg.shoveler.angry_cooldown = std::clamp(s["angry_cooldown"].get<float>(), 0.0f, 60.0f);
            }
            if (s.contains("gesture_speed") && s["gesture_speed"].is_number()) {
                cfg.shoveler.gesture_speed = std::clamp(s["gesture_speed"].get<float>(), 0.5f, 30.0f);
            }
            if (s.contains("avalanche_trigger") && s["avalanche_trigger"].is_number()) {
                cfg.shoveler.avalanche_trigger = std::clamp(s["avalanche_trigger"].get<float>(), 0.1f, 50.0f);
            }
            if (s.contains("rant_chance") && s["rant_chance"].is_number()) {
                cfg.shoveler.rant_chance = std::clamp(s["rant_chance"].get<float>(), 0.0f, 1.0f);
            }
            if (s.contains("color") && s["color"].is_string()) {
                cfg.shoveler.color = parseColor(s["color"].get<std::string>(), cfg.shoveler.color);
            }
            if (s.contains("hat_color") && s["hat_color"].is_string()) {
                cfg.shoveler.hat_color = parseColor(s["hat_color"].get<std::string>(), cfg.shoveler.hat_color);
            }
            if (s.contains("pants_color") && s["pants_color"].is_string()) {
                cfg.shoveler.pants_color = parseColor(s["pants_color"].get<std::string>(), cfg.shoveler.pants_color);
            }
            if (s.contains("handle_color") && s["handle_color"].is_string()) {
                cfg.shoveler.handle_color = parseColor(s["handle_color"].get<std::string>(), cfg.shoveler.handle_color);
            }
            if (s.contains("shovel_color") && s["shovel_color"].is_string()) {
                cfg.shoveler.shovel_color = parseColor(s["shovel_color"].get<std::string>(), cfg.shoveler.shovel_color);
            }
            if (s.contains("angry_color") && s["angry_color"].is_string()) {
                cfg.shoveler.angry_color = parseColor(s["angry_color"].get<std::string>(), cfg.shoveler.angry_color);
            }
            if (s.contains("exclamations") && s["exclamations"].is_array()) {
                std::vector<std::string> excls;
                for (const auto& item : s["exclamations"]) {
                    if (item.is_string() && !item.get<std::string>().empty()) {
                        excls.push_back(item.get<std::string>());
                    }
                }
                if (!excls.empty()) {
                    cfg.shoveler.exclamations = std::move(excls);
                }
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "snowterm: warning: failed to parse config '" << path
                  << "': " << e.what() << ", using defaults\n";
    }

    return cfg;
}

} // namespace snowterm
