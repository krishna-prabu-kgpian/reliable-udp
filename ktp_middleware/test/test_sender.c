#include "ksocket.h"

int main(int argc, char* argv[]) {
    if (argc < 5) {
        printf("Usage: ./test_sender <source_ip> <source_port> <destn_ip> <destn_port>\n");
        return 0;
    }
    char source_ip[INET_ADDRSTRLEN];
    strcpy(source_ip, argv[1]);
    int source_port = atoi(argv[2]);
    char destn_ip[INET_ADDRSTRLEN];
    strcpy(destn_ip, argv[3]);
    int destn_port = atoi(argv[4]);

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd == -1) {
        perror("k_socket creation failed");
        return -1;
    }

    if (k_bind(ktp_fd, destn_ip, destn_port, source_ip, source_port) == -1) {
        perror("k_bind failed");
        return -1;
    }

    printf("Sender bound to %s:%d, ready to send to %s:%d\n", source_ip, source_port, destn_ip, destn_port);

    char data[MSG_SIZE];
    for (int i = 0; i < 50; i++) {
        snprintf(data, MSG_SIZE, "Message %d", i+1);
        int s = -1;
        while (s < 0) {
            s = k_sendto(ktp_fd, destn_ip, destn_port, data, strlen(data) + 1);
            if (s < 0) {
                // Buffer full, wait a bit
                usleep(50000);
            }
        }
        printf("Sent: %s\n", data);
    }

    // Send EOF
    data[0] = '#';
    data[1] = '\0';
    int s = -1;
    while (s < 0) {
        s = k_sendto(ktp_fd, destn_ip, destn_port, data, 2);
    }
    printf("Sent EOF marker.\n");

    sleep(5); // Wait for potential ACKs before closing
    k_close(ktp_fd);
    printf("Connection closed.\n");
    return 0;
}
