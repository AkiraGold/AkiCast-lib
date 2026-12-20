#include "homekit/bplist.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace akicast::homekit {
namespace {

enum class ObjType { Dict, Array, String, Data, Number, Bool };

struct PlistValue {
    ObjType type = ObjType::String;
    Bytes bytes;
    uint64_t number = 0;
    bool boolean = false;
    std::vector<PlistValue> array;
    std::vector<std::pair<Bytes, PlistValue>> dict;

    static PlistValue str(const Bytes &v)
    {
        PlistValue p;
        p.type = ObjType::String;
        p.bytes = v;
        return p;
    }
    static PlistValue data(const Bytes &v)
    {
        PlistValue p;
        p.type = ObjType::Data;
        p.bytes = v;
        return p;
    }
    static PlistValue num(uint64_t v)
    {
        PlistValue p;
        p.type = ObjType::Number;
        p.number = v;
        return p;
    }
    static PlistValue boolean_value(bool v)
    {
        PlistValue p;
        p.type = ObjType::Bool;
        p.boolean = v;
        return p;
    }
    static PlistValue arr(std::vector<PlistValue> v)
    {
        PlistValue p;
        p.type = ObjType::Array;
        p.array = std::move(v);
        return p;
    }
    static PlistValue map(std::vector<std::pair<Bytes, PlistValue>> v)
    {
        PlistValue p;
        p.type = ObjType::Dict;
        p.dict = std::move(v);
        return p;
    }
};

struct Entry {
    ObjType type = ObjType::String;
    Bytes bytes;
    uint64_t number = 0;
    bool boolean = false;
    std::vector<int> refs;
    std::vector<int> key_refs;
    std::vector<int> value_refs;
};

int bytes_for_value(uint64_t value)
{
    if (value <= 0xff)
        return 1;
    if (value <= 0xffff)
        return 2;
    if (value <= 0xffffffffULL)
        return 4;
    return 8;
}

void append_int_header(Bytes &out, uint8_t kind, uint64_t value)
{
    if (value < 15) {
        out.push_back(static_cast<uint8_t>((kind << 4) | static_cast<uint8_t>(value)));
        return;
    }
    out.push_back(static_cast<uint8_t>((kind << 4) | 0x0f));
    const int len_bytes = bytes_for_value(value);
    uint8_t int_type = 0x10;
    if (len_bytes == 2)
        int_type = 0x11;
    else if (len_bytes == 4)
        int_type = 0x12;
    else if (len_bytes == 8)
        int_type = 0x13;
    out.push_back(int_type);
    for (int i = len_bytes - 1; i >= 0; --i)
        out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xff));
}

void append_uint_be(Bytes &out, uint64_t value, int bytes)
{
    for (int i = bytes - 1; i >= 0; --i)
        out.push_back(static_cast<uint8_t>((value >> (i * 8)) & 0xff));
}

int append_entry_tree(const PlistValue &value, std::vector<Entry> &entries)
{
    const int id = static_cast<int>(entries.size());
    entries.push_back(Entry{});
    entries[static_cast<size_t>(id)].type = value.type;

    switch (value.type) {
    case ObjType::String:
    case ObjType::Data:
        entries[static_cast<size_t>(id)].bytes = value.bytes;
        break;
    case ObjType::Number:
        entries[static_cast<size_t>(id)].number = value.number;
        break;
    case ObjType::Bool:
        entries[static_cast<size_t>(id)].boolean = value.boolean;
        break;
    case ObjType::Array: {
        std::vector<int> refs;
        refs.reserve(value.array.size());
        for (const PlistValue &v : value.array)
            refs.push_back(append_entry_tree(v, entries));
        entries[static_cast<size_t>(id)].refs = std::move(refs);
        break;
    }
    case ObjType::Dict: {
        std::vector<int> key_refs;
        std::vector<int> value_refs;
        key_refs.reserve(value.dict.size());
        value_refs.reserve(value.dict.size());
        for (const auto &kv : value.dict)
            key_refs.push_back(append_entry_tree(PlistValue::str(kv.first), entries));
        for (const auto &kv : value.dict)
            value_refs.push_back(append_entry_tree(kv.second, entries));
        entries[static_cast<size_t>(id)].key_refs = std::move(key_refs);
        entries[static_cast<size_t>(id)].value_refs = std::move(value_refs);
        break;
    }
    }
    return id;
}

