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
    if (argc != 6) {
        printf("Usage: %s <local_ip> <local_port> <dest_ip> <dest_port> <filepath>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* dest_ip = argv[3];
    int dest_port = atoi(argv[4]);
    char* filepath = argv[5];

    FILE* fp = fopen(filepath, "rb");
    if (!fp) {
        perror("Failed to open file");
        return 1;
    }

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) {
        perror("k_socket failed");
        return 1;
    }

    if (k_bind(ktp_fd, dest_ip, dest_port, local_ip, local_port) < 0) {
        perror("k_bind failed");
        return 1;
    }

    printf("FTP Sender started. Connected to %s:%d\n", dest_ip, dest_port);

    char file_buffer[MSG_SIZE - 3];
    size_t bytes_read;
    ftp_payload_t ftp_pkt;

    while ((bytes_read = fread(file_buffer, 1, sizeof(file_buffer), fp)) > 0) {
        ftp_pkt.pkt_type = 0;
        ftp_pkt.payload_len = bytes_read;
        memcpy(ftp_pkt.payload, file_buffer, bytes_read);

        int sent = -1;
        while (sent < 0) {
            sent = k_sendto(ktp_fd, dest_ip, dest_port, (char*)&ftp_pkt, 3 + bytes_read);
            if (sent < 0) {
                usleep(50000); // Wait 50ms for buffer space
            }
        }
    }

    // Send the EOF packet to seamlessly conclude the file transfer
    ftp_pkt.pkt_type = 1;
    ftp_pkt.payload_len = 0;
    int sent = -1;
    while (sent < 0) {
        sent = k_sendto(ktp_fd, dest_ip, dest_port, (char*)&ftp_pkt, 3);
        if (sent < 0) {
            usleep(50000);
        }
    }

    printf("File transmission complete. Waiting a few seconds for ACKs...\n");
    sleep(5);

    k_close(ktp_fd);
    fclose(fp);
    return 0;
}
