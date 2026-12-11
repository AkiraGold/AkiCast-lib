
enum class ValKind { Null, String, Data, Number, Array, Dict };

struct Val {
    ValKind kind = ValKind::Null;
    std::string str;
    Bytes data;
    uint64_t number = 0;
    std::vector<Val> array;
    std::vector<std::pair<std::string, Val>> dict;

    bool is_null() const { return kind == ValKind::Null; }
    bool is_string() const { return kind == ValKind::String; }
    bool is_data() const { return kind == ValKind::Data; }
    bool is_number() const { return kind == ValKind::Number; }
    bool is_array() const { return kind == ValKind::Array; }
    bool is_dict() const { return kind == ValKind::Dict; }

    static Val make_str(std::string s) {
        Val v; v.kind = ValKind::String; v.str = std::move(s); return v;
    }
    static Val make_data(Bytes b) {
        Val v; v.kind = ValKind::Data; v.data = std::move(b); return v;
    }
    static Val make_num(uint64_t n) {
        Val v; v.kind = ValKind::Number; v.number = n; return v;
    }
    static Val make_arr(std::vector<Val> a) {
        Val v; v.kind = ValKind::Array; v.array = std::move(a); return v;
    }
    static Val make_dict(std::vector<std::pair<std::string, Val>> d) {
        Val v; v.kind = ValKind::Dict; v.dict = std::move(d); return v;
    }
};

Val parse_root_npm(const Bytes &body)
{
    if (body.size() < 32)
        return {};
    if (!(body.size() >= 8 && body[0]=='b' && body[1]=='p' && body[2]=='l' && body[3]=='i'
          && body[4]=='s' && body[5]=='t' && body[6]=='0' && body[7]=='0'))
        return {};

    const uint8_t *buf = body.data();
    const int bufLen = static_cast<int>(body.size());
    const int trailerStart = bufLen - 32;
    const uint8_t offsetSize = buf[trailerStart + 6];
    const uint8_t objectRefSize = buf[trailerStart + 7];

    auto readUInt64BE = [&](int pos) -> uint64_t {
        if (pos + 8 > bufLen) return 0;
        return (uint64_t(buf[pos + 4]) << 24) | (uint64_t(buf[pos + 5]) << 16)
             | (uint64_t(buf[pos + 6]) << 8) | uint64_t(buf[pos + 7]);
    };
    auto readUInt = [&](int pos, int len) -> uint64_t {
        if (pos + len > bufLen) return 0;
        uint64_t v = 0;
        for (int i = 0; i < len; i++)
            v = (v << 8) | buf[pos + i];
        return v;
    };

    const uint64_t numObjects = readUInt64BE(trailerStart + 8);
    const uint64_t topObject = readUInt64BE(trailerStart + 16);
    const uint64_t offsetTableOffset = readUInt64BE(trailerStart + 24);
    if (numObjects == 0 || topObject >= numObjects
        || offsetTableOffset + numObjects * offsetSize > static_cast<uint64_t>(bufLen))
        return {};

    std::vector<uint64_t> offsetTable(static_cast<size_t>(numObjects));
    for (uint64_t i = 0; i < numObjects; i++) {
        int pos = static_cast<int>(offsetTableOffset + i * offsetSize);
        offsetTable[static_cast<size_t>(i)] = readUInt(pos, offsetSize);
    }

    std::function<Val(uint64_t)> parseObject;
    parseObject = [&](uint64_t tableOffset) -> Val {
        if (tableOffset >= numObjects) return {};
        const uint64_t offset = offsetTable[static_cast<size_t>(tableOffset)];
        if (offset >= static_cast<uint64_t>(bufLen)) return {};
        const int o = static_cast<int>(offset);
        const uint8_t type = buf[o];
        const int objType = (type >> 4) & 0x0F;
        const int objInfo = type & 0x0F;

        if (objType == 0x05 || objType == 0x06) {
            uint64_t length = static_cast<uint64_t>(objInfo);
            int stroffset = 1;
            if (objInfo == 0x0F && o + 2 < bufLen) {
                const uint8_t intType = buf[o + 1];
                const int intLength = 1 << (intType & 0x0F);
                stroffset = 2 + intLength;
                if (o + stroffset > bufLen) return {};
                length = readUInt(o + 2, intLength);
            }
            if (objType == 0x05) {
                if (o + stroffset + static_cast<int>(length) <= bufLen)
                    return Val::make_str(std::string(reinterpret_cast<const char*>(buf + o + stroffset),
                                                     static_cast<size_t>(length)));
                return {};
            }
            const int byteLen = static_cast<int>(length * 2);
            if (o + stroffset + byteLen <= bufLen) {
                std::string str;
                str.reserve(static_cast<size_t>(length));
                for (int i = 0; i < byteLen; i += 2) {
                    const char16_t c = static_cast<char16_t>((buf[o + stroffset + i] << 8)
                                                             | buf[o + stroffset + i + 1]);
                    if (c < 0x80) str.push_back(static_cast<char>(c));
                    else {
                        if (c < 0x800) {
                            str.push_back(static_cast<char>(0xc0 | (c >> 6)));
                            str.push_back(static_cast<char>(0x80 | (c & 0x3f)));
                        } else {
                            str.push_back(static_cast<char>(0xe0 | (c >> 12)));
                            str.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3f)));
                            str.push_back(static_cast<char>(0x80 | (c & 0x3f)));
                        }
                    }
                }
                return Val::make_str(std::move(str));
            }
            return {};
        }
        if (objType == 0x04) {
            int dataoffset = 1;
            uint64_t length = static_cast<uint64_t>(objInfo);
            if (objInfo == 0x0F && o + 2 < bufLen) {
                const uint8_t intType = buf[o + 1];
                const int intLength = 1 << (intType & 0x0F);
                if (o + 2 + intLength > bufLen) return {};
                length = readUInt(o + 2, intLength);
                dataoffset = 2 + intLength;
            }
            if (o + dataoffset + static_cast<int>(length) <= bufLen)
                return Val::make_data(Bytes(buf + o + dataoffset, buf + o + dataoffset + static_cast<int>(length)));
            return {};
        }
        if (objType == 0x01) {
            const int intLen = 1 << objInfo;
            if (o + 1 + intLen > bufLen) return {};
            uint64_t v = 0;
            for (int i = 0; i < intLen; i++)
                v = (v << 8) | buf[o + 1 + i];
            return Val::make_num(v);
        }
        if (objType == 0x08) {
            const int uidLen = objInfo + 1;
            if (o + 1 + uidLen > bufLen) return {};
            return parseObject(readUInt(o + 1, uidLen));
        }
        if (objType == 0x0A) {
            uint64_t length = static_cast<uint64_t>(objInfo);
            int arrayoffset = 1;
            if (objInfo == 0x0F && o + 2 < bufLen) {
                const uint8_t intType = buf[o + 1];
                const int intLength = 1 << (intType & 0x0F);
                arrayoffset = 2 + intLength;
                if (o + arrayoffset > bufLen) return {};
                length = readUInt(o + 2, intLength);
            }
            std::vector<Val> arr;
            for (uint64_t i = 0; i < length; i++) {
                int refPos = o + arrayoffset + static_cast<int>(i * objectRefSize);
                if (refPos + objectRefSize > bufLen) break;
                Val elem = parseObject(readUInt(refPos, objectRefSize));
                if (!elem.is_null())
                    arr.push_back(std::move(elem));
            }
            return Val::make_arr(std::move(arr));
        }
        if (objType == 0x0D) {
            uint64_t length = static_cast<uint64_t>(objInfo);
            int dictoffset = 1;
            if (objInfo == 0x0F && o + 2 < bufLen) {
                const uint8_t intType = buf[o + 1];
                const int intLength = 1 << (intType & 0x0F);
                dictoffset = 2 + intLength;
                if (o + dictoffset > bufLen) return {};
                length = readUInt(o + 2, intLength);
            }
            std::vector<std::pair<std::string, Val>> dict;
            for (uint64_t i = 0; i < length; i++) {
                int keyRefPos = o + dictoffset + static_cast<int>(i * objectRefSize);
                int valRefPos = o + dictoffset + static_cast<int>(length * objectRefSize + i * objectRefSize);
                if (keyRefPos + objectRefSize > bufLen || valRefPos + objectRefSize > bufLen) break;
                Val keyV = parseObject(readUInt(keyRefPos, objectRefSize));
                Val valV = parseObject(readUInt(valRefPos, objectRefSize));
                if (keyV.is_string())
                    dict.emplace_back(keyV.str, std::move(valV));
            }
            return Val::make_dict(std::move(dict));
        }
        return {};
    };

    return parseObject(topObject);
}

