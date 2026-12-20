#pragma once

#include "bytes.hpp"
#include "stream_format.hpp"

#include <cstdint>

namespace akicast::homekit {

bool bplist_extract_pk(const Bytes &data, Bytes &pk);

bool bplist_extract_ap2_stream_ports(const Bytes &data, uint16_t &data_port, uint16_t &control_port);

bool bplist_extract_event_port(const Bytes &data, uint16_t &event_port);

Bytes bplist_create_setup_ap2_1(const Bytes &device_id, const Bytes &session_uuid, uint16_t timing_port);
Bytes bplist_create_set_peers(const Bytes &receiver_ip, const Bytes &local_ip);
Bytes bplist_create_setup_ap2_2(uint16_t control_port, const Bytes &shk, uint64_t stream_connection_id,
                                uint32_t latency_min_frames = 11025, uint32_t latency_max_frames = 88200,
                                const StreamFormat &format = {});

}
