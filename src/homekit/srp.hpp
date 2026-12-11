#pragma once

#include "bytes.hpp"

namespace akicast::homekit {

class SrpClient {
public:
    SrpClient(const Bytes &salt, const Bytes &identity, const Bytes &password, const Bytes &secret1);
    ~SrpClient();

    SrpClient(const SrpClient &) = delete;
    SrpClient &operator=(const SrpClient &) = delete;

    Bytes compute_A() const;
    bool set_B(const Bytes &B);
    Bytes compute_M1() const;
    bool check_M2(const Bytes &M2) const;
    Bytes compute_K() const;

private:
    Bytes salt_;
    Bytes identity_;
    Bytes A_;
    Bytes B_;
    Bytes M1_;
    Bytes M2_;
    Bytes K_;
    bool b_set_ = false;

    struct Impl;
    Impl *impl_;
};

} /* namespace akicast::homekit */
