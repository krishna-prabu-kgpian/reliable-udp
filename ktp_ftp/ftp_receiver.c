#include "../ktp_middleware/include/ksocket.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>

// Application-layer overlay definition
typedef struct __attribute__((packed)) {
    uint8_t pkt_type; // 0 = DATA, 1 = EOF
    uint16_t payload_len;
    char payload[MSG_SIZE - 3];
} ftp_payload_t;

int main(int argc, char* argv[]) {
    if (argc < 5 || argc > 6) {
        printf("Usage: %s <local_ip> <local_port> <src_ip> <src_port> [output_filepath]\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* src_ip = argv[3];
    int src_port = atoi(argv[4]);
    char* filepath = (argc == 6) ? argv[5] : "received_file.dat";

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) {
        perror("k_socket failed");
        return 1;
    }

    if (k_bind(ktp_fd, src_ip, src_port, local_ip, local_port) < 0) {
        perror("k_bind failed");
        return 1;
    }

    FILE* fp = fopen(filepath, "wb");
    if (!fp) {
        perror("Failed to open output file");
        return 1;
    }

    printf("FTP Receiver started. Listening for %s:%d. Saving to %s\n", src_ip, src_port, filepath);

    ftp_payload_t ftp_pkt;
    while (1) {
        int received = k_recvfrom(ktp_fd, (char*)&ftp_pkt, MSG_SIZE, src_ip, src_port);
        if (received > 0) {
            // Verify if its an EOF packet
            if (ftp_pkt.pkt_type == 1) {
                printf("EOF received. File transfer complete.\n");
                break;
            } else if (ftp_pkt.pkt_type == 0) {
                // Legitimate Data Packet
                fwrite(ftp_pkt.payload, 1, ftp_pkt.payload_len, fp);
            }
        } else {
            // Wait slightly so we don't hog CPU indefinitely on empty buffer
            usleep(20000); 
        }
    }

    k_close(ktp_fd);
    fclose(fp);
    return 0;
}
