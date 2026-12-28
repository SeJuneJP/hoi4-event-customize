#include "http_server.hpp"
#include "steam_installer.hpp"
#include "upcoming.hpp"

#include <embedded_webui.hpp>
#include <httplib.h>
#include <json.hpp>

#include <bcrypt.h>
#include <iphlpapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
using nlohmann::json;
using namespace std::chrono_literals;

namespace prank {
namespace {
constexpr auto utf8_json = "application/json; charset=utf-8";
constexpr auto utf8_html = "text/html; charset=utf-8";
constexpr auto ip_loopback = "127.0.0.1";
using Clock = std::chrono::steady_clock;

std::string encoded(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

void reply(httplib::Response& res, const json& value, int status = 200) {
    res.status = status;
    res.set_content(encoded(value), utf8_json);
}

void failure(httplib::Response& res, int status, const std::string& error) {
    reply(res, {{"error", error}}, status);
}

json defaults() {
    return {{"enabled", false}, {"mode", "hijack_next"}, {"edit_style", "replace"},
            {"target_scope", "all"}, {"window_type", "country"}, {"match_event_id", ""},
            {"title", ""}, {"desc", ""}, {"options", json::array()}, {"patch_rules", json::array()},
            {"consume_on_trigger", true}};
}

json blank_slots() { return json::array({defaults(), defaults(), defaults()}); }

bool read_slot(const json& raw, json& slot) {
    if (!raw.is_object()) return false;
    slot = defaults();
    static const std::map<std::string, std::set<std::string>> values{
        {"mode", {"hijack_next", "fire_native"}}, {"edit_style", {"replace", "patch", "hybrid"}},
        {"target_scope", {"all", "friends", "host"}}, {"window_type", {"country", "news"}}};
    const auto valid_text = [](const json& field) {
        if (!field.is_string()) return false;
        const auto& text = field.get_ref<const std::string&>();
        return text.size() <= 4094 && text.find('\0') == std::string::npos;
    };
    for (const auto& [key, val] : raw.items()) {
        if (!slot.contains(key)) continue;
        if (val.type() != slot[key].type()) return false;
        if (const auto it = values.find(key); it != values.end() && !it->second.count(val.get<std::string>()))
            return false;
        if (val.is_string() && !valid_text(val)) return false;
        if (key == "options" && (val.size() > 4 || !std::all_of(val.begin(), val.end(), valid_text))) return false;
        if (key == "patch_rules") {
            if (val.size() > 32) return false;
            for (const auto& rule : val)
                if (!rule.is_object() || !rule.contains("find") || !rule["find"].is_string() ||
                    !rule.contains("replace") || !rule["replace"].is_string() ||
                    rule["find"].get_ref<const std::string&>().size() > 1024 ||
                    rule["replace"].get_ref<const std::string&>().size() > 1024) return false;
        }
        slot[key] = val;
    }
    return true;
}

bool read_slots(const json& raw, json& slots) {
    if (!raw.is_array() || raw.size() != 3) return false;
    auto parsed = json::array();
    for (const auto& input : raw) {
        json slot;
        if (!read_slot(input, slot)) return false;
        parsed.push_back(std::move(slot));
    }
    slots = std::move(parsed);
    return true;
}

std::array<unsigned char, 24> random_bytes() {
    std::array<unsigned char, 24> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), bytes.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        throw std::runtime_error("无法获取系统随机数");
    return bytes;
}

std::string random_pin() {
    for (;;) {
        const auto bytes = random_bytes();
        const auto n = (unsigned(bytes[0]) << 8) | unsigned(bytes[1]);
        if (n < 60000) return std::to_string(10000 + n % 10000).substr(1);
    }
}

std::string session_token() {
    std::string result;
    for (const auto byte : random_bytes()) {
        result += "0123456789abcdef"[byte >> 4];
        result += "0123456789abcdef"[byte & 15];
    }
    return result;
}

bool private_ipv4(ULONG host) {
    return (host >> 24) == 10 || (host >> 20) == 0xac1 || (host >> 16) == 0xc0a8;
}

std::string primary_lan_ip() {
    DWORD preferred = 0;
    GetBestInterface(inet_addr("1.1.1.1"), &preferred);
    ULONG length = 16 * 1024;
    std::vector<unsigned char> buffer(length);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    const auto flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER |
                       GAA_FLAG_INCLUDE_GATEWAYS;
    auto result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &length);
    if (result == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(length);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
        result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &length);
    }
    if (result != NO_ERROR) return {};
    std::string best;
    int best_score = -1;
    for (auto* a = adapters; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        const int score = (a->IfIndex == preferred ? 4 : 0) + (a->FirstGatewayAddress ? 2 : 0) +
                          (a->IfType == IF_TYPE_IEEE80211 || a->IfType == IF_TYPE_ETHERNET_CSMACD ? 1 : 0);
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* addr = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            char str[INET_ADDRSTRLEN]{};
            if (private_ipv4(ntohl(addr->sin_addr.s_addr)) && score > best_score &&
                inet_ntop(AF_INET, &addr->sin_addr, str, sizeof(str))) {
                best = str;
                best_score = score;
            }
        }
    }
    return best;
}

