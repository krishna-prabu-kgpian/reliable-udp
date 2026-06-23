#include "ksocket.h"

int main(int argc, char* argv[]) {
    if (argc < 5) {
        printf("Usage: ./test_receiver <source_ip> <source_port> <destn_ip> <destn_port>\n");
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

    printf("Receiver bound to %s:%d, listening for %s:%d\n", source_ip, source_port, destn_ip, destn_port);

    char data[MSG_SIZE];
    while (1) {
        int r = k_recvfrom(ktp_fd, data, MSG_SIZE, destn_ip, destn_port);
        if (r > 0) {
            if (data[0] == '#') {
                printf("Received EOF marker. Exiting...\n");
                break;
            }
            printf("Received data (size %d): %s\n", r, data);
        } else {
            // Buffer empty or wait
            usleep(100000);
        }
    }

    k_close(ktp_fd);
    printf("Connection closed.\n");
    return 0;
}
