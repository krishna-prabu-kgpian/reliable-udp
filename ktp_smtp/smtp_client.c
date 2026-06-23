#include "../ktp_middleware/include/ksocket.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_BUFFER 500

void send_smtp_cmd(int fd, char* rip, int rport, const char* cmd) {
    int sent = -1;
    while (sent < 0) {
        sent = k_sendto(fd, rip, rport, (char*)cmd, strlen(cmd) + 1);
        if (sent < 0) usleep(50000);
    }
}

int recv_smtp_resp(int fd, char* rip, int rport, char* resp_buf) {
    int received = -1;
    while (received < 0) {
        received = k_recvfrom(fd, resp_buf, MAX_BUFFER, rip, rport);
        if (received < 0) usleep(50000);
    }
    return received;
}

int expect_code(int fd, char* rip, int rport, const char* code) {
    char resp[MAX_BUFFER];
    recv_smtp_resp(fd, rip, rport, resp);
    printf("S: %s\n", resp);
    return strncmp(resp, code, 3) == 0;
}

void make_and_send_mail(int fd, char* rip, int rport) {
    char sender[100], recipient[100], subject[100], body_line[MAX_BUFFER];
    printf("--- Compose Mail ---\n");
    printf("From: ");
    scanf("%99s", sender);
    printf("To: ");
    scanf("%99s", recipient);
    getchar(); // flush newline
    printf("Subject: ");
    fgets(subject, sizeof(subject), stdin);
    subject[strcspn(subject, "\n")] = 0;

    // SMTP Flow
    char cmd[MAX_BUFFER];
    
    // MAIL FROM
    snprintf(cmd, sizeof(cmd), "MAIL FROM:<%s>", sender);
    printf("C: %s\n", cmd);
    send_smtp_cmd(fd, rip, rport, cmd);
    if (!expect_code(fd, rip, rport, "250")) return;

    // RCPT TO
    snprintf(cmd, sizeof(cmd), "RCPT TO:<%s>", recipient);
    printf("C: %s\n", cmd);
    send_smtp_cmd(fd, rip, rport, cmd);
    if (!expect_code(fd, rip, rport, "250")) return;

    // DATA
    printf("C: DATA\n");
    send_smtp_cmd(fd, rip, rport, "DATA");
    if (!expect_code(fd, rip, rport, "354")) return;

    // Send headers
    snprintf(cmd, sizeof(cmd), "Subject: %s\nFrom: %s\nTo: %s\n", subject, sender, recipient);
    send_smtp_cmd(fd, rip, rport, cmd);

    printf("Enter body (end with a single '.' on a new line):\n");
    while (1) {
        fgets(body_line, sizeof(body_line), stdin);
        if (strcmp(body_line, ".\n") == 0) {
            send_smtp_cmd(fd, rip, rport, ".");
            break;
        }
        send_smtp_cmd(fd, rip, rport, body_line);
    }
    
    expect_code(fd, rip, rport, "250");
    printf("Mail sent successfully!\n");
}

void read_mail(int fd, char* rip, int rport) {
    char user[100];
    printf("Enter your username to retrieve mail: ");
    scanf("%99s", user);
    char cmd[MAX_BUFFER];
    snprintf(cmd, sizeof(cmd), "RETR %s", user);
    printf("C: %s\n", cmd);
    send_smtp_cmd(fd, rip, rport, cmd);
    
    char resp[MAX_BUFFER];
    recv_smtp_resp(fd, rip, rport, resp);
    printf("S: %s\n", resp);
    if (strncmp(resp, "250", 3) != 0) {
        return;
    }

    // Read lines until "."
    printf("\n--- Inbox for %s ---\n", user);
    while (1) {
        recv_smtp_resp(fd, rip, rport, resp);
        if (strcmp(resp, ".") == 0) break;
        printf("%s", resp);
    }
    printf("--- End of Mail ---\n");
}

int main(int argc, char* argv[]) {
    if (argc != 5) {
        printf("Usage: %s <local_ip> <local_port> <server_ip> <server_port>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* server_ip = argv[3];
    int server_port = atoi(argv[4]);

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (k_bind(ktp_fd, server_ip, server_port, local_ip, local_port) < 0) {
        perror("Bind failed");
        return 1;
    }

    printf("Connecting to SMTP server at %s:%d...\n", server_ip, server_port);
    
    // SMTP Handshake
    printf("C: HELO ktp_client\n");
    send_smtp_cmd(ktp_fd, server_ip, server_port, "HELO ktp_client");
    if (!expect_code(ktp_fd, server_ip, server_port, "250")) {
        printf("Failed to handshake. Exiting.\n");
        k_close(ktp_fd);
        return 1;
    }

    while (1) {
        printf("\nSMTP Client Interface\n");
        printf("1. Make/Send Mail\n");
        printf("2. Read Mail\n");
        printf("3. Quit\n");
        printf("Choose an option: ");
        int choice;
        if (scanf("%d", &choice) != 1) break;

        if (choice == 1) {
            make_and_send_mail(ktp_fd, server_ip, server_port);
        } else if (choice == 2) {
            read_mail(ktp_fd, server_ip, server_port);
        } else if (choice == 3) {
            printf("C: QUIT\n");
            send_smtp_cmd(ktp_fd, server_ip, server_port, "QUIT");
            expect_code(ktp_fd, server_ip, server_port, "221");
            break;
        } else {
            printf("Invalid choice.\n");
        }
    }

    k_close(ktp_fd);
    return 0;
}
