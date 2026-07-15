/* BASELINE SENDER (C) — modified.
 *
 * Ports (all 127.0.0.1):
 *   bind 47010  <- harness source delivers frame i here at t0 + i*20ms
 *                  (format: 4-byte big-endian seq + 160-byte payload)
 *   send 47001  -> relay uplink toward the receiver (YOUR wire format)
 *   bind 47004  <- feedback from your receiver, via the relay (optional)
 *
 * build: make        run: python3 run.py --delay_ms 60
 */
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/select.h>

#define HISTORY_SIZE 65536
#define PAYLOAD_BYTES 160
#define FEC_K 2

unsigned char history[HISTORY_SIZE][PAYLOAD_BYTES];
int history_valid[HISTORY_SIZE] = {0};

int main(void) {
    // Port 47010: Bind to receive from harness source
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47010);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47010");
        return 1;
    }

    // Port 47004: Bind to receive feedback from receiver (via relay)
    int fb_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in fb_addr = {0};
    fb_addr.sin_family = AF_INET;
    fb_addr.sin_port = htons(47004);
    fb_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(fb_fd, (struct sockaddr *)&fb_addr, sizeof fb_addr) < 0) {
        perror("bind 47004");
        return 1;
    }

    // Port 47001: Socket to send to relay
    int out_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in relay = {0};
    relay.sin_family = AF_INET;
    relay.sin_port = htons(47001);
    relay.sin_addr.s_addr = inet_addr("127.0.0.1");

    unsigned char in_buf[2048];
    unsigned char out_buf[2048];
    unsigned char fec_xor[PAYLOAD_BYTES];
    int fec_count = 0;
    uint16_t fec_start_seq = 0;

    for (;;) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(in_fd, &readfds);
        FD_SET(fb_fd, &readfds);
        int max_fd = (in_fd > fb_fd) ? in_fd : fb_fd;

        int activity = select(max_fd + 1, &readfds, NULL, NULL, NULL);
        if (activity < 0) {
            perror("select");
            continue;
        }

        // 1. Frame from harness source
        if (FD_ISSET(in_fd, &readfds)) {
            ssize_t n = recvfrom(in_fd, in_buf, sizeof in_buf, 0, NULL, NULL);
            if (n >= 164) {
                // Parse 4-byte big-endian seq
                uint32_t seq32;
                memcpy(&seq32, in_buf, 4);
                uint32_t seq = ntohl(seq32);
                uint16_t seq16 = (uint16_t)(seq & 0xFFFF);

                // Store in history
                memcpy(history[seq16], in_buf + 4, PAYLOAD_BYTES);
                history_valid[seq16] = 1;

                // Send Media Packet (Type 0)
                out_buf[0] = 0; // Type 0
                uint16_t net_seq = htons(seq16);
                memcpy(out_buf + 1, &net_seq, 2);
                memcpy(out_buf + 3, in_buf + 4, PAYLOAD_BYTES);
                sendto(out_fd, out_buf, 3 + PAYLOAD_BYTES, 0,
                       (struct sockaddr *)&relay, sizeof relay);

                // FEC calculation
                if (fec_count == 0) {
                    fec_start_seq = seq16;
                    memcpy(fec_xor, in_buf + 4, PAYLOAD_BYTES);
                    fec_count = 1;
                } else {
                    for (int j = 0; j < PAYLOAD_BYTES; j++) {
                        fec_xor[j] ^= in_buf[4 + j];
                    }
                    fec_count++;
                }

                if (fec_count == FEC_K) {
                    // Send FEC Parity Packet (Type 1)
                    out_buf[0] = 1; // Type 1
                    uint16_t net_start_seq = htons(fec_start_seq);
                    memcpy(out_buf + 1, &net_start_seq, 2);
                    out_buf[3] = (unsigned char)FEC_K;
                    memcpy(out_buf + 4, fec_xor, PAYLOAD_BYTES);
                    sendto(out_fd, out_buf, 4 + PAYLOAD_BYTES, 0,
                           (struct sockaddr *)&relay, sizeof relay);
                    fec_count = 0;
                }
            }
        }

        // 2. Feedback (NACK) from receiver
        if (FD_ISSET(fb_fd, &readfds)) {
            ssize_t n = recvfrom(fb_fd, in_buf, sizeof in_buf, 0, NULL, NULL);
            if (n == 3 && in_buf[0] == 3) {
                uint16_t net_seq;
                memcpy(&net_seq, in_buf + 1, 2);
                uint16_t seq16 = ntohs(net_seq);

                if (history_valid[seq16]) {
                    // Send Retransmission Packet (Type 2)
                    out_buf[0] = 2; // Type 2
                    memcpy(out_buf + 1, &net_seq, 2);
                    memcpy(out_buf + 3, history[seq16], PAYLOAD_BYTES);
                    sendto(out_fd, out_buf, 3 + PAYLOAD_BYTES, 0,
                           (struct sockaddr *)&relay, sizeof relay);
                }
            }
        }
    }

    return 0;
}
