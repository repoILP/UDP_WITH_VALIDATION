#ifndef RUDP_PROTOCOL_H
#define RUDP_PROTOCOL_H

#include <stdint.h>

#define RUDP_PORT 8080
#define RUDP_MAX_DATA 1000
#define RUDP_MAX_PACKETS 1000
#define RUDP_MAX_MESSAGE (RUDP_MAX_DATA * RUDP_MAX_PACKETS)

#define RUDP_MAGIC 0x52554450u /* "RUDP" */
#define RUDP_VERSION 1

#define RUDP_TYPE_DATA  0
#define RUDP_TYPE_ACK   1
#define RUDP_TYPE_NACK  2
#define RUDP_TYPE_FIN   3
#define RUDP_TYPE_ERROR 4

#define RUDP_OK             0
#define RUDP_ERR_MALFORMED  1
#define RUDP_ERR_TOO_LARGE  2
#define RUDP_ERR_BAD_CRC    3
#define RUDP_ERR_TIMEOUT    4

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint8_t  version;
    uint8_t  type;
    uint16_t payload_len;

    uint32_t transfer_id;
    uint32_t seq;
    uint32_t total_packets;

    uint32_t crc32;
} rudp_header_t;
#pragma pack(pop)

static inline uint32_t rudp_hton32(uint32_t x) {
    return ((x & 0x000000ffU) << 24) |
           ((x & 0x0000ff00U) << 8)  |
           ((x & 0x00ff0000U) >> 8)  |
           ((x & 0xff000000U) >> 24);
}

static inline uint32_t rudp_ntoh32(uint32_t x) {
    return rudp_hton32(x);
}

uint32_t rudp_crc32(const void *data, uint32_t len);

#endif
