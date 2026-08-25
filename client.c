#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/select.h>

#include "protocol.h"

#define RUDP_TIMEOUT_MS 300
#define RUDP_MAX_RETRIES 10

typedef struct {
    uint32_t seq;
    uint16_t len;
    int acknowledged;
    int retries;
} send_packet_t;

static uint32_t generate_transfer_id(void) {
    return (uint32_t)time(NULL) ^ (uint32_t)getpid();
}

static int send_packet(
    int sock,
    struct sockaddr_in *server,
    const uint8_t *data,
    uint16_t len,
    uint32_t transfer_id,
    uint32_t seq,
    uint32_t total
) {
    uint8_t buffer[sizeof(rudp_header_t) + RUDP_MAX_DATA];

    rudp_header_t h = {0};

    h.magic = rudp_hton32(RUDP_MAGIC);
    h.version = RUDP_VERSION;
    h.type = RUDP_TYPE_DATA;
    h.payload_len = htons(len);
    h.transfer_id = rudp_hton32(transfer_id);
    h.seq = rudp_hton32(seq);
    h.total_packets = rudp_hton32(total);
    h.crc32 = rudp_hton32(rudp_crc32(data, len));

    memcpy(buffer, &h, sizeof(h));
    memcpy(buffer + sizeof(h), data, len);

    ssize_t packet_size = sizeof(h) + len;

    return sendto(
        sock,
        buffer,
        packet_size,
        0,
        (struct sockaddr *)server,
        sizeof(*server)
    );
}

static int wait_for_response(
    int sock,
    uint32_t transfer_id,
    uint32_t *type,
    uint32_t *seq
) {
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(sock, &readfds);

    struct timeval timeout;
    timeout.tv_sec = RUDP_TIMEOUT_MS / 1000;
    timeout.tv_usec = (RUDP_TIMEOUT_MS % 1000) * 1000;

    int result = select(sock + 1, &readfds, NULL, NULL, &timeout);

    if (result < 0) {
        if (errno == EINTR)
            return 0;

        return -1;
    }

    if (result == 0)
        return 0;

    rudp_header_t h;
    ssize_t n = recvfrom(sock, &h, sizeof(h), 0, NULL, NULL);

    if (n != sizeof(h))
        return 0;

    if (rudp_ntoh32(h.magic) != RUDP_MAGIC ||
        h.version != RUDP_VERSION)
        return 0;

    if (rudp_ntoh32(h.transfer_id) != transfer_id)
        return 0;

    *type = h.type;
    *seq = rudp_ntoh32(h.seq);

    return 1;
}

int main(int argc, char **argv) {
    const char *message =
        argc > 1
            ? argv[1]
            : "Mensagem enviada usando UDP confiavel em C.";

    size_t message_len = strlen(message);

    if (message_len == 0 ||
        message_len > RUDP_MAX_MESSAGE) {
        fprintf(stderr, "Message too large.\n");
        return EXIT_FAILURE;
    }

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        perror("socket");
        return EXIT_FAILURE;
    }

    struct sockaddr_in server = {0};
    server.sin_family = AF_INET;
    server.sin_port = htons(RUDP_PORT);

    if (inet_pton(AF_INET, "127.0.0.1", &server.sin_addr) != 1) {
        fprintf(stderr, "Invalid server address\n");
        close(sock);
        return EXIT_FAILURE;
    }

    uint32_t total_packets =
        (message_len + RUDP_MAX_DATA - 1) / RUDP_MAX_DATA;

    if (total_packets == 0 || total_packets > RUDP_MAX_PACKETS) {
        fprintf(stderr, "Too many packets.\n");
        close(sock);
        return EXIT_FAILURE;
    }

    uint32_t transfer_id = generate_transfer_id();

    send_packet_t *packets =
        calloc(total_packets, sizeof(send_packet_t));

    if (!packets) {
        perror("calloc");
        close(sock);
        return EXIT_FAILURE;
    }

    for (uint32_t i = 0; i < total_packets; ++i) {
        size_t offset = i * RUDP_MAX_DATA;
        size_t remaining = message_len - offset;

        packets[i].seq = i;
        packets[i].len =
            (uint16_t)(remaining > RUDP_MAX_DATA
                ? RUDP_MAX_DATA
                : remaining);
    }

    printf("Sending %zu bytes in %u packets...\n",
           message_len, total_packets);

    uint32_t acknowledged = 0;

    while (acknowledged < total_packets) {
        for (uint32_t i = 0; i < total_packets; ++i) {
            if (packets[i].acknowledged)
                continue;

            size_t offset = i * RUDP_MAX_DATA;

            if (packets[i].retries >= RUDP_MAX_RETRIES) {
                fprintf(stderr,
                        "Packet %u exceeded retry limit.\n",
                        i);
                free(packets);
                close(sock);
                return EXIT_FAILURE;
            }

            if (send_packet(
                    sock,
                    &server,
                    (const uint8_t *)message + offset,
                    packets[i].len,
                    transfer_id,
                    packets[i].seq,
                    total_packets
                ) < 0) {
                perror("sendto");
                free(packets);
                close(sock);
                return EXIT_FAILURE;
            }

            packets[i].retries++;

            printf("Sent packet %u/%u (attempt %d)\n",
                   i + 1,
                   total_packets,
                   packets[i].retries);
        }

        /*
         * Collect ACKs/NACKs until the timeout.
         * A NACK simply makes that packet eligible for another send.
         */
        while (1) {
            uint32_t type;
            uint32_t seq;

            int result =
                wait_for_response(
                    sock,
                    transfer_id,
                    &type,
                    &seq
                );

            if (result < 0) {
                perror("select/recv");
                free(packets);
                close(sock);
                return EXIT_FAILURE;
            }

            if (result == 0)
                break;

            if (seq >= total_packets)
                continue;

            if (type == RUDP_TYPE_ACK) {
                if (!packets[seq].acknowledged) {
                    packets[seq].acknowledged = 1;
                    acknowledged++;

                    printf("ACK %u/%u\n",
                           acknowledged,
                           total_packets);
                }
            } else if (type == RUDP_TYPE_NACK) {
                /*
                 * Send this packet immediately again.
                 */
                size_t offset = seq * RUDP_MAX_DATA;

                if (packets[seq].retries >= RUDP_MAX_RETRIES) {
                    fprintf(stderr,
                            "Packet %u exceeded retry limit.\n",
                            seq);
                    free(packets);
                    close(sock);
                    return EXIT_FAILURE;
                }

                send_packet(
                    sock,
                    &server,
                    (const uint8_t *)message + offset,
                    packets[seq].len,
                    transfer_id,
                    seq,
                    total_packets
                );

                packets[seq].retries++;

                printf("NACK %u -> retransmitting\n", seq);
            }
        }

        /*
         * If the timeout happened while some ACKs were missing,
         * the next iteration retransmits only unacknowledged packets.
         */
    }

    /*
     * All packets have been acknowledged.
     * Send FIN as an explicit completion signal.
     */
    rudp_header_t fin = {0};

    fin.magic = rudp_hton32(RUDP_MAGIC);
    fin.version = RUDP_VERSION;
    fin.type = RUDP_TYPE_FIN;
    fin.transfer_id = rudp_hton32(transfer_id);

    sendto(
        sock,
        &fin,
        sizeof(fin),
        0,
        (struct sockaddr *)&server,
        sizeof(server)
    );

    printf("Transfer completed successfully.\n");

    free(packets);
    close(sock);

    return EXIT_SUCCESS;
}
