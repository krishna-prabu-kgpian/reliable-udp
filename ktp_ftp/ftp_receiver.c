#include "../ktp_middleware/include/ksocket.h"
#include <stdint.h>

// Define FTP Payload
typedef struct __attribute__((packed)) 
{
    uint8_t pkt_type; // 0 = DATA, 1 = EOF 
    uint16_t payload_len;
    char payload[MSG_SIZE - 3];
} ftp_payload_t;

int main(int argc, char* argv[]) 
{
    if (argc < 5 || argc > 6) 
    {
        printf("Usage: %s <local_ip> <local_port> <src_ip> <src_port> [output_filepath]\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* src_ip = argv[3];
    int src_port = atoi(argv[4]);
    char* filepath = (argc == 6) ? argv[5] : "received_file.dat";

    // Create and bind socket
    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) 
    {
        perror("k_socket failed");
        return 1;
    }

    if (k_bind(ktp_fd, src_ip, src_port, local_ip, local_port) < 0) 
    {
        perror("k_bind failed");
        k_close(ktp_fd);
        return 1;
    }

    // Open file
    FILE* fp = fopen(filepath, "wb");
    if (!fp) 
    {
        perror("Failed to open output file");
        k_close(ktp_fd);
        return 1;
    }

    printf("FTP Receiver started. Listening for %s:%d. Saving to %s\n", src_ip, src_port, filepath);
    fflush(stdout);

    // Receive data of file
    ftp_payload_t ftp_pkt;
    size_t total = 0;
    while (1) 
    {
        int received = k_recvfrom(ktp_fd, (char*)&ftp_pkt, MSG_SIZE, src_ip, src_port);
        if (received > 0) 
        {
            if (received < 3) // Received too less data
            {
                fprintf(stderr, "Ignoring malformed FTP packet of %d bytes.\n", received);
                continue;
            }
            if (ftp_pkt.pkt_type == 1) // EOF
            {
                printf("EOF received. File transfer complete (%zu bytes).\n", total);
                break;
            }
            if (ftp_pkt.pkt_type == 0) 
            {
                if (ftp_pkt.payload_len > sizeof(ftp_pkt.payload) || ftp_pkt.payload_len > received - 3) 
                {
                    fprintf(stderr, "Ignoring malformed FTP DATA payload length %u.\n", ftp_pkt.payload_len);
                    continue;
                }
                if (fwrite(ftp_pkt.payload, 1, ftp_pkt.payload_len, fp) != ftp_pkt.payload_len) 
                {
                    perror("Failed while writing output file");
                    fclose(fp);
                    k_close(ktp_fd);
                    return 1;
                }
                total += ftp_pkt.payload_len;
            } 
            else 
            {
                fprintf(stderr, "Ignoring unknown FTP packet type %u.\n", ftp_pkt.pkt_type);
            }
        } 
        else if (errno == ENOMESSAGE) 
        {
            usleep(20000);
        } 
        else 
        {
            perror("k_recvfrom failed");
            fclose(fp);
            k_close(ktp_fd);
            return 1;
        }
    }

    fclose(fp);
    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    printf("FTP receiver closed cleanly.\n");
    return 0;
}