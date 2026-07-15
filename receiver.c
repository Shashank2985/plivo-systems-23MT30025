/* BASELINE RECEIVER (C) — modified.
 *
 * Ports (all 127.0.0.1):
 *   bind 47002  <- media from your sender, via the hostile relay
 *   send 47020  -> harness player. MUST be: 4-byte big-endian seq +
 *                  160-byte payload. Frame i counts only if it arrives
 *                  BEFORE its deadline t0 + DELAY_MS + i*20ms.
 *   send 47003  -> feedback to your sender, via the relay (optional)
 */
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <stdlib.h>
#include <sys/select.h>
#include <sys/time.h>

#define HISTORY_SIZE 65536
#define PAYLOAD_BYTES 160

unsigned char rx_payloads[HISTORY_SIZE][PAYLOAD_BYTES];
int rx_valid[HISTORY_SIZE] = {0};
int rx_sent_to_player[HISTORY_SIZE] = {0};

unsigned char parity_payloads[HISTORY_SIZE][PAYLOAD_BYTES];
int parity_valid[HISTORY_SIZE] = {0};
int parity_block_size[HISTORY_SIZE] = {0};

double last_nack_time[HISTORY_SIZE] = {0};
double min_observed_delay = 1.0;

double get_time_sec(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec + tv.tv_usec / 1000000.0;
}

void try_fec_decode(uint16_t seq_start, uint8_t block_size, int player_fd, struct sockaddr_in *player_addr) {
    if (block_size != 2) return;
    uint16_t s0 = seq_start;
    uint16_t s1 = (uint16_t)(seq_start + 1);

    if (rx_valid[s0] && rx_valid[s1]) return;

    if (parity_valid[s0]) {
        if (rx_valid[s0] && !rx_valid[s1]) {
            // Reconstruct s1
            for (int j = 0; j < PAYLOAD_BYTES; j++) {
                rx_payloads[s1][j] = parity_payloads[s0][j] ^ rx_payloads[s0][j];
            }
            rx_valid[s1] = 1;
            // Send s1 to player
            if (!rx_sent_to_player[s1]) {
                unsigned char out_buf[2048];
                uint32_t seq32 = s1;
                uint32_t net_seq32 = htonl(seq32);
                memcpy(out_buf, &net_seq32, 4);
                memcpy(out_buf + 4, rx_payloads[s1], PAYLOAD_BYTES);
                sendto(player_fd, out_buf, 4 + PAYLOAD_BYTES, 0,
                       (struct sockaddr *)player_addr, sizeof(*player_addr));
                rx_sent_to_player[s1] = 1;
            }
        } else if (!rx_valid[s0] && rx_valid[s1]) {
            // Reconstruct s0
            for (int j = 0; j < PAYLOAD_BYTES; j++) {
                rx_payloads[s0][j] = parity_payloads[s0][j] ^ rx_payloads[s1][j];
            }
            rx_valid[s0] = 1;
            // Send s0 to player
            if (!rx_sent_to_player[s0]) {
                unsigned char out_buf[2048];
                uint32_t seq32 = s0;
                uint32_t net_seq32 = htonl(seq32);
                memcpy(out_buf, &net_seq32, 4);
                memcpy(out_buf + 4, rx_payloads[s0], PAYLOAD_BYTES);
                sendto(player_fd, out_buf, 4 + PAYLOAD_BYTES, 0,
                       (struct sockaddr *)player_addr, sizeof(*player_addr));
                rx_sent_to_player[s0] = 1;
            }
        }
    }
}