bool local_request(const httplib::Request& req) {
    return req.remote_addr == ip_loopback && req.local_addr == ip_loopback;
}

std::string cookie_token(const httplib::Request& req) {
    const auto cookies = req.get_header_value("Cookie");
    for (auto pos = std::size_t{0}; pos < cookies.size();) {
        const auto begin = cookies.find_first_not_of(" \t", pos);
        if (begin == std::string::npos) break;
        const auto end = cookies.find(';', begin);
        const auto entry = cookies.substr(begin, end - begin);
        if (entry.rfind("prank_session=", 0) == 0) return entry.substr(14);
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    return {};
}

constexpr auto login_html = R"(<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>手机遥控 · 事件控制台</title>
<style>body{margin:0;background:#0f1419;color:#eef2f5;font:16px system-ui;display:grid;min-height:100svh;place-items:center}
main{width:min(320px,calc(100% - 40px))}p{color:#e5a93c}h1{font-size:28px}label,input,button{display:block}
input,button{box-sizing:border-box;width:100%;font:inherit;padding:12px;border-radius:6px;margin:10px 0}
input{background:#1b242d;color:white;border:1px solid #667380}button{background:#e5a93c;color:#111;border:0;font-weight:700}</style>
<main><p>HOI4 EVENT PRANK</p><h1>手机遥控</h1><form method="post" action="/login">
<label for="pin">4 位 PIN</label><input id="pin" name="pin" type="password" inputmode="numeric" pattern="[0-9]{4}" maxlength="4" autocomplete="one-time-code" required>
<button>连接控制台</button></form></main></html>)";
}

class Controller::Impl {
public:
    Impl(fs::path package, fs::path data, unsigned bridge_port)
        : package_(std::move(package)), data_(std::move(data)), bridge_port_(bridge_port),
          mods_(detect_mod_directory()) {
        std::ifstream file(data_ / "config.json", std::ios::binary);
        const auto config = file ? json::parse(file, nullptr, false) : json{};
        if (config.is_object()) {
            if (config.contains("slots")) read_slots(config["slots"], slots_);
            if (config.contains("global_enabled") && config["global_enabled"].is_boolean())
                global_ = config["global_enabled"];
            if (config.contains("game_override") && config["game_override"].is_string()) {
                const auto path = fs::u8path(config["game_override"].get<std::string>());
                if (is_game_directory(path)) { override_ = path; game_ = path; }
            }
            if (config.contains("scan_mods") && config["scan_mods"].is_boolean()) scan_mods_ = config["scan_mods"];
        }
        if (game_.empty()) game_ = detect_game();
    }

    unsigned start(unsigned preferred) {
        std::unique_ptr<httplib::Server> server;
        if (preferred == 0) {
            server = make_server();
            const auto assigned = server->bind_to_any_port(ip_loopback);
            if (assigned <= 0) throw std::runtime_error("无法绑定本地 HTTP 端口");
            port_ = assigned;
        } else {
            for (auto candidate = preferred; candidate <= 65535 && candidate - preferred < 32; ++candidate) {
                server = make_server();
                if (server->bind_to_port(ip_loopback, candidate)) { port_ = candidate; break; }
            }
            if (!port_) throw std::runtime_error("无法绑定本地 HTTP 端口");
        }
        manager_ = std::thread([this, server = std::move(server)]() mutable { listen(std::move(server)); });
        poller_ = std::thread([this] { poll_bridge(); });
        return port_;
    }

    void stop() {
        {
            std::lock_guard lock(control_);
            stopping_ = true;
            control_changed_.notify_all();
        }
        if (manager_.joinable()) manager_.join();
        if (poller_.joinable()) poller_.join();
    }

    unsigned port() const { return port_; }

    std::string lan_url() const {
        std::lock_guard lock(control_);
        return lan_enabled_ ? url(ip_) : std::string{};
    }

private:
    std::string url(const std::string& address) const { return "http://" + address + ":" + std::to_string(port_); }
    const fs::path package_, data_;
    const unsigned bridge_port_;
    fs::path game_, mods_, override_;
    bool scan_mods_ = false;
    std::mutex state_, installation_, bridge_commands_, bridge_status_, library_mutex_;
    json slots_ = blank_slots();
    bool global_ = true;
    json live_ = {{"attached", false}};
    json captured_ = json::array();
    json upcoming_ = json::array();
    std::uint64_t since_ = 0;
    std::uint64_t bridge_epoch_ = 0, index_revision_ = 0;
    std::shared_ptr<const EventIndex> index_;
    std::uint64_t cached_index_revision_ = 0;
    mutable std::mutex control_;
    std::condition_variable control_changed_;
    struct LanChange { bool enabled; std::string ip, pin; };
    std::optional<LanChange> pending_lan_;
    bool lan_enabled_ = false;
    std::string pin_, ip_, lan_error_;
    std::map<std::string, Clock::time_point> sessions_;
    Clock::time_point attempts_begin_{};
    unsigned attempts_ = 0;
    std::atomic<bool> stopping_{false};
    std::atomic<unsigned> streams_{0}, stream_epoch_{0};
    unsigned check_revision_ = 0;
    unsigned port_ = 0;
    std::thread manager_, poller_;

    json lan_settings(bool local) const {
        std::lock_guard lock(control_);
        json result = {{"enabled", lan_enabled_}};
        if (local && pending_lan_) result["pending"] = true;
        if (local && !lan_error_.empty()) result["error"] = lan_error_;
        if (local && lan_enabled_) {
            result["url"] = url(ip_);
            result["pin"] = pin_;
        }
        return result;
    }

    json snapshot(bool local) {
        const auto lan = lan_settings(local);
        std::lock_guard lock(state_);
        return {{"slots", slots_}, {"global_enabled", global_}, {"status", live_},
                {"captured", captured_}, {"upcoming", upcoming_}, {"lan", lan}};
    }

    void save(const json& slots, bool enabled, const fs::path& game_override, bool scan_mods) {
        fs::create_directories(data_);
        write_file_atomically(data_ / "config.json", encoded(
            {{"slots", slots}, {"global_enabled", enabled}, {"game_override", game_override.u8string()},
             {"scan_mods", scan_mods}}));
    }

    void listen(std::unique_ptr<httplib::Server> server) {
        while (server) {
            std::thread listener([&] { server->listen_after_bind(); });
            server->wait_until_ready();
            std::optional<LanChange> requested;
            {
                std::unique_lock lock(control_);
                control_changed_.wait(lock, [&] { return stopping_ || pending_lan_; });
                requested = pending_lan_;
            }
            ++stream_epoch_;
            control_changed_.notify_all();
            server->stop();
            listener.join();
            if (stopping_ || !requested) return;
            server = make_server(true);
            const auto bound = server->bind_to_port(requested->enabled ? "0.0.0.0" : ip_loopback, port_);
            bool recovered = bound;
            if (!bound && requested->enabled) {
                server = make_server(true);
                recovered = server->bind_to_port(ip_loopback, port_);
            }
            {
                std::lock_guard lock(control_);
                lan_enabled_ = bound && requested->enabled;
                ip_ = lan_enabled_ ? std::move(requested->ip) : std::string{};
                pin_ = lan_enabled_ ? std::move(requested->pin) : std::string{};
                lan_error_ = bound ? "" : "无法绑定手机遥控端口，未开启局域网";
                pending_lan_.reset();
            }
            if (!recovered) return;
        }
    }

    httplib::Client bridge_client() const {
        httplib::Client client(ip_loopback, bridge_port_);
        client.set_connection_timeout(0, 200000);
        client.set_read_timeout(1, 0);
        client.set_write_timeout(1, 0);
        return client;
    }

    struct Probe {
        json status;
        std::int64_t latency_ms;
        std::uint64_t cursor;
        std::uint64_t epoch;
    };

    void clear_bridge_feed() {
        if (live_.value("attached", false)) ++bridge_epoch_;
        since_ = 0;
        upcoming_.clear();
    }

    Probe probe_bridge(httplib::Client& client) {
        // A slow background poll must not overwrite a newer manual result.
        std::lock_guard probe_lock(bridge_status_);
        const auto start = Clock::now();
        const auto response = client.Get("/api/status");
        const auto latency = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
        auto status = response && response->status == 200 ? json::parse(response->body, nullptr, false) : json{};
        std::lock_guard lock(state_);
        if (status.is_object()) {
            for (const auto* key : {"attached", "hooks_ready", "tokens_ready"})
                if (!status.contains(key) || !status[key].is_boolean()) status[key] = false;
            if (status["attached"] == false) clear_bridge_feed();
            live_ = status;
        } else {
            clear_bridge_feed();
            live_ = {{"attached", false}};
        }
        return {std::move(status), latency.count(), since_, bridge_epoch_};
    }

    struct Catalog {
        std::shared_ptr<const EventIndex> index;
        std::uint64_t revision;
    };

    Catalog catalog() {
        std::lock_guard cache_lock(library_mutex_);
        fs::path game, mods;
        std::uint64_t revision;
        {
            std::lock_guard lock(state_);
            revision = index_revision_;
            if (index_ && cached_index_revision_ == revision) return {index_, revision};
            game = game_;
            if (scan_mods_) mods = mods_;
        }
        auto index = std::make_shared<EventIndex>(game, mods);
        index_ = index;
        cached_index_revision_ = revision;
        return {std::move(index), revision};
    }

    void poll_upcoming(httplib::Client& client, const Probe& probe) {
        auto captures = client.Get("/api/captured?since=" + std::to_string(probe.cursor));
        const auto items = captures && captures->status == 200
            ? json::parse(captures->body, nullptr, false) : json{};
        const auto* rows = items.is_array() ? &items :
            (items.is_object() && items.contains("captured") ? &items["captured"] :
             (items.is_object() && items.contains("events") ? &items["events"] : nullptr));
        const auto response = client.Get("/api/upcoming");
        const auto activity = response && response->status == 200
            ? json::parse(response->body, nullptr, false) : json{};
        auto recent = json::array();
        {
            std::lock_guard lock(state_);
            if (!live_.value("attached", false) || bridge_epoch_ != probe.epoch) return;
            if (rows && rows->is_array()) {
                if (!probe.cursor) captured_.clear();
                for (const auto& row : *rows) {
                    if (!row.is_object() || !row.contains("seq") || !row["seq"].is_number_unsigned()) continue;
                    const auto seq = row["seq"].get<std::uint64_t>();
                    if (seq <= since_) continue;
                    since_ = seq;
                    captured_.push_back(row);
                }
                while (captured_.size() > 50) captured_.erase(captured_.begin());
            }
            if (since_)
                for (auto i = (captured_.size() > 5 ? captured_.size() - 5 : 0); i < captured_.size(); ++i)
                    recent.push_back(captured_[i]);
        }
        auto feed = json::array();
        auto revision = std::optional<std::uint64_t>{};
        const auto has_rows = [&](const char* key) {
            const auto it = activity.find(key);
            return it != activity.end() && it->is_array() && !it->empty();
        };
        if (!recent.empty() || has_rows("delayed_events") || has_rows("active_focuses")) {
            const auto data = catalog();
            feed = data.index->upcoming(activity, recent);
            revision = data.revision;
        }
        std::lock_guard lock(state_);
        if (live_.value("attached", false) && bridge_epoch_ == probe.epoch &&
            (!revision || *revision == index_revision_))
            upcoming_ = std::move(feed);
    }

    void poll_bridge() {
        while (!stopping_) {
            try {
                auto client = bridge_client();
                const auto probe = probe_bridge(client);
                if (probe.status.is_object() && probe.status.value("attached", false))
                    poll_upcoming(client, probe);
            } catch (const std::exception&) {
                std::lock_guard lock(state_);
                clear_bridge_feed();
                live_ = {{"attached", false}};
            }
            std::unique_lock lock(control_);
            control_changed_.wait_for(lock, 500ms, [&] { return stopping_.load(); });
        }
    }

    bool allow_attempt() {
        const auto now = Clock::now();
        if (now - attempts_begin_ >= 60s) { attempts_begin_ = now; attempts_ = 0; }
        if (attempts_ >= 12) return false;
        ++attempts_;
        return true;
    }

    enum class Auth { Ok, Missing, Throttled };

    Auth authorize(const httplib::Request& req) {
        std::lock_guard lock(control_);
        if (!lan_enabled_) return Auth::Missing;
        const auto token = cookie_token(req);
        const auto hit = sessions_.find(token);
        const auto now = Clock::now();
        if (hit != sessions_.end() && hit->second > now) return Auth::Ok;
        if (!req.has_header("X-Prank-Pin")) return Auth::Missing;
        const auto header = req.get_header_value("X-Prank-Pin");
        if (attempts_ >= 12 && now - attempts_begin_ < 60s) return Auth::Throttled;
        if (header == pin_) return Auth::Ok;
        return allow_attempt() ? Auth::Missing : Auth::Throttled;
    }

    void login(const json& body, httplib::Response& res, bool form) {
        std::lock_guard lock(control_);
        const auto now = Clock::now();
        if (!lan_enabled_) return failure(res, 403, "手机遥控尚未启用");
        if (attempts_ >= 12 && now - attempts_begin_ < 60s)
            return failure(res, 429, "PIN 尝试过多，请稍等一分钟");
        if (!body.contains("pin") || body["pin"] != pin_) {
            allow_attempt();
            if (form) {
                res.status = 401;
                res.set_content(std::string(login_html) + "<p role=\"alert\">PIN 不正确</p>", utf8_html);
                return;
            }
            return failure(res, 401, "PIN 不正确");
        }
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            if (it->second <= now) it = sessions_.erase(it);
            else ++it;
        }
        if (sessions_.size() >= 32) sessions_.erase(sessions_.begin());
        const auto token = session_token();
        sessions_[token] = now + 12h;
        res.set_header("Set-Cookie", "prank_session=" + token + "; Path=/; HttpOnly; SameSite=Strict; Max-Age=43200");
        if (form) res.set_redirect("/", 303);
        else reply(res, {{"ok", true}});
    }

    void change_lan(const json& body, httplib::Response& res) {
        if (!body.contains("enabled") || !body["enabled"].is_boolean())
            return failure(res, 400, "需要 enabled 开关");
        const bool enabled = body["enabled"];
        std::string pin, ip;
        if (enabled) {
            ip = primary_lan_ip();
            if (ip.empty()) return failure(res, 409, "未找到可用的私有 IPv4，请先连接 Wi-Fi 或以太网");
            if (body.contains("pin")) {
                if (!body["pin"].is_string()) return failure(res, 400, "PIN 必须是 4 位数字");
                pin = body["pin"];
                if (!pin.empty() && (pin.size() != 4 || pin.find_first_not_of("0123456789") != pin.npos))
                    return failure(res, 400, "PIN 必须是 4 位数字");
            }
            if (pin.empty()) pin = random_pin();
        }
        bool pending = false;
        {
            std::lock_guard lock(control_);
            if (pending_lan_) return failure(res, 409, "正在切换手机遥控，请稍候");
            lan_error_.clear();
            if (lan_enabled_ != enabled) {
                pending_lan_ = LanChange{enabled, ip, pin};
                lan_enabled_ = false;
                pending = true;
            } else {
                ip_ = ip;
                pin_ = pin;
            }
            sessions_.clear();
            attempts_ = 0;
            ++stream_epoch_;
            control_changed_.notify_all();
        }
        if (pending) reply(res, {{"pending", true}}, 202);
        else reply(res, lan_settings(true));
    }

    json install_status() {
        const auto paths = install_paths();
        const auto proc = detect_game_process();
        return {{"game_dir", paths.game.u8string()}, {"game_found", is_game_directory(paths.game)},
                {"game_running", proc.running}, {"game_pid", proc.pid},
                {"mod_dir", paths.mods.u8string()}, {"bridge_installed", bridge_installed(paths)},
                {"mod_installed", mod_installed(paths)},
                {"bridge_available", fs::is_regular_file(package_ / "version.dll")},
                {"mod_available", fs::is_regular_file(package_ / "mod/hoi4_event_prank/descriptor.mod")}};
    }

    InstallPaths install_paths() {
        std::lock_guard lock(state_);
        return {package_, game_, mods_};
    }

    json check_connection() {
        bool bridge_file, mod_file;
        {
            std::lock_guard lock(installation_);
            const auto paths = install_paths();
            bridge_file = bridge_installed(paths);
            mod_file = mod_installed(paths);
        }
        const auto proc = detect_game_process();
        auto client = bridge_client();
        auto probe = probe_bridge(client);
        {
            std::lock_guard lock(control_);
            ++check_revision_;
        }
        control_changed_.notify_all();

        auto& status = probe.status;
        if (!status.is_object()) status = json::object();
        const bool attached = status.value("attached", false);
        const bool hooks = status.value("hooks_ready", false);
        const bool tokens = status.value("tokens_ready", false);
        const auto count = [&](const char* key, int fallback = 0) {
            return status.contains(key) && status[key].is_number_integer() ? status[key].get<int>() : fallback;
        };
        const auto found = count("tokens_found");
        const auto expected = count("tokens_expected", 86);
        const auto queue = count("sync_queue_size");
        const auto version = status.contains("hoi4_version") && status["hoi4_version"].is_string()
            ? status["hoi4_version"].get<std::string>() : "未知版本";
        const auto progress = std::to_string(found) + "/" + std::to_string(expected);
        const auto pid = std::to_string(proc.pid);
        const std::string level = attached && hooks ? (tokens ? "ready" : "partial") : "offline";
        std::string summary;
        if (level == "ready") {
            summary = "游戏内连接完全成功！桥接、事件 Hook 与 Mod Token 均已就绪，可以立即修改接下来 3 个事件。";
        } else if (level == "partial") {
            summary = "已连上游戏（" + version + "），本机事件拦截已就绪，但联机 Mod Token 尚未就绪（已识别 " +
                      progress + "）。请确认启动器已勾选本 Mod 并进入实际对局（主菜单尚未加载）。";
        } else if (proc.running) {
            summary = "检测到 hoi4.exe 正在运行（PID " + pid +
                      "），但未能连上游戏内桥接。请确认已安装房主桥接并重启一次游戏，或查看游戏目录的 hoi4_event_prank.log。";
        } else {
            summary = "游戏尚未启动。请从 Steam / Paradox Launcher 启用本 Mod 并启动《钢铁雄心4》，进入对局后再点击重新检测。";
        }

        json checks = json::array();
        const auto add = [&](const char* key, const char* label, const char* result, const std::string& detail) {
            checks.push_back({{"key", key}, {"label", label}, {"status", result}, {"detail", detail}});
        };
        add("bridge_file", "房主桥接文件", bridge_file ? "ok" : "fail",
            bridge_file ? "已验证 version.dll" : "未在游戏目录中识别到房主桥接");
        add("mod_file", "创意工坊 Mod", mod_file ? "ok" : "warn",
            mod_file ? "已部署到启动器" : "未检测到本地部署，请确认启动器已启用 Mod");
        add("game_process", "游戏进程 (hoi4.exe)", proc.running ? "ok" : "fail",
            proc.running ? "运行中（PID " + pid + "）" : "未运行");
        add("bridge_ipc", "游戏内桥接通信", attached ? "ok" : "fail",
            attached ? "游戏版本 " + version + " · 同步队列 " + std::to_string(queue) : "未连接到游戏内桥接");
        add("hooks_ready", "底层事件 Hook", !attached ? "warn" : hooks ? "ok" : "fail",
            !attached ? "等待桥接连接" : hooks ? "本机事件拦截已就绪" : "事件拦截未就绪，请查看桥接日志");
        add("mod_tokens", "联机 Mod Token", attached && tokens ? "ok" : "warn",
            attached ? "已识别 " + progress : "等待桥接连接");
        return {{"overall_ok", level == "ready"}, {"level", level}, {"summary", summary},
                {"latency_ms", probe.latency_ms}, {"attached", attached}, {"hooks_ready", hooks},
                {"tokens_ready", tokens}, {"tokens_found", found}, {"tokens_expected", expected},
                {"hoi4_version", version}, {"sync_queue_size", queue}, {"checks", std::move(checks)}};
    }

    void settings(const json& body, httplib::Response& res) {
        auto detected = fs::path{};
        if (body.contains("game_dir")) {
            if (!body["game_dir"].is_string()) return failure(res, 400, "目录必须是文本");
            detected = fs::u8path(body["game_dir"].get<std::string>()).lexically_normal();
            if (!detected.empty() && (!detected.is_absolute() || !is_game_directory(detected)))
                return failure(res, 400, "该绝对路径未找到 hoi4.exe");
        }
        if (body.contains("scan_mods") && !body["scan_mods"].is_boolean())
            return failure(res, 400, "scan_mods 必须是布尔值");
        bool scan_mods;
        {
            std::lock_guard lock(state_);
            const auto override = body.contains("game_dir") ? detected : override_;
            scan_mods = body.value("scan_mods", scan_mods_);
            auto game = override.empty() ? detect_game() : override;
            save(slots_, global_, override, scan_mods);
            if (game_ != game || scan_mods_ != scan_mods) {
                ++index_revision_;
                upcoming_.clear();
            }
            override_ = override;
            game_ = std::move(game);
            scan_mods_ = scan_mods;
        }
        auto data = install_status();
        data["scan_mods"] = scan_mods;
        reply(res, data);
    }

    void search(const httplib::Request& req, httplib::Response& res) {
        const auto q = req.has_param("q") ? req.get_param_value("q") : "";
        if (q.size() > 512) return failure(res, 400, "搜索词过长");
        unsigned limit = 30;
        if (req.has_param("limit")) {
            const auto value = req.get_param_value("limit");
            if (value.empty() || value.size() > 3 || value.find_first_not_of("0123456789") != value.npos)
                return failure(res, 400, "limit 必须是数字");
            limit = std::clamp(std::stoi(value), 1, 100);
        }
        const auto index = catalog().index;
        auto results = json::array();
        for (const auto& event : search_localisation(index->library, q, limit))
            results.push_back(index->content(event.id));
        reply(res, {{"results", results}, {"indexed", index->library.size()}});
    }

    json current_bridge() {
        auto client = bridge_client();
        const auto reply = client.Get("/api/status");
        if (!reply || reply->status != 200) return {};
        const auto parsed = json::parse(reply->body, nullptr, false);
        if (!parsed.is_object() || !parsed.contains("slots") || !parsed["slots"].is_array() ||
            parsed["slots"].size() != 3) return {};
        return parsed;
    }

    json send_bridge(const std::string& path, const json& body) {
        auto client = bridge_client();
        const auto result = client.Post(path, encoded(body), utf8_json);
        if (!result) return {{"applied", false}, {"error", "未连接游戏桥接，草稿仍保存在本机"}};
        const auto detail = json::parse(result->body, nullptr, false);
        const bool applied = result->status >= 200 && result->status < 300 &&
                             !(detail.is_object() && detail.contains("ok") && detail["ok"] == false);
        const auto reason = detail.is_object() && detail.contains("error") && detail["error"].is_string()
            ? detail["error"].get<std::string>() : "";
        return {{"applied", applied}, {"bridge", detail.is_discarded() ? json{} : detail},
                {"error", applied ? "" : "游戏桥接未接受请求" + (reason.empty() ? reason : "：" + reason)}};
    }

    void draft(const json& body, httplib::Response& res) {
        std::lock_guard queue_lock(bridge_commands_);
        json slots;
        if (body.contains("slots") && !read_slots(body["slots"], slots))
            return failure(res, 400, "需要 3 个有效槽位");
        for (const auto* field : {"global_enabled", "sync"}) {
            if (body.contains(field) && !body[field].is_boolean())
                return failure(res, 400, "开关值必须是布尔值");
        }
        json game_payload;
        bool global_change = false;
        bool enabled = true;
        {
            std::lock_guard lock(state_);
            if (slots.is_null()) slots = slots_;
            enabled = body.value("global_enabled", global_);
            global_change = body.contains("global_enabled") && enabled != global_;
            save(slots, enabled, override_, scan_mods_);
            slots_ = std::move(slots);
            global_ = enabled;
            if (body.value("sync", false)) {
                game_payload = {{"slots", slots_}, {"global_enabled", global_}, {"presync", true}};
            }
        }
        if (global_change && game_payload.is_null()) {
            const auto live = current_bridge();
            if (live.is_null()) return reply(res, {{"saved", true}, {"applied", false}, {"error", "未连接游戏桥接"}});
            game_payload = {{"slots", live["slots"]}, {"global_enabled", enabled}, {"presync", false}};
        }
        auto result = game_payload.is_null() ? json{{"saved", true}} : send_bridge("/api/slots", game_payload);
        result["saved"] = true;
        reply(res, result);
    }

    void command(const std::string& path, const json& body, httplib::Response& res) {
        std::lock_guard queue_lock(bridge_commands_);
        if (path == "/api/clear_all") {
            std::lock_guard lock(state_);
            const auto blank = blank_slots();
            save(blank, global_, override_, scan_mods_);
            slots_ = blank;
        }
        if (path == "/api/advance" || path == "/api/clear_all") return reply(res, send_bridge(path, body));
        int index = 0;
        if (body.contains("slot_index")) {
            if (!body["slot_index"].is_number_integer() || body["slot_index"] < 0 || body["slot_index"] > 2)
                return failure(res, 400, "槽位编号无效");
            index = body["slot_index"];
        }
        json selected;
        bool enabled;
        {
            std::lock_guard lock(state_);
            selected = slots_[index];
            enabled = global_;
        }
        json payload = selected;
        payload["slot"] = selected;
        payload["slot_index"] = index;
        payload["index"] = index;
        if (path == "/api/sync_now") {
            const auto live = current_bridge();
            if (live.is_null()) return reply(res, {{"applied", false}, {"error", "无法读取游戏队列，未修改现有槽位"}});
            auto active = live["slots"];
            active[index] = selected;
            const auto result = send_bridge("/api/slots", {{"slots", active}, {"global_enabled", enabled}, {"presync", false}});
            if (result["applied"] != true) return reply(res, result);
            payload["arm_overlay"] = selected["mode"] == "hijack_next" ? selected["window_type"] : json("off");
        } else if (path == "/api/fire_native") {
            payload["fire_native"] = true;
            payload["type"] = selected["window_type"];
        }
        reply(res, send_bridge(path, payload));
    }

    void fire_upcoming(const json& body, httplib::Response& res) {
        json item = {{"mode", "fire_native"}, {"enabled", true}, {"target_scope", "host"}};
        for (const auto* field : {"title", "desc", "options", "window_type", "target_scope"})
            if (const auto it = body.find(field); it != body.end()) item[field] = *it;
        json slot;
        if (!read_slot(item, slot) || slot["title"] == "")
            return failure(res, 400, "提前发送内容或范围无效");
        const auto type = slot["window_type"];
        std::lock_guard lock(bridge_commands_);
        reply(res, send_bridge("/api/fire_native", {{"slot", std::move(slot)}, {"type", type}, {"fire_native", true}}));
    }

    std::unique_ptr<httplib::Server> make_server(bool rebind = false) {
        using HandlerResponse = httplib::Server::HandlerResponse;
        auto server = std::make_unique<httplib::Server>();
        // Avoid overlapping another instance on startup. Rebinding our own port
        // requires address reuse while connections from the old listener drain.
        if (!rebind) server->set_socket_options(nullptr);
        server->set_keep_alive_max_count(1);
        server->new_task_queue = [] { return new httplib::ThreadPool(16, 48); };
        server->set_payload_max_length(256 * 1024).set_read_timeout(5, 0).set_write_timeout(5, 0);
        server->set_default_headers({
            {"Cache-Control", "no-store"}, {"X-Content-Type-Options", "nosniff"},
            {"Referrer-Policy", "no-referrer"}, {"X-Frame-Options", "DENY"},
            {"Content-Security-Policy", "default-src 'self'; img-src 'self' data: blob:; style-src 'self' 'unsafe-inline'; object-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'"}});
        server->set_pre_routing_handler([this](const auto& req, auto& res) {
            const bool local = local_request(req);
            const auto host = req.get_header_value("Host");
            const auto expected = local ? std::string(ip_loopback) + ":" + std::to_string(port_) : [&] {
                std::lock_guard lock(control_);
                return ip_.empty() ? std::string{} : ip_ + ":" + std::to_string(port_);
            }();
            if (expected.empty() || host != expected ||
                (req.has_header("Origin") && req.get_header_value("Origin") != "http://" + expected) ||
                req.get_header_value("Sec-Fetch-Site") == "cross-site") {
                failure(res, 403, "来源不被允许");
                return HandlerResponse::Handled;
            }
            if (local || (req.method == "POST" && (req.path == "/api/login" || req.path == "/login")))
                return HandlerResponse::Unhandled;
            const auto auth = authorize(req);
            if (auth == Auth::Ok) return HandlerResponse::Unhandled;
            if (req.path == "/" && req.method == "GET") res.set_content(login_html, utf8_html);
            else failure(res, auth == Auth::Throttled ? 429 : 401, "需要手机遥控 PIN");
            return HandlerResponse::Handled;
        });
        server->set_exception_handler([](const auto&, auto& res, std::exception_ptr error) {
            try { if (error) std::rethrow_exception(error); }
            catch (const std::exception& e) { return failure(res, 500, e.what()); }
            catch (...) {}
            failure(res, 500, "控制器发生错误");
        });
        const auto asset = [&](const char* path, std::string_view content, const char* type) {
            server->Get(path, [content, type](const auto&, auto& res) {
                res.set_content(content.data(), content.size(), type);
            });
        };
        asset("/", web::index, utf8_html);
        asset("/style.css", web::style, "text/css; charset=utf-8");
        asset("/app.js", web::app, "text/javascript; charset=utf-8");
        asset("/qrcode.js", web::qr, "text/javascript; charset=utf-8");
        asset("/api/presets", web::presets, utf8_json);
        server->Get("/api/state", [this](const auto& req, auto& res) { reply(res, snapshot(local_request(req))); });
        server->Get("/api/upcoming", [this](const auto&, auto& res) {
            json rows;
            {
                std::lock_guard lock(state_);
                rows = upcoming_;
            }
            reply(res, {{"upcoming", std::move(rows)}});
        });
        server->Get("/api/connection/check", [this](const auto&, auto& res) { reply(res, check_connection()); });
        server->Get("/api/install/status", [this](const auto& req, auto& res) {
            if (!local_request(req)) return failure(res, 403, "部署仅限本机");
            std::lock_guard lock(installation_);
            auto value = install_status();
            {
                std::lock_guard data_lock(state_);
                value["scan_mods"] = scan_mods_;
                value["game_override"] = override_.u8string();
            }
            reply(res, value);
        });
        server->Get("/api/loc/search", [this](const auto& req, auto& res) { search(req, res); });
        server->Get("/api/events", [this](const auto& req, auto& res) {
            if (streams_.fetch_add(1) >= 8) {
                --streams_;
                return failure(res, 503, "实时连接已满，使用轮询获取状态");
            }
            const auto epoch = stream_epoch_.load();
            res.set_chunked_content_provider("text/event-stream; charset=utf-8",
                [this, local = local_request(req), epoch, revision = 0u, last = std::string{}](auto offset, auto& sink) mutable {
                    {
                        std::unique_lock lock(control_);
                        if (offset > 0) control_changed_.wait_for(lock, 500ms, [&] {
                            return stopping_ || epoch != stream_epoch_ || revision != check_revision_;
                        });
                        revision = check_revision_;
                    }
                    if (stopping_ || epoch != stream_epoch_) { sink.done(); return true; }
                    auto state = encoded(snapshot(local));
                    if (state == last) {
                        const std::string heartbeat = ": connected\n\n";
                        return sink.write(heartbeat.data(), heartbeat.size());
                    }
                    last = state;
                    state = "data: " + state + "\n\n";
                    return sink.write(state.data(), state.size());
                }, [this](bool) { --streams_; });
        });
        server->Post("/login", [this](const auto& req, auto& res) {
            login({{"pin", req.has_param("pin") ? req.get_param_value("pin") : ""}}, res, true);
        });
        for (const auto* path : {"/api/login", "/api/slots", "/api/lan", "/api/sync_now", "/api/fire_native", "/api/fire_upcoming",
                                 "/api/hot_patch", "/api/advance", "/api/clear_all", "/api/install/settings",
                                 "/api/install/bridge", "/api/uninstall/bridge", "/api/install/mod"}) {
            server->Post(path, [this, route = std::string(path)](const auto& req, auto& res) {
                if (!local_request(req) && (route == "/api/lan" || route.rfind("/api/install/", 0) == 0 ||
                                            route.rfind("/api/uninstall/", 0) == 0))
                    return failure(res, 403, "此操作仅限本机");
                if (req.get_header_value("Content-Type").rfind("application/json", 0) != 0)
                    return failure(res, 415, "请发送 JSON");
                const auto body = json::parse(req.body, nullptr, false);
                if (!body.is_object()) return failure(res, 400, "请求必须是有效的 JSON 对象");
                if (route == "/api/login") return login(body, res, false);
                if (route == "/api/slots") return draft(body, res);
                if (route == "/api/lan") return change_lan(body, res);
                if (route == "/api/fire_upcoming") return fire_upcoming(body, res);
                if (route.rfind("/api/install/", 0) == 0 || route.rfind("/api/uninstall/", 0) == 0) {
                    std::lock_guard lock(installation_);
                    if (route == "/api/install/settings") return settings(body, res);
                    const auto paths = install_paths();
                    if (route == "/api/install/bridge") install_bridge(paths);
                    else if (route == "/api/uninstall/bridge") uninstall_bridge(paths);
                    else install_mod(paths);
                    return reply(res, install_status());
                }
                command(route, body, res);
            });
        }
        return server;
    }
};

Controller::Controller(fs::path package, fs::path data, unsigned bridge_port)
    : impl_(std::make_unique<Impl>(std::move(package), std::move(data), bridge_port)) {}
Controller::~Controller() { stop(); }
unsigned Controller::start(unsigned preferred_port) { return impl_->start(preferred_port); }
void Controller::stop() { impl_->stop(); }
unsigned Controller::port() const { return impl_->port(); }
std::string Controller::lan_url() const { return impl_->lan_url(); }
}
