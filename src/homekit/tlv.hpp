#pragma once

#include "bytes.hpp"

#include <map>
#include <utility>
#include <vector>

namespace akicast::homekit {

enum TlvTag : uint8_t {
    PairingMethod = 0x00,
    Username = 0x01,
    Salt = 0x02,
    PublicKey = 0x03,
    Proof = 0x04,
    EncryptedData = 0x05,
    Sequence = 0x06,
    ErrorCode = 0x07,
    BackOff = 0x08,
    MFiCertificate = 0x09,
    Signature = 0x0a,
    Flags = 0x13,
};

Bytes tlv_encode_one(uint8_t type, const Bytes &data);
Bytes tlv_encode_one(uint8_t type, uint8_t value);
Bytes tlv_encode(uint8_t type, const Bytes &data,
                 const std::vector<std::pair<uint8_t, Bytes>> &extra = {});
std::map<uint8_t, Bytes> tlv_decode(const Bytes &data);

} /* namespace akicast::homekit */
