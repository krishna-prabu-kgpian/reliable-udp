#include "../ktp_middleware/include/ksocket.h"

#define MAX_BUFFER 500

static int send_resp(int fd, char* rip, int rport, const char* msg) 
{
    while (1) 
    {
        int sent = k_sendto(fd, rip, rport, (char*)msg, (int)strlen(msg) + 1);
        if (sent >= 0) return sent;
        if (errno != ENOSPACE) 
        {
            perror("k_sendto failed");
            return -1;
        }
        usleep(50000);
    }
}

typedef enum 
{
    STATE_INIT,
    STATE_HELO,
    STATE_MAIL,
    STATE_RCPT,
    STATE_DATA,
    STATE_QUIT
} smtp_state_t;

int main(int argc, char* argv[]) 
{
    if (argc != 5) 
    {
        printf("Usage: %s <local_ip> <local_port> <client_ip> <client_port>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* client_ip = argv[3];
    int client_port = atoi(argv[4]);

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) 
    {
        perror("k_socket failed");
        return 1;
    }
    if (k_bind(ktp_fd, client_ip, client_port, local_ip, local_port) < 0) 
    {
        perror("Bind failed");
        k_close(ktp_fd);
        return 1;
    }

    printf("SMTP Server listening for KTP connection from %s:%d\n", client_ip, client_port);
    fflush(stdout);

    smtp_state_t state = STATE_INIT;
    char mail_from[100] = {0};
    char rcpt_to[100] = {0};
    FILE* current_mail_fp = NULL;
    char buffer[MAX_BUFFER];

    while (state != STATE_QUIT) 
    {
        int r = k_recvfrom(ktp_fd, buffer, MAX_BUFFER, client_ip, client_port);
        if (r > 0) 
        {
            buffer[MAX_BUFFER - 1] = '\0';

            if (state == STATE_DATA) 
            {
                if (strcmp(buffer, ".") == 0) 
                {
                    if (current_mail_fp) 
                    {
                        fclose(current_mail_fp);
                        current_mail_fp = NULL;
                    }
                    if (send_resp(ktp_fd, client_ip, client_port, "250 Message accepted for delivery") < 0) break;
                    state = STATE_HELO;
                    printf("[SERVER] Finished receiving DATA for %s\n", rcpt_to);
                    fflush(stdout);
                } 
                else if (current_mail_fp) 
                {
                    fprintf(current_mail_fp, "%s", buffer);
                    size_t len = strlen(buffer);
                    if (len == 0 || buffer[len - 1] != '\n') fprintf(current_mail_fp, "\n");
                    fflush(current_mail_fp);
                }
                continue;
            }

            printf("C: %s\n", buffer);
            fflush(stdout);

            if (strncmp(buffer, "HELO", 4) == 0) 
            {
                if (send_resp(ktp_fd, client_ip, client_port, "250 Hello, pleased to meet you") < 0) break;
                state = STATE_HELO;
            } else if (strncmp(buffer, "MAIL FROM:", 10) == 0) 
            {
                if (state < STATE_HELO) 
                {
                    send_resp(ktp_fd, client_ip, client_port, "503 Send HELO first");
                    continue;
                }
                sscanf(buffer, "MAIL FROM:<%99[^>]>", mail_from);
                if (send_resp(ktp_fd, client_ip, client_port, "250 Sender OK") < 0) break;
                state = STATE_MAIL;
            } 
            else if (strncmp(buffer, "RCPT TO:", 8) == 0) 
            {
                if (state < STATE_MAIL) 
                {
                    send_resp(ktp_fd, client_ip, client_port, "503 Need MAIL FROM first");
                    continue;
                }
                sscanf(buffer, "RCPT TO:<%99[^>]>", rcpt_to);
                if (send_resp(ktp_fd, client_ip, client_port, "250 Recipient OK") < 0) break;
                state = STATE_RCPT;
            } 
            else if (strncmp(buffer, "DATA", 4) == 0) 
            {
                if (state < STATE_RCPT) 
                {
                    send_resp(ktp_fd, client_ip, client_port, "503 Need RCPT TO first");
                    continue;
                }
                if (send_resp(ktp_fd, client_ip, client_port, "354 Enter mail, end with \".\" on a line by itself") < 0) break;
                char filepath[180];
                snprintf(filepath, sizeof(filepath), "mailbox_%s.txt", rcpt_to);
                current_mail_fp = fopen(filepath, "a");
                if (!current_mail_fp) 
                {
                    perror("Failed to open mailbox");
                    send_resp(ktp_fd, client_ip, client_port, "451 Local mailbox error");
                    state = STATE_HELO;
                    continue;
                }
                fprintf(current_mail_fp, "--- New Mail from %s ---\n", mail_from);
                state = STATE_DATA;
            } 
            else if (strncmp(buffer, "QUIT", 4) == 0) 
            {
                send_resp(ktp_fd, client_ip, client_port, "221 Closing connection");
                state = STATE_QUIT;
            } 
            else if (strncmp(buffer, "RETR ", 5) == 0) 
            {
                char req_user[100] = {0};
                sscanf(buffer, "RETR %99s", req_user);
                char filepath[180];
                snprintf(filepath, sizeof(filepath), "mailbox_%s.txt", req_user);
                FILE* fp = fopen(filepath, "r");
                if (!fp) 
                {
                    send_resp(ktp_fd, client_ip, client_port, "550 No mail found");
                } 
                else 
                {
                    send_resp(ktp_fd, client_ip, client_port, "250 Mail follows");
                    char line[MAX_BUFFER];
                    while (fgets(line, sizeof(line), fp)) 
                    {
                        if (send_resp(ktp_fd, client_ip, client_port, line) < 0) break;
                    }
                    send_resp(ktp_fd, client_ip, client_port, ".");
                    fclose(fp);
                    remove(filepath);
                }
            } 
            else 
            {
                send_resp(ktp_fd, client_ip, client_port, "500 Command unrecognized");
            }
        } 
        else if (errno == ENOMESSAGE) 
        {
            usleep(20000);
        } 
        else 
        {
            perror("k_recvfrom failed");
            break;
        }
    }

    if (current_mail_fp) fclose(current_mail_fp);
    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    printf("SMTP Server connection closed gracefully.\n");
    return 0;
}
