#include "discovery/dns.hpp"

#include <cctype>
#include <cstdio>

namespace akicast::discovery {

namespace {

uint16_t be16(const Bytes &p, size_t at)
{
    return static_cast<uint16_t>((p[at] << 8) | p[at + 1]);
}

void put_be16(Bytes &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v & 0xff));
}

bool put_name(Bytes &out, const std::string &name)
{
    const size_t start = out.size();
    for (size_t i = 0; i < name.size();) {
        const size_t len_at = out.size();
        out.push_back(0);
        while (i < name.size() && name[i] != '.') {
            if (name[i] == '\\' && ++i == name.size())
                return false;
            out.push_back(static_cast<uint8_t>(name[i++]));
        }
        const size_t len = out.size() - len_at - 1;
        if (len == 0 || len > 63 || out.size() - start >= 255)
            return false;
        out[len_at] = static_cast<uint8_t>(len);
        if (i < name.size())
            ++i;
    }
    out.push_back(0);
    return true;
}

/* pos is advanced past the name as it appears at pos (not past a compression target) */
bool read_name(const Bytes &p, size_t &pos, std::string &out)
{
    out.clear();
    size_t cur = pos;
    size_t wire_length = 1;
    bool jumped = false;
    int hops = 0;
    while (true) {
        if (cur >= p.size())
            return false;
        const uint8_t len = p[cur];
        if (len == 0) {
            if (!jumped)
                pos = cur + 1;
            return true;
        }
        if ((len & 0xC0) == 0xC0) {
            if (cur + 1 >= p.size())
                return false;
            const size_t target = static_cast<size_t>(((len & 0x3F) << 8) | p[cur + 1]);
            if (!jumped)
                pos = cur + 2;
            jumped = true;
            if (++hops > 16 || target >= cur)
                return false;
            cur = target;
            continue;
        }
        if ((len & 0xC0) != 0 || cur + 1 + len > p.size())
            return false;
        if (!out.empty())
            out += '.';
        wire_length += 1 + len;
        if (wire_length > 255)
            return false;
        for (size_t i = cur + 1; i <= cur + len; ++i) {
            if (p[i] == '.' || p[i] == '\\')
                out += '\\';
            out += static_cast<char>(p[i]);
        }
        cur += 1 + static_cast<size_t>(len);
    }
}

bool parse_txt(const Bytes &p, size_t at, size_t end, std::map<std::string, std::string> &txt)
{
    while (at < end) {
        const size_t len = p[at++];
        if (at + len > end)
            return false;
        if (len == 0)
            continue;
        const std::string entry(reinterpret_cast<const char *>(p.data() + at), len);
        at += len;
        const size_t eq = entry.find('=');
        std::string key = entry.substr(0, eq);
        for (char &c : key)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        txt[key] = eq == std::string::npos ? std::string() : entry.substr(eq + 1);
    }
    return true;
}

bool parse_record(const Bytes &p, size_t &pos, Record &r)
{
    if (!read_name(p, pos, r.name) || pos + 10 > p.size())
        return false;

    r.type = be16(p, pos);
    const size_t rdlen = be16(p, pos + 8);
    const size_t rdata = pos + 10;
    const size_t end = rdata + rdlen;
    if (end > p.size())
        return false;

    size_t at = rdata;
    switch (r.type) {
    case kTypePtr:
        if (!read_name(p, at, r.target) || at != end)
            return false;
        break;
    case kTypeSrv:
        if (rdlen < 7)
            return false;
        r.port = be16(p, rdata + 4);
        at = rdata + 6;
        if (!read_name(p, at, r.target) || at != end)
            return false;
        break;
    case kTypeTxt:
        if (!parse_txt(p, rdata, end, r.txt))
            return false;
        break;
    case kTypeA: {
        if (rdlen != 4)
            return false;
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u", p[rdata], p[rdata + 1], p[rdata + 2],
                      p[rdata + 3]);
        r.ipv4 = buf;
        break;
    }
    default:
        break;
    }
    pos = end;
    return true;
}

}

Bytes build_query(const std::vector<std::pair<std::string, uint16_t>> &questions)
{
    Bytes out(12, 0);
    out[4] = static_cast<uint8_t>(questions.size() >> 8);
    out[5] = static_cast<uint8_t>(questions.size() & 0xff);
    for (const auto &q : questions) {
        if (!put_name(out, q.first))
            return {};
        put_be16(out, q.second);
        put_be16(out, 1);
    }
    return out;
}

bool parse_response(const Bytes &p, std::vector<Record> &out)
{
    out.clear();
    if (p.size() < 12 || !(be16(p, 2) & 0x8000))
        return false;

    const size_t qd = be16(p, 4);
    const size_t total = static_cast<size_t>(be16(p, 6)) + be16(p, 8) + be16(p, 10);
    size_t pos = 12;
    std::string scratch;

    for (size_t i = 0; i < qd; ++i) {
        if (!read_name(p, pos, scratch) || pos + 4 > p.size())
            return false;
        pos += 4;
    }

    for (size_t i = 0; i < total; ++i) {
        Record r;
        if (!parse_record(p, pos, r)) {
            out.clear();
            return false;
        }
        out.push_back(std::move(r));
    }
    return true;
}

}
