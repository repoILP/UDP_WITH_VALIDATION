#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#include "protocol.h"

typedef struct {
    char *data;
    uint16_t len;
    int received;
} packet_slot_t;

static int send_control(
    int sock,
    struct sockaddr_in *client,
    socklen_t client_len,
    uint8_t type,
    uint32_t transfer_id,
    uint32_t seq
) {
    rudp_header_t h = {0};

    h.magic = rudp_hton32(RUDP_MAGIC);
    h.version = RUDP_VERSION;
    h.type = type;
    h.payload_len = 0;
    h.transfer_id = rudp_hton32(transfer_id);
    h.seq = rudp_hton32(seq);
    h.total_packets = 0;
    h.crc32 = 0;

    return sendto(sock, &h, sizeof(h), 0,
                  (struct sockaddr *)client, client_len);
}

static int validate_header(const rudp_header_t *h, ssize_t received) {
    if (received < (ssize_t)sizeof(rudp_header_t))
        return 0;

    if (rudp_ntoh32(h->magic) != RUDP_MAGIC)
        return 0;

    if (h->version != RUDP_VERSION)
        return 0;

    uint16_t payload_len = ntohs(h->payload_len);

    if (payload_len > RUDP_MAX_DATA)
        return 0;

    if (sizeof(rudp_header_t) + payload_len != (size_t)received)
        return 0;

    return 1;
}

int main(void) {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        perror("socket");
        return EXIT_FAILURE;
    }

    struct sockaddr_in server = {0};
    server.sin_family = AF_INET;
    server.sin_addr.s_addr = htonl(INADDR_ANY);
    server.sin_port = htons(RUDP_PORT);

    if (bind(sock, (struct sockaddr *)&server, sizeof(server)) < 0) {
        perror("bind");
        close(sock);
        return EXIT_FAILURE;
    }

    printf("RUDP server listening on UDP port %d\n", RUDP_PORT);

    char buffer[sizeof(rudp_header_t) + RUDP_MAX_DATA];

    uint32_t active_transfer = 0;
    uint32_t expected_packets = 0;
    uint32_t received_packets = 0;

    packet_slot_t packets[RUDP_MAX_PACKETS] = {0};

    while (1) {
        struct sockaddr_in client;
        socklen_t client_len = sizeof(client);

        ssize_t n = recvfrom(
            sock,
            buffer,
            sizeof(buffer),
            0,
            (struct sockaddr *)&client,
            &client_len
        );

        if (n < 0) {
            if (errno == EINTR)
                continue;

            perror("recvfrom");
            break;
        }

        rudp_header_t header;
        memcpy(&header, buffer, sizeof(header));

        if (!validate_header(&header, n)) {
            fprintf(stderr, "Ignoring malformed packet\n");
            continue;
        }

        uint32_t transfer_id = rudp_ntoh32(header.transfer_id);
        uint32_t seq = rudp_ntoh32(header.seq);
        uint32_t total = rudp_ntoh32(header.total_packets);
        uint16_t payload_len = ntohs(header.payload_len);

        if (header.type != RUDP_TYPE_DATA) {
            if (header.type == RUDP_TYPE_FIN &&
                transfer_id == active_transfer) {
                printf("FIN received\n");
            }
            continue;
        }

        if (total == 0 || total > RUDP_MAX_PACKETS ||
            seq >= total) {
            send_control(sock, &client, client_len,
                         RUDP_TYPE_ERROR, transfer_id,
                         RUDP_ERR_TOO_LARGE);
            continue;
        }

        /*
         * New transfer.
         * A transfer_id prevents packets from an old transmission
         * from being mixed with a new one.
         */
        if (active_transfer != transfer_id) {
            for (uint32_t i = 0; i < RUDP_MAX_PACKETS; ++i) {
                free(packets[i].data);
                packets[i].data = NULL;
                packets[i].len = 0;
                packets[i].received = 0;
            }

            active_transfer = transfer_id;
            expected_packets = total;
            received_packets = 0;

            printf("\nNew transfer: id=%u, packets=%u\n",
                   active_transfer, expected_packets);
        }

        if (total != expected_packets) {
            send_control(sock, &client, client_len,
                         RUDP_TYPE_ERROR, transfer_id,
                         RUDP_ERR_MALFORMED);
            continue;
        }

        const uint8_t *payload =
            (const uint8_t *)buffer + sizeof(rudp_header_t);

        uint32_t expected_crc = rudp_crc32(payload, payload_len);
        uint32_t received_crc = rudp_ntoh32(header.crc32);

        if (expected_crc != received_crc) {
            fprintf(stderr, "CRC error on packet %u\n", seq);

            send_control(sock, &client, client_len,
                         RUDP_TYPE_NACK, transfer_id, seq);
            continue;
        }

        if (!packets[seq].received) {
            packets[seq].data = malloc(payload_len + 1);

            if (!packets[seq].data) {
                perror("malloc");
                break;
            }

            memcpy(packets[seq].data, payload, payload_len);
            packets[seq].data[payload_len] = '\0';
            packets[seq].len = payload_len;
            packets[seq].received = 1;

            received_packets++;

            printf("Received packet %u/%u\n",
                   seq + 1, expected_packets);
        }

        /*
         * ACK is sent even for duplicates.
         * This allows a sender that lost the ACK to recover.
         */
        send_control(sock, &client, client_len,
                     RUDP_TYPE_ACK, transfer_id, seq);

        if (received_packets == expected_packets) {
            printf("\n========================================\n");
            printf("TRANSFER COMPLETE\n");
            printf("Reconstructed message:\n\n");

            for (uint32_t i = 0; i < expected_packets; ++i) {
                fwrite(
                    packets[i].data,
                    1,
                    packets[i].len,
                    stdout
                );
            }

            printf("\n\n========================================\n");

            for (uint32_t i = 0; i < RUDP_MAX_PACKETS; ++i) {
                free(packets[i].data);
                packets[i].data = NULL;
                packets[i].len = 0;
                packets[i].received = 0;
            }

            active_transfer = 0;
            expected_packets = 0;
            received_packets = 0;
        }
    }

    for (uint32_t i = 0; i < RUDP_MAX_PACKETS; ++i)
        free(packets[i].data);

    close(sock);
    return EXIT_SUCCESS;
}