static Bytes trim_to_bplist(Bytes body)
{
    size_t a = 0, b = body.size();
    while (a < b && (body[a] == ' ' || body[a] == '\t' || body[a] == '\r' || body[a] == '\n'))
        ++a;
    while (b > a && (body[b-1] == ' ' || body[b-1] == '\t' || body[b-1] == '\r' || body[b-1] == '\n'))
        --b;
    body = Bytes(body.begin() + static_cast<std::ptrdiff_t>(a), body.begin() + static_cast<std::ptrdiff_t>(b));
    if (body.size() >= 8) {
        const char *magic = "bplist00";
        bool ok = true;
        for (int i = 0; i < 8; i++) if (body[i] != static_cast<uint8_t>(magic[i])) { ok = false; break; }
        if (!ok) {
            for (size_t i = 0; i + 8 <= body.size(); i++) {
                bool m = true;
                for (int j = 0; j < 8; j++) if (body[i+j] != static_cast<uint8_t>(magic[j])) { m = false; break; }
                if (m) { body = Bytes(body.begin() + static_cast<std::ptrdiff_t>(i), body.end()); break; }
            }
        }
    }
    return body;
}

static bool dict_get(const Val &d, const char *key, Val &out)
{
    if (!d.is_dict()) return false;
    for (const auto &kv : d.dict) {
        if (kv.first == key) { out = kv.second; return true; }
    }
    return false;
}

static Val unwrap_info_dict(Val root)
{
    if (root.is_array() && !root.array.empty())
        return root.array[0];
    return root;
}

static bool coerce_pk(Val v, Bytes &pk)
{
    while (v.is_array() && !v.array.empty())
        v = v.array[0];
    if (v.is_dict()) {
        for (const auto &kv : v.dict) {
            if (kv.second.is_data() && kv.second.data.size() >= 32) {
                pk = kv.second.data; return true;
            }
            if (kv.second.is_array() && !kv.second.array.empty() && kv.second.array[0].is_data()
                && kv.second.array[0].data.size() >= 32) {
                pk = kv.second.array[0].data; return true;
            }
        }
        return false;
    }
    if (v.is_data() && v.data.size() >= 32) {
        pk = v.data; return true;
    }
    return false;
}
