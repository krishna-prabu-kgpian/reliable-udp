#include "ksocket.h"

// Helper function to send with retry
static int send_with_retry(int ktp_fd, const char* dest_ip, int dest_port, const char* data, int len) 
{
    while (1) 
    {
        int sent = k_sendto(ktp_fd, (char*)dest_ip, dest_port, (char*)data, len);
        if (sent >= 0) return sent;
        if (errno != ENOSPACE) 
        {
            perror("k_sendto failed");
            return -1;
        }
        usleep(50000);
    }
}

int main(int argc, char* argv[]) 
{
    if (argc < 5 || argc > 6) 
    {
        printf("Usage: %s <source_ip> <source_port> <destn_ip> <destn_port> [message_count]\n", argv[0]);
        return 1;
    }

    char source_ip[INET_ADDRSTRLEN];
    snprintf(source_ip, sizeof(source_ip), "%s", argv[1]);
    int source_port = atoi(argv[2]);
    char destn_ip[INET_ADDRSTRLEN];
    snprintf(destn_ip, sizeof(destn_ip), "%s", argv[3]);
    int destn_port = atoi(argv[4]);
    int message_count = (argc == 6) ? atoi(argv[5]) : 50;
    if (message_count <= 0) message_count = 50;

    // Create and bind socket
    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd == -1) 
    {
        perror("k_socket creation failed");
        return 1;
    }

    if (k_bind(ktp_fd, destn_ip, destn_port, source_ip, source_port) == -1) 
    {
        perror("k_bind failed");
        k_close(ktp_fd);
        return 1;
    }

    printf("Sender bound to %s:%d, ready to send to %s:%d\n", source_ip, source_port, destn_ip, destn_port);
    fflush(stdout);

    char data[MSG_SIZE];
    for (int i = 0; i < message_count; i++) // Send messages
    {
        snprintf(data, MSG_SIZE, "Message %d", i + 1);
        if (send_with_retry(ktp_fd, destn_ip, destn_port, data, (int)strlen(data) + 1) < 0) 
        {
            k_close(ktp_fd);
            return 1;
        }
        printf("Sent: %s\n", data);
        fflush(stdout);
    }

    // Send eof
    char eof[] = "#";
    if (send_with_retry(ktp_fd, destn_ip, destn_port, eof, (int)sizeof(eof)) < 0) 
    {
        k_close(ktp_fd);
        return 1;
    }
    printf("Sent EOF marker. Draining outstanding data...\n");
    fflush(stdout);

    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    printf("Connection closed.\n");
    return 0;
}