Bytes create_binary_plist(const PlistValue &root)
{
    std::vector<Entry> entries;
    append_entry_tree(root, entries);

    const int id_size = bytes_for_value(static_cast<uint64_t>(entries.size() - 1));
    Bytes out = bytes_from_str("bplist00");
    std::vector<uint64_t> offsets;
    offsets.reserve(entries.size());

    for (const Entry &entry : entries) {
        offsets.push_back(out.size());
        switch (entry.type) {
        case ObjType::String:
            append_int_header(out, 0x5, entry.bytes.size());
            bytes_append(out, entry.bytes);
            break;
        case ObjType::Data:
            append_int_header(out, 0x4, entry.bytes.size());
            bytes_append(out, entry.bytes);
            break;
        case ObjType::Number: {
            int len = bytes_for_value(entry.number);
            uint8_t int_type = 0x10;
            if (len == 2)
                int_type = 0x11;
            else if (len == 4)
                int_type = 0x12;
            else if (len == 8)
                int_type = 0x13;
            out.push_back(int_type);
            append_uint_be(out, entry.number, len);
            break;
        }
        case ObjType::Bool:
            out.push_back(entry.boolean ? 0x09 : 0x08);
            break;
        case ObjType::Array:
            append_int_header(out, 0xA, entry.refs.size());
            for (int ref : entry.refs)
                append_uint_be(out, static_cast<uint64_t>(ref), id_size);
            break;
        case ObjType::Dict:
            append_int_header(out, 0xD, entry.key_refs.size());
            for (int ref : entry.key_refs)
                append_uint_be(out, static_cast<uint64_t>(ref), id_size);
            for (int ref : entry.value_refs)
                append_uint_be(out, static_cast<uint64_t>(ref), id_size);
            break;
        }
    }

    const uint64_t offset_table_offset = out.size();
    const int offset_size = bytes_for_value(offset_table_offset);
    for (uint64_t off : offsets)
        append_uint_be(out, off, offset_size);

    out.insert(out.end(), 6, 0);
    out.push_back(static_cast<uint8_t>(offset_size));
    out.push_back(static_cast<uint8_t>(id_size));
    append_uint_be(out, entries.size(), 8);
    append_uint_be(out, 0, 8);
    append_uint_be(out, offset_table_offset, 8);
    return out;
}

void append_plist_string(Bytes &out, const Bytes &str)
{
    if (str.size() < 15) {
        out.push_back(static_cast<uint8_t>(0x50 | str.size()));
    } else {
        out.push_back(0x5f);
        out.push_back(0x10);
        out.push_back(static_cast<uint8_t>(str.size() & 0xff));
    }
    bytes_append(out, str);
}

}

#include "homekit/bplist_extract.inc.cpp"

bool bplist_extract_pk(const Bytes &data, Bytes &pk)
{
    Bytes body = trim_to_bplist(data);
    Val root = parse_root_npm(body);
    if (root.is_null())
        return false;
    Val info = unwrap_info_dict(std::move(root));
    Val v;
    if (dict_get(info, "pk", v) && coerce_pk(v, pk))
        return true;
    if (dict_get(info, "pi", v) && coerce_pk(v, pk))
        return true;
    return false;
}

bool bplist_extract_ap2_stream_ports(const Bytes &data, uint16_t &data_port, uint16_t &control_port)
{
    data_port = 0;
    control_port = 0;
    Bytes body = trim_to_bplist(data);
    Val root = parse_root_npm(body);
    if (root.is_null())
        return false;
    Val top = unwrap_info_dict(std::move(root));
    Val streams_v;
    if (!dict_get(top, "streams", streams_v) || !streams_v.is_array() || streams_v.array.empty())
        return false;
    const Val &stream0 = streams_v.array[0];
    if (!stream0.is_dict())
        return false;
    Val dp, cp;
    if (dict_get(stream0, "dataPort", dp) && dp.is_number() && dp.number > 0 && dp.number <= 65535)
        data_port = static_cast<uint16_t>(dp.number);
    if (dict_get(stream0, "controlPort", cp) && cp.is_number() && cp.number > 0 && cp.number <= 65535)
        control_port = static_cast<uint16_t>(cp.number);
    return data_port > 0 || control_port > 0;
}

