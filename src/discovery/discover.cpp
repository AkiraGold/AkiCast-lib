#include "discovery/discover.hpp"

#include "discovery/dns.hpp"
#include "log.hpp"
#include "net/ifaces.hpp"
#include "net/socket.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <map>
#include <set>

namespace akicast::discovery {

namespace {

constexpr const char *kMdnsGroup = "224.0.0.251";
constexpr uint16_t kMdnsPort = 5353;
constexpr const char *kAirplayType = "_airplay._tcp.local";
constexpr const char *kRaopType = "_raop._tcp.local";
constexpr int kMaxFollowUps = 6;

struct Instance {
    std::string full_name;
    bool raop = false;
    std::string label;
    std::string ip;
    std::string target;
    uint16_t port = 0;
    bool has_txt = false;
    std::map<std::string, std::string> txt;
    int follow_ups = 0;

    bool complete() const { return port != 0 && has_txt; }
};

std::string lower(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ends_with(const std::string &s, const std::string &suffix)
{
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string txt_value(const Instance &i, const char *key)
{
    const auto it = i.txt.find(key);
    return it == i.txt.end() ? std::string() : it->second;
}

bool starts_with_icase(const std::string &s, const char *prefix)
{
    return lower(s).rfind(prefix, 0) == 0;
}

bool likely_audio(const Instance &i)
{
    if (!txt_value(i, "pk").empty())
        return true;
    for (const char *key : {"model", "am"}) {
        const std::string v = txt_value(i, key);
        if (starts_with_icase(v, "audioaccessory") || starts_with_icase(v, "appletv"))
            return true;
    }
    return false;
}

std::string normalize_id(std::string id)
{
    id.erase(std::remove(id.begin(), id.end(), ':'), id.end());
    for (char &c : id)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return id;
}

std::string device_key(const Instance &i)
{
    for (const char *key : {"deviceid", "id"}) {
        const std::string id = normalize_id(txt_value(i, key));
        if (!id.empty())
            return id;
    }
    const size_t at = i.label.find('@');
    if (i.raop && at == 12)
        return normalize_id(i.label.substr(0, at));
    return i.ip;
}

Instance *instance_for(std::map<std::string, Instance> &all, const std::string &name)
{
    const std::string key = lower(name);
    const auto it = all.find(key);
    if (it != all.end())
        return &it->second;

    for (const bool raop : {false, true}) {
        const std::string suffix = std::string(".") + (raop ? kRaopType : kAirplayType);
        if (!ends_with(key, suffix) || key.size() == suffix.size())
            continue;
        Instance inst;
        inst.full_name = name;
        inst.raop = raop;
        const size_t end = name.size() - suffix.size();
        for (size_t pos = 0; pos < end; ++pos) {
            if (name[pos] == '\\' && pos + 1 < end)
                ++pos;
            inst.label += name[pos];
        }
        return &all.emplace(key, std::move(inst)).first->second;
    }
    return nullptr;
}

void send_queries(net::UdpSocket &sock, const std::vector<std::string> &ifaces,
                  const std::vector<std::pair<std::string, uint16_t>> &questions)
{
    const Bytes packet = build_query(questions);
    if (packet.empty())
        return;
    if (ifaces.empty()) {
        sock.send_to(packet, kMdnsGroup, kMdnsPort);
        return;
    }
    for (const std::string &ip : ifaces) {
        if (sock.set_multicast_if(ip))
            sock.send_to(packet, kMdnsGroup, kMdnsPort);
    }
}

void merge(const std::map<std::string, Instance> &all, std::vector<Device> &out)
{
    std::map<std::string, Device> by_key;
    std::map<std::string, bool> has_airplay_port;

    for (const auto &entry : all) {
        const Instance &i = entry.second;
        if (i.port == 0 || i.ip.empty())
            continue;
        if (!i.raop && !likely_audio(i))
            continue;

        Device &d = by_key[device_key(i)];
        if (d.id.empty())
            d.id = device_key(i);
        if (d.host.empty() || !i.raop)
            d.host = i.ip;

        const std::string fn = txt_value(i, "fn");
        if (!fn.empty())
            d.name = fn;
        else if (d.name.empty()) {
            const size_t at = i.label.find('@');
            d.name = i.raop && at != std::string::npos ? i.label.substr(at + 1) : i.label;
        }

        std::string model = txt_value(i, "model");
        if (model.empty())
            model = txt_value(i, "am");
        if (model.empty())
            model = txt_value(i, "md");
        if (d.model.empty() || !i.raop)
            d.model = model.empty() ? d.model : model;

        if (!i.raop) {
            d.port = i.port;
            has_airplay_port[d.id] = true;
        } else if (!has_airplay_port[d.id]) {
            d.port = i.port;
        }
    }

    for (auto &entry : by_key)
        out.push_back(std::move(entry.second));
}

}

bool scan(uint32_t timeout_ms, std::vector<Device> &out)
{
    out.clear();

    net::UdpSocket sock;
    if (!sock.bind(0))
        return false;

    const std::vector<std::string> ifaces = net::local_ipv4_addresses();
    std::map<std::string, Instance> instances;
    std::map<std::string, std::string> addresses;

    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    const auto deadline = start + std::chrono::milliseconds(timeout_ms);
    auto next_send = start;
    int sends = 0;

    while (clock::now() < deadline) {
        if (clock::now() >= next_send) {
            std::vector<std::pair<std::string, uint16_t>> questions = {
                {kAirplayType, kTypePtr},
                {kRaopType, kTypePtr},
            };
            std::set<std::string> queried_hosts;
            for (auto &entry : instances) {
                Instance &i = entry.second;
                if (i.follow_ups >= kMaxFollowUps || questions.size() >= 14)
                    continue;
                const bool query_host = !i.target.empty() && !addresses.contains(i.target) &&
                                        queried_hosts.insert(i.target).second;
                if (!i.complete() || query_host)
                    ++i.follow_ups;
                if (!i.complete())
                    questions.emplace_back(i.full_name, kTypeAny);
                if (query_host)
                    questions.emplace_back(i.target, kTypeA);
            }
            send_queries(sock, ifaces, questions);
            ++sends;
            next_send = clock::now() + std::chrono::milliseconds(sends < 3 ? 250 : 500);
        }

        std::string from;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - clock::now());
        if (remaining.count() <= 0)
            break;
        const Bytes packet = sock.recv_from(9000, &from, nullptr,
                                           static_cast<int>(std::min<int64_t>(40, remaining.count())));
        if (packet.empty())
            continue;

        std::vector<Record> records;
        if (!parse_response(packet, records))
            continue;

        for (const Record &r : records) {
            if (r.type == kTypePtr) {
                const std::string type = lower(r.name);
                if (type != kAirplayType && type != kRaopType)
                    continue;
                if (Instance *i = instance_for(instances, r.target); i && i->ip.empty())
                    i->ip = from;
            } else if (r.type == kTypeSrv) {
                if (Instance *i = instance_for(instances, r.name)) {
                    i->port = r.port;
                    i->target = lower(r.target);
                    i->ip = from;
                }
            } else if (r.type == kTypeTxt) {
                if (Instance *i = instance_for(instances, r.name)) {
                    i->txt = r.txt;
                    i->has_txt = true;
                    if (i->ip.empty())
                        i->ip = from;
                }
            } else if (r.type == kTypeA) {
                addresses[lower(r.name)] = r.ipv4;
            }
        }
    }

    for (auto &[key, instance] : instances) {
        const auto address = addresses.find(instance.target);
        if (address != addresses.end())
            instance.ip = address->second;
    }
    merge(instances, out);
    debug_log("discovery: %zu instances, %zu devices", instances.size(), out.size());
    return true;
}

}
