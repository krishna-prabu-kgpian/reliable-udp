#include "ksocket.h"

int main(int argc, char* argv[]) 
{
    if (argc < 5 || argc > 6) 
    {
        printf("Usage: %s <source_ip> <source_port> <destn_ip> <destn_port> [idle_timeout_sec]\n", argv[0]);
        return 1;
    }

    char source_ip[INET_ADDRSTRLEN];
    snprintf(source_ip, sizeof(source_ip), "%s", argv[1]);
    int source_port = atoi(argv[2]);
    char destn_ip[INET_ADDRSTRLEN];
    snprintf(destn_ip, sizeof(destn_ip), "%s", argv[3]);
    int destn_port = atoi(argv[4]);
    int idle_timeout_sec = (argc == 6) ? atoi(argv[5]) : 120;

    // Instantiate socket
    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd == -1) 
    {
        perror("k_socket creation failed");
        return 1;
    }

    // Bind socket
    if (k_bind(ktp_fd, destn_ip, destn_port, source_ip, source_port) == -1) 
    {
        perror("k_bind failed");
        k_close(ktp_fd);
        return 1;
    }

    printf("Receiver bound to %s:%d, listening for %s:%d\n", source_ip, source_port, destn_ip, destn_port);
    fflush(stdout);

    char data[MSG_SIZE];
    int received_count = 0;
    time_t last_progress = time(NULL);

    while (1) // Keep receiving till EOF
    {
        int r = k_recvfrom(ktp_fd, data, MSG_SIZE, destn_ip, destn_port);
        if (r > 0) 
        {
            last_progress = time(NULL);
            if (data[0] == '#') 
            {
                printf("Received EOF marker after %d data messages. Exiting...\n", received_count);
                break;
            }
            received_count++;
            printf("Received data (size %d): %s\n", r, data);
            fflush(stdout);
        } 
        else if (errno == ENOMESSAGE) 
        {
            if (idle_timeout_sec > 0 && (int)(time(NULL) - last_progress) > idle_timeout_sec) // Check timeout
            {
                fprintf(stderr, "Timed out waiting for more data after %d messages.\n", received_count);
                k_close(ktp_fd);
                return 1;
            }
            usleep(100000);
        } 
        else 
        {
            perror("k_recvfrom failed");
            k_close(ktp_fd);
            return 1;
        }
    }

    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    printf("Connection closed.\n");
    return 0;
}
