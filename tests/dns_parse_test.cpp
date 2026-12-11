#include "discovery/dns.hpp"

#include <cstdio>
#include <string>

using namespace akicast;
using namespace akicast::discovery;

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FAIL: %s\n", #c); return 1; } std::printf("ok: %s\n", #c); } while (0)

static void put16(Bytes &b, uint16_t v)
{
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v & 0xff));
}

static void put_label(Bytes &b, const std::string &s)
{
    b.push_back(static_cast<uint8_t>(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}

static void put_header(Bytes &b, uint16_t answers)
{
    put16(b, 0);
    put16(b, 0x8400);
    put16(b, 0);
    put16(b, answers);
    put16(b, 0);
    put16(b, 0);
}

static void put_record_head(Bytes &b, uint16_t type, uint16_t rdlen)
{
    put16(b, type);
    put16(b, 1);
    put16(b, 0);
    put16(b, 120);
    put16(b, rdlen);
}

int main()
{
    /* PTR + SRV + TXT + A, with names compressed against earlier occurrences */
    Bytes p;
    put_header(p, 4);

    const size_t type_off = p.size();
    put_label(p, "_airplay");
    put_label(p, "_tcp");
    put_label(p, "local");
    p.push_back(0);

    put_record_head(p, kTypePtr, 1 + 11 + 2);
    const size_t inst_off = p.size();
    put_label(p, "Living Room");
    p.push_back(0xC0);
    p.push_back(static_cast<uint8_t>(type_off));

    p.push_back(0xC0);
    p.push_back(static_cast<uint8_t>(inst_off));
    put_record_head(p, kTypeSrv, 6 + 1 + 4 + 1 + 5 + 1);
    put16(p, 0);
    put16(p, 0);
    put16(p, 7000);
    put_label(p, "room");
    put_label(p, "local");
    p.push_back(0);

    p.push_back(0xC0);
    p.push_back(static_cast<uint8_t>(inst_off));
    const std::string t1 = "pk=abc";
    const std::string t2 = "Model=AudioAccessory5,1";
    put_record_head(p, kTypeTxt, static_cast<uint16_t>(1 + t1.size() + 1 + t2.size()));
    put_label(p, t1);
    put_label(p, t2);

    put_label(p, "room");
    put_label(p, "local");
    p.push_back(0);
    put_record_head(p, kTypeA, 4);
    for (uint8_t b : {10, 0, 0, 9})
        p.push_back(b);

    std::vector<Record> r;
    CHECK(parse_response(p, r));
    CHECK(r.size() == 4);
    CHECK(r[0].type == kTypePtr && r[0].name == "_airplay._tcp.local");
    CHECK(r[0].target == "Living Room._airplay._tcp.local");
    CHECK(r[1].type == kTypeSrv && r[1].port == 7000 && r[1].target == "room.local");
    CHECK(r[1].name == "Living Room._airplay._tcp.local");
    CHECK(r[2].type == kTypeTxt && r[2].txt["pk"] == "abc");
    CHECK(r[2].txt["model"] == "AudioAccessory5,1");
    CHECK(r[3].type == kTypeA && r[3].ipv4 == "10.0.0.9");

    Bytes dotted_name = p;
    dotted_name[inst_off + 7] = '.';
    CHECK(parse_response(dotted_name, r));
    CHECK(r[0].target == "Living\\.Room._airplay._tcp.local");
    const Bytes follow_up = build_query({{r[0].target, kTypeAny}});
    CHECK(follow_up.size() > 23 && follow_up[12] == 11 && follow_up[19] == '.');

    Bytes loop;
    put_header(loop, 1);
    loop.push_back(0xC0);
    loop.push_back(12);
    put_record_head(loop, kTypeA, 4);
    for (uint8_t b : {1, 2, 3, 4})
        loop.push_back(b);
    CHECK(!parse_response(loop, r));
    CHECK(r.empty());

    Bytes truncated(p.begin(), p.end() - 3);
    CHECK(!parse_response(truncated, r));

    Bytes not_response = p;
    not_response[2] = 0;
    CHECK(!parse_response(not_response, r));

    const Bytes q = build_query({{"_raop._tcp.local", kTypePtr}});
    CHECK(q.size() == 12 + 1 + 5 + 1 + 4 + 1 + 5 + 1 + 4);
    CHECK(q[5] == 1 && q[12] == 5);
    CHECK(build_query({{"bad..name", kTypePtr}}).empty());

    std::puts("all dns parse checks passed");
    return 0;
}