int main(void) {
    char *t0_str = getenv("T0");
    char *delay_ms_str = getenv("DELAY_MS");
    char *duration_s_str = getenv("DURATION_S");
    double t0 = t0_str ? atof(t0_str) : 0.0;
    double delay_ms = delay_ms_str ? atof(delay_ms_str) : 60.0;
    double duration_s = duration_s_str ? atof(duration_s_str) : 30.0;
    int total_frames = (int)(duration_s * 1000.0 / 20.0);

    // Bind 47002 to receive from sender (via relay)
    int in_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in in_addr = {0};
    in_addr.sin_family = AF_INET;
    in_addr.sin_port = htons(47002);
    in_addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    if (bind(in_fd, (struct sockaddr *)&in_addr, sizeof in_addr) < 0) {
        perror("bind 47002");
        return 1;
    }

    // Target socket addresses
    struct sockaddr_in player_addr = {0};
    player_addr.sin_family = AF_INET;
    player_addr.sin_port = htons(47020);
    player_addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    struct sockaddr_in relay_fb_addr = {0};
    relay_fb_addr.sin_family = AF_INET;
    relay_fb_addr.sin_port = htons(47003);
    relay_fb_addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    unsigned char in_buf[2048];
    unsigned char out_buf[2048];

    // Initialize last_nack_time to 0
    for (int i = 0; i < HISTORY_SIZE; i++) {
        last_nack_time[i] = 0.0;
    }

    for (;;) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(in_fd, &readfds);

        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 5000; // 5ms timeout for select

        int activity = select(in_fd + 1, &readfds, NULL, NULL, &tv);
        double now = get_time_sec();

        if (activity > 0 && FD_ISSET(in_fd, &readfds)) {
            ssize_t n = recvfrom(in_fd, in_buf, sizeof in_buf, 0, NULL, NULL);
            if (n > 0) {
                uint8_t type = in_buf[0];
                if (type == 0 || type == 2) {
                    // Media or Retransmitted packet
                    if (n >= 3 + PAYLOAD_BYTES) {
                        uint16_t net_seq;
                        memcpy(&net_seq, in_buf + 1, 2);
                        uint16_t seq16 = ntohs(net_seq);

                        double delay = now - (t0 + seq16 * 0.02);
                        if (delay > 0.0 && delay < min_observed_delay) {
                            min_observed_delay = delay;
                        }

                        if (!rx_valid[seq16]) {
                            memcpy(rx_payloads[seq16], in_buf + 3, PAYLOAD_BYTES);
                            rx_valid[seq16] = 1;

                            // Send to player
                            if (!rx_sent_to_player[seq16]) {
                                uint32_t seq32 = seq16;
                                uint32_t net_seq32 = htonl(seq32);
                                memcpy(out_buf, &net_seq32, 4);
                                memcpy(out_buf + 4, rx_payloads[seq16], PAYLOAD_BYTES);
                                sendto(in_fd, out_buf, 4 + PAYLOAD_BYTES, 0,
                                       (struct sockaddr *)&player_addr, sizeof player_addr);
                                rx_sent_to_player[seq16] = 1;
                            }

                            // Trigger FEC decoding
                            uint16_t seq_start = (seq16 % 2 == 0) ? seq16 : (uint16_t)(seq16 - 1);
                            try_fec_decode(seq_start, 2, in_fd, &player_addr);
                        }
                    }
                } else if (type == 1) {
                    // FEC Parity packet
                    if (n >= 4 + PAYLOAD_BYTES) {
                        uint16_t net_start_seq;
                        memcpy(&net_start_seq, in_buf + 1, 2);
                        uint16_t seq_start = ntohs(net_start_seq);
                        uint8_t block_size = in_buf[3];

                        if (!parity_valid[seq_start]) {
                            memcpy(parity_payloads[seq_start], in_buf + 4, PAYLOAD_BYTES);
                            parity_valid[seq_start] = 1;
                            parity_block_size[seq_start] = block_size;

                            // Trigger FEC decoding
                            try_fec_decode(seq_start, block_size, in_fd, &player_addr);
                        }
                    }
                }
            }
        }

        // Periodic NACK check
        now = get_time_sec();
        double current_min_delay = (min_observed_delay == 1.0) ? 0.015 : min_observed_delay;
        double nack_threshold_sec = current_min_delay + (delay_ms / 1000.0) * 0.38;

        for (int i = 0; i < total_frames; i++) {
            uint16_t seq16 = (uint16_t)(i & 0xFFFF);
            if (rx_valid[seq16]) continue;

            double t_sent = t0 + i * 0.02;
            double deadline = t0 + (delay_ms / 1000.0) + i * 0.02;

            if (now > t_sent + nack_threshold_sec && now < deadline - 0.005) {
                if (now - last_nack_time[seq16] > 0.020) { // 20ms rate limit per frame
                    // Send NACK packet (Type 3)
                    unsigned char nack_pkt[3];
                    nack_pkt[0] = 3;
                    uint16_t net_seq = htons(seq16);
                    memcpy(nack_pkt + 1, &net_seq, 2);
                    sendto(in_fd, nack_pkt, 3, 0,
                           (struct sockaddr *)&relay_fb_addr, sizeof relay_fb_addr);
                    last_nack_time[seq16] = now;
                }
            }
        }
    }

    return 0;
}