bool bplist_extract_event_port(const Bytes &data, uint16_t &event_port)
{
    event_port = 0;
    Bytes body = trim_to_bplist(data);
    Val root = parse_root_npm(body);
    if (root.is_null())
        return false;
    Val top = unwrap_info_dict(std::move(root));
    Val ep;
    if (!dict_get(top, "eventPort", ep) || !ep.is_number())
        return false;
    if (ep.number == 0 || ep.number > 65535)
        return false;
    event_port = static_cast<uint16_t>(ep.number);
    return true;
}

Bytes bplist_create_setup_ap2_1(const Bytes &device_id, const Bytes &session_uuid, uint16_t timing_port)
{
    Bytes out = bytes_from_str("bplist00");
    const int start = 8;
    std::vector<int> offsets;
    int pos = start;

    out.push_back(0xd4);
    for (uint8_t b : {uint8_t{0x01}, uint8_t{0x02}, uint8_t{0x03}, uint8_t{0x04},
                      uint8_t{0x05}, uint8_t{0x06}, uint8_t{0x07}, uint8_t{0x08}})
        out.push_back(b);
    offsets.push_back(pos);
    pos = static_cast<int>(out.size());

    for (const char *s : {"deviceID", "sessionUUID", "timingPort", "timingProtocol"}) {
        append_plist_string(out, bytes_from_str(s));
        offsets.push_back(pos);
        pos = static_cast<int>(out.size());
    }

    append_plist_string(out, device_id);
    offsets.push_back(pos);
    pos = static_cast<int>(out.size());

    append_plist_string(out, session_uuid);
    offsets.push_back(pos);
    pos = static_cast<int>(out.size());

    out.push_back(0x11);
    out.push_back(static_cast<uint8_t>((timing_port >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>(timing_port & 0xff));
    offsets.push_back(pos);
    pos = static_cast<int>(out.size());

    append_plist_string(out, bytes_from_str("NTP"));
    offsets.push_back(pos);

    const int offset_table_start = static_cast<int>(out.size());
    for (int off : offsets)
        out.push_back(static_cast<uint8_t>(off & 0xff));

    out.insert(out.end(), 6, 0);
    out.push_back(1);
    out.push_back(1);
    for (int i = 7; i >= 0; --i)
        out.push_back(static_cast<uint8_t>((uint64_t{9} >> (i * 8)) & 0xff));
    for (int i = 7; i >= 0; --i)
        out.push_back(0);
    for (int i = 7; i >= 0; --i)
        out.push_back(static_cast<uint8_t>((static_cast<uint64_t>(offset_table_start) >> (i * 8)) & 0xff));
    return out;
}

Bytes bplist_create_set_peers(const Bytes &receiver_ip, const Bytes &local_ip)
{
    return create_binary_plist(PlistValue::arr({PlistValue::str(receiver_ip), PlistValue::str(local_ip)}));
}

Bytes bplist_create_setup_ap2_2(uint16_t control_port, const Bytes &shk, uint64_t stream_connection_id,
                                uint32_t latency_min_frames, uint32_t latency_max_frames,
                                const StreamFormat &format)
{
    std::vector<std::pair<Bytes, PlistValue>> stream = {
        {bytes_from_str("audioFormat"), PlistValue::num(alac_format_flag(format))},
        {bytes_from_str("audioMode"), PlistValue::str(bytes_from_str("default"))},
        {bytes_from_str("controlPort"), PlistValue::num(control_port)},
        {bytes_from_str("ct"), PlistValue::num(2)},
        {bytes_from_str("isMedia"), PlistValue::boolean_value(true)},
        {bytes_from_str("latencyMax"), PlistValue::num(latency_max_frames)},
        {bytes_from_str("latencyMin"), PlistValue::num(latency_min_frames)},
        {bytes_from_str("shk"), PlistValue::data(shk)},
        {bytes_from_str("spf"), PlistValue::num(kAlacFrames)},
        {bytes_from_str("sr"), PlistValue::num(format.sample_rate)},
        {bytes_from_str("type"), PlistValue::num(0x60)},
        {bytes_from_str("supportsDynamicStreamID"), PlistValue::boolean_value(false)},
        {bytes_from_str("streamConnectionID"), PlistValue::num(stream_connection_id)},
    };
    return create_binary_plist(
        PlistValue::map({{bytes_from_str("streams"), PlistValue::arr({PlistValue::map(std::move(stream))})}}));
}

}
