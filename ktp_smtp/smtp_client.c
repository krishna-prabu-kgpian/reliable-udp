#include "../ktp_middleware/include/ksocket.h"

#define MAX_BUFFER 500

// Sending via smtp
static int send_smtp_cmd(int fd, char* rip, int rport, const char* cmd) 
{
    while (1) 
    {
        int sent = k_sendto(fd, rip, rport, (char*)cmd, (int)strlen(cmd) + 1);
        if (sent >= 0) return sent;
        if (errno != ENOSPACE) 
        {
            perror("k_sendto failed");
            return -1;
        }
        usleep(50000);
    }
}

// Receive SMTP response
static int recv_smtp_resp(int fd, char* rip, int rport, char* resp_buf) 
{
    while (1) 
    {
        int received = k_recvfrom(fd, resp_buf, MAX_BUFFER, rip, rport);
        if (received >= 0) return received;
        if (errno != ENOMESSAGE) 
        {
            perror("k_recvfrom failed");
            return -1;
        }
        usleep(50000);
    }
}

// Check if code received is correct
static int expect_code(int fd, char* rip, int rport, const char* code) 
{
    char resp[MAX_BUFFER];
    if (recv_smtp_resp(fd, rip, rport, resp) < 0) return 0;
    printf("S: %s\n", resp);
    return strncmp(resp, code, 3) == 0;
}

// Make and send mail
static int make_and_send_mail(int fd, char* rip, int rport) 
{
    char sender[100], recipient[100], subject[100], body_line[MAX_BUFFER];
    printf("--- Compose Mail ---\n");
    printf("From: ");
    if (scanf("%99s", sender) != 1) return 0;
    printf("To: ");
    if (scanf("%99s", recipient) != 1) return 0;
    getchar();
    printf("Subject: ");
    if (!fgets(subject, sizeof(subject), stdin)) return 0;
    subject[strcspn(subject, "\n")] = 0;

    char cmd[MAX_BUFFER];
    snprintf(cmd, sizeof(cmd), "MAIL FROM:<%s>", sender);
    printf("C: %s\n", cmd);
    if (send_smtp_cmd(fd, rip, rport, cmd) < 0 || !expect_code(fd, rip, rport, "250")) return 0;

    snprintf(cmd, sizeof(cmd), "RCPT TO:<%s>", recipient);
    printf("C: %s\n", cmd);
    if (send_smtp_cmd(fd, rip, rport, cmd) < 0 || !expect_code(fd, rip, rport, "250")) return 0;

    printf("C: DATA\n");
    if (send_smtp_cmd(fd, rip, rport, "DATA") < 0 || !expect_code(fd, rip, rport, "354")) return 0;

    snprintf(cmd, sizeof(cmd), "Subject: %s\nFrom: %s\nTo: %s\n", subject, sender, recipient);
    if (send_smtp_cmd(fd, rip, rport, cmd) < 0) return 0;

    printf("Enter body (end with a single '.' on a new line):\n");
    while (fgets(body_line, sizeof(body_line), stdin)) 
    {
        if (strcmp(body_line, ".\n") == 0 || strcmp(body_line, ".") == 0) 
        {
            if (send_smtp_cmd(fd, rip, rport, ".") < 0) return 0;
            break;
        }
        if (send_smtp_cmd(fd, rip, rport, body_line) < 0) return 0;
    }

    if (!expect_code(fd, rip, rport, "250")) return 0;
    printf("Mail sent successfully!\n");
    return 1;
}

// Read mail
static int read_mail(int fd, char* rip, int rport) 
{
    char user[100];
    printf("Enter your username to retrieve mail: ");
    if (scanf("%99s", user) != 1) return 0;

    char cmd[MAX_BUFFER];
    snprintf(cmd, sizeof(cmd), "RETR %s", user);
    printf("C: %s\n", cmd);
    if (send_smtp_cmd(fd, rip, rport, cmd) < 0) return 0;

    char resp[MAX_BUFFER];
    if (recv_smtp_resp(fd, rip, rport, resp) < 0) return 0;
    printf("S: %s\n", resp);
    if (strncmp(resp, "250", 3) != 0) return 0;

    printf("\n--- Inbox for %s ---\n", user);
    while (1) 
    {
        if (recv_smtp_resp(fd, rip, rport, resp) < 0) return 0;
        if (strcmp(resp, ".") == 0) break;
        printf("%s", resp);
        if (resp[strlen(resp) - 1] != '\n') printf("\n");
    }
    printf("--- End of Mail ---\n");
    return 1;
}

int main(int argc, char* argv[]) 
{
    if (argc != 5) 
    {
        printf("Usage: %s <local_ip> <local_port> <server_ip> <server_port>\n", argv[0]);
        return 1;
    }

    char* local_ip = argv[1];
    int local_port = atoi(argv[2]);
    char* server_ip = argv[3];
    int server_port = atoi(argv[4]);

    int ktp_fd = k_socket(AF_INET, SOCK_KTP, 0);
    if (ktp_fd < 0) 
    {
        perror("k_socket failed");
        return 1;
    }
    if (k_bind(ktp_fd, server_ip, server_port, local_ip, local_port) < 0) 
    {
        perror("Bind failed");
        k_close(ktp_fd);
        return 1;
    }

    printf("Connecting to SMTP server at %s:%d...\n", server_ip, server_port);
    printf("C: HELO ktp_client\n");
    if (send_smtp_cmd(ktp_fd, server_ip, server_port, "HELO ktp_client") < 0 || !expect_code(ktp_fd, server_ip, server_port, "250")) 
    {
        printf("Failed to handshake. Exiting.\n");
        k_close(ktp_fd);
        return 1;
    }

    while (1) 
    {
        printf("\nSMTP Client Interface\n");
        printf("1. Make/Send Mail\n");
        printf("2. Read Mail\n");
        printf("3. Quit\n");
        printf("Choose an option: ");
        fflush(stdout);
        int choice;
        if (scanf("%d", &choice) != 1) break;

        if (choice == 1) 
        {
            make_and_send_mail(ktp_fd, server_ip, server_port);
        } 
        else if (choice == 2) 
        {
            read_mail(ktp_fd, server_ip, server_port);
        } 
        else if (choice == 3) 
        {
            printf("C: QUIT\n");
            send_smtp_cmd(ktp_fd, server_ip, server_port, "QUIT");
            expect_code(ktp_fd, server_ip, server_port, "221");
            break;
        } 
        else 
        {
            printf("Invalid choice.\n");
        }
    }

    if (k_close(ktp_fd) < 0) 
    {
        perror("k_close failed");
        return 1;
    }
    return 0;
}
