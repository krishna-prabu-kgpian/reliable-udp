#include "../ktp_middleware/include/ksocket.h"
#include <stdint.h>

// define FTP structure
typedef struct __attribute__((packed)) 
{
    uint8_t pkt_type; // 0 = DATA, 1 = EOF 
    uint16_t payload_len;
    char payload[MSG_SIZE - 3];
} ftp_payload_t;

// Helper to send with retry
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
    if (argc != 6) 
    {
        printf("Usage: %s <local_ip> <local_port> <dest_ip> <dest_port> <filepath>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* dest_ip = argv[3];
    int dest_port = atoi(argv[4]);
    char* filepath = argv[5];

    FILE* fp = fopen(filepath, "rb");
    if (!fp) 
    {
        perror("Failed to open file");
        return 1;
    }

    // Create socket and bind
    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) 
    {
        perror("k_socket failed");
        fclose(fp);
        return 1;
    }

    if (k_bind(ktp_fd, dest_ip, dest_port, local_ip, local_port) < 0) 
    {
        perror("k_bind failed");
        fclose(fp);
        k_close(ktp_fd);
        return 1;
    }

    printf("FTP Sender started. Sending %s to %s:%d\n", filepath, dest_ip, dest_port);
    fflush(stdout);

    // Read and send file
    ftp_payload_t ftp_pkt;
    size_t bytes_read;
    size_t total = 0;
    while ((bytes_read = fread(ftp_pkt.payload, 1, sizeof(ftp_pkt.payload), fp)) > 0) 
    {
        ftp_pkt.pkt_type = 0;
        ftp_pkt.payload_len = (uint16_t)bytes_read;
        if (send_with_retry(ktp_fd, dest_ip, dest_port, (char*)&ftp_pkt, (int)(3 + bytes_read)) < 0) 
        {
            fclose(fp);
            k_close(ktp_fd);
            return 1;
        }
        total += bytes_read;
    }

    if (ferror(fp)) 
    {
        perror("Failed while reading input file");
        fclose(fp);
        k_close(ktp_fd);
        return 1;
    }

    memset(&ftp_pkt, 0, sizeof(ftp_pkt));
    ftp_pkt.pkt_type = 1;
    ftp_pkt.payload_len = 0;
    if (send_with_retry(ktp_fd, dest_ip, dest_port, (char*)&ftp_pkt, 3) < 0) 
    {
        fclose(fp);
        k_close(ktp_fd);
        return 1;
    }

    printf("Queued %zu bytes and EOF. Draining transport...\n", total);
    fflush(stdout);

    fclose(fp);
    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    printf("FTP sender closed cleanly.\n");
    return 0;
}