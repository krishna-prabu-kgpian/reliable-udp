#include "../ktp_middleware/include/ksocket.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_BUFFER 500

typedef enum {
    STATE_INIT,
    STATE_HELO,
    STATE_MAIL,
    STATE_RCPT,
    STATE_DATA,
    STATE_QUIT
} smtp_state_t;

void send_resp(int fd, char* rip, int rport, const char* msg) {
    int sent = -1;
    while (sent < 0) {
        sent = k_sendto(fd, rip, rport, (char*)msg, strlen(msg) + 1);
        if (sent < 0) usleep(50000);
    }
}

int main(int argc, char* argv[]) {
    // We add relay capabilities optionally, but strictly listen on local mapping
    if (argc < 5) {
        printf("Usage: %s <local_ip> <local_port> <client_ip> <client_port>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* client_ip = argv[3];
    int client_port = atoi(argv[4]);

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (k_bind(ktp_fd, client_ip, client_port, local_ip, local_port) < 0) {
        perror("Bind failed");
        return 1;
    }

    printf("SMTP Server listening for KTP connection from %s:%d\n", client_ip, client_port);

    smtp_state_t state = STATE_INIT;
    char mail_from[100] = {0};
    char rcpt_to[100] = {0};
    FILE* current_mail_fp = NULL;

    char buffer[MAX_BUFFER];

    while (state != STATE_QUIT) {
        int r = k_recvfrom(ktp_fd, buffer, MAX_BUFFER, client_ip, client_port);
        if (r > 0) {
            if (state == STATE_DATA) {
                if (strcmp(buffer, ".") == 0) {
                    send_resp(ktp_fd, client_ip, client_port, "250 Message accepted for delivery");
                    if (current_mail_fp) {
                        fclose(current_mail_fp);
                        current_mail_fp = NULL;
                    }
                    state = STATE_HELO; // Reset to idle
                    printf("[SERVER] Finished receiving DATA for %s\n", rcpt_to);
                } else {
                    if (current_mail_fp) {
                        fprintf(current_mail_fp, "%s", buffer);
                        if (buffer[strlen(buffer)-1] != '\n') {
                            fprintf(current_mail_fp, "\n");
                        }
                        fflush(current_mail_fp);
                    }
                }
                continue;
            }

            printf("C: %s\n", buffer);

            if (strncmp(buffer, "HELO", 4) == 0) {
                send_resp(ktp_fd, client_ip, client_port, "250 Hello, pleased to meet you");
                state = STATE_HELO;
            } 
            else if (strncmp(buffer, "MAIL FROM:", 10) == 0) {
                sscanf(buffer, "MAIL FROM:<%99[^>]>", mail_from);
                send_resp(ktp_fd, client_ip, client_port, "250 Sender OK");
                state = STATE_MAIL;
            } 
            else if (strncmp(buffer, "RCPT TO:", 8) == 0) {
                sscanf(buffer, "RCPT TO:<%99[^>]>", rcpt_to);
                send_resp(ktp_fd, client_ip, client_port, "250 Recipient OK");
                state = STATE_RCPT;
            } 
            else if (strncmp(buffer, "DATA", 4) == 0) {
                send_resp(ktp_fd, client_ip, client_port, "354 Enter mail, end with \".\" on a line by itself");
                
                // Open a file for the recipient (format: mailbox_<recipient>.txt)
                char filepath[150];
                snprintf(filepath, sizeof(filepath), "mailbox_%s.txt", rcpt_to);
                current_mail_fp = fopen(filepath, "a");
                if (current_mail_fp) {
                    fprintf(current_mail_fp, "--- New Mail from %s ---\n", mail_from);
                }
                state = STATE_DATA;
            } 
            else if (strncmp(buffer, "QUIT", 4) == 0) {
                send_resp(ktp_fd, client_ip, client_port, "221 Closing connection");
                state = STATE_QUIT;
            } 
            else if (strncmp(buffer, "RETR ", 5) == 0) {
                // Custom command to read mail (mimics a POP3 aspect inside our SMTP for simplicity)
                char req_user[100];
                sscanf(buffer, "RETR %99s", req_user);
                
                char filepath[150];
                snprintf(filepath, sizeof(filepath), "mailbox_%s.txt", req_user);
                FILE* fp = fopen(filepath, "r");
                if (!fp) {
                    send_resp(ktp_fd, client_ip, client_port, "550 No mail found");
                } else {
                    send_resp(ktp_fd, client_ip, client_port, "250 Mail follows");
                    char line[MAX_BUFFER];
                    while (fgets(line, sizeof(line), fp)) {
                        send_resp(ktp_fd, client_ip, client_port, line);
                    }
                    send_resp(ktp_fd, client_ip, client_port, ".");
                    fclose(fp);
                    remove(filepath); // Delete after reading (standard POP3 like behavior)
                }
            } 
            else {
                send_resp(ktp_fd, client_ip, client_port, "500 Command unrecognized");
            }
        } else {
            usleep(20000);
        }
    }

    k_close(ktp_fd);
    printf("SMTP Server connection closed gracefully.\n");
    return 0;
}
