// ktp-protocol-stack/include/ksocket.h
#ifndef KSOCKET_H
#define KSOCKET_H

#include <stdio.h>
#include <stdlib.h>
#include <sys/sem.h>
#include <sys/socket.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/shm.h>
#include <string.h>
#include <pthread.h>
#include <errno.h>
#include <time.h>
#include <stdint.h>

#ifdef DEBUG
    #define DEBUG_PRINT(...) printf(__VA_ARGS__)
#else
    #define DEBUG_PRINT(...)
#endif

#define SOCK_KTP 3

#define ENOSPACE 1000
#define ENOTBOUND 1001
#define ENOMESSAGE 1002
#define EBINDFAIL 1003
#define ECREATFAIL 1004
#define ESOCKET 1006

#define NUM_SOCKET 50
#define BUFFER_SIZE 32
#define MSG_SIZE 512
#define T 5
#define p 0.05

extern const char FTOK_PATH[];
extern const char SHM_PROJ_ID;
extern const char SEM_PROJ_ID;

// proper packet format using structs
#define FLAG_ACK 0x01
#define FLAG_EOF 0x02

typedef struct __attribute__((packed)) {
    uint32_t seq_num;        // Sequence number of the data
    uint8_t flags;           // Flags like ACK, EOF
    uint16_t msg_size;       // Size of the payload
    uint32_t ack_num;        // Cumulative ACK value
    uint32_t sack_mask;      // Selective ACK mask: bit i (0-based from LSB) == 1 means ack_num + i + 1 is received
    uint32_t rwnd;           // Advertised receiver window
} ktp_packet_header_t;

typedef struct __attribute__((packed)) {
    ktp_packet_header_t header;
    char payload[MSG_SIZE];
} ktp_packet_t;

#define UDP_DATAGRAM_SIZE sizeof(ktp_packet_t)

typedef struct wnd_t_ {
    int size;
    int unack_seq_num[BUFFER_SIZE];
} wnd_t;

typedef enum sockstatus_t_ { FREE, TO_CREATE, CREATED, TO_BIND, BOUND, TO_CLOSE} sockstatus_t;

typedef enum { S_FREE, S_TO_SEND, S_UNACKED } send_state_t;
typedef enum { R_FREE, R_OUT_OF_ORDER, R_READABLE } recv_state_t;

typedef enum { CC_SLOW_START, CC_CONGESTION_AVOIDANCE, CC_FAST_RECOVERY } cc_state_t;

typedef struct ksocket_t_ {
    sockstatus_t status;
    int owner_pid;
    int udp_sockfd;
    struct sockaddr_in local_addr;
    struct sockaddr_in remote_addr;

    char send_buffer[BUFFER_SIZE][MSG_SIZE];
    int send_write_pos;
    int send_size_left;
    wnd_t swnd;
    struct timespec last_send_time[BUFFER_SIZE];
    send_state_t send_state[BUFFER_SIZE];
    int send_msg_size[BUFFER_SIZE];
    int next_send_seq_num;
    
    // Congestion Control Variables (TCP Reno Style)
    float cwnd;
    float ssthresh;
    int dupACKcount;
    cc_state_t cc_state;
    int fast_retransmit_in_progress; // Added to avoid multiple fast retransmits

    char receive_buffer[BUFFER_SIZE][MSG_SIZE];
    int receive_read_pos;
    int receive_size_left;
    wnd_t rwnd;
    int last_ack_seq_num;
    int nospace;
    recv_state_t recv_state[BUFFER_SIZE];
    int rcv_msg_size[BUFFER_SIZE];
} ksocket_t;

int k_socket(int domain, int type, int protocol);
int k_bind(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char source_ip_addr[INET_ADDRSTRLEN], int source_port);
int k_sendto(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char* data, int data_size);
int k_recvfrom(int ktp_fd, char* data, int data_size, char source_ip_addr[INET_ADDRSTRLEN], int source_port);
int k_close(int ktp_fd);
int drop_message(float P);
void init_cc_state(ksocket_t* sock);

#endif
