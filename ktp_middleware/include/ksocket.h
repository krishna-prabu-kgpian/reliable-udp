#ifndef KSOCKET_H
#define KSOCKET_H

// Define the necessary libraries
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

// Debug code for printing data
#ifdef DEBUG
#define DEBUG_PRINT(...) fprintf(stderr, __VA_ARGS__)
#else
#define DEBUG_PRINT(...)
#endif

// Define socket states, error codes, and other parameters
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

#ifndef KTP_TIMEOUT_SEC
#define KTP_TIMEOUT_SEC 2
#endif

#ifndef KTP_LOSS_PROB
#define KTP_LOSS_PROB 0.05f
#endif

#define T KTP_TIMEOUT_SEC

#define KTP_DAEMON_WAIT_TIMEOUT_SEC 5
#define KTP_CLOSE_DRAIN_TIMEOUT_SEC 60
#define KTP_CLOSE_LINGER_SEC 2

extern const char FTOK_PATH[];
extern const char SHM_PROJ_ID;
extern const char SEM_PROJ_ID;

#define FLAG_ACK 0x01
#define FLAG_EOF 0x02

// Packet and packet header structures
typedef struct __attribute__((packed)) // For header
{
    uint32_t seq_num; // sequence num
    uint8_t flags; // flags (End of file, achnowledgement, etc)
    uint16_t msg_size; // Message size
    uint32_t ack_num; // Acknowledgement number
    uint32_t sack_mask; // Selective Acknowledgement Mask
    uint32_t rwnd; // Receive window being advertised
} ktp_packet_header_t;

typedef struct __attribute__((packed)) // Actual packet
{
    ktp_packet_header_t header; // Header
    char payload[MSG_SIZE]; // Payload
} ktp_packet_t;

#define UDP_DATAGRAM_SIZE sizeof(ktp_packet_t)

typedef struct wnd_t_ 
{
    int size;
    int unack_seq_num[BUFFER_SIZE];
} wnd_t;

// Define potential status enums
typedef enum sockstatus_t_ { FREE, TO_CREATE, CREATED, TO_BIND, BOUND, TO_CLOSE } sockstatus_t;
typedef enum { S_FREE, S_TO_SEND, S_UNACKED } send_state_t;
typedef enum { R_FREE, R_OUT_OF_ORDER, R_READABLE } recv_state_t;
typedef enum { CC_SLOW_START, CC_CONGESTION_AVOIDANCE, CC_FAST_RECOVERY } cc_state_t;

typedef struct ksocket_t_ // Define socket structure
{
    sockstatus_t status;
    int owner_pid;
    int udp_sockfd;
    struct sockaddr_in local_addr;
    struct sockaddr_in remote_addr;

    // For sending
    char send_buffer[BUFFER_SIZE][MSG_SIZE];
    int send_write_pos;
    int send_size_left;
    wnd_t swnd;
    struct timespec last_send_time[BUFFER_SIZE];
    send_state_t send_state[BUFFER_SIZE];
    int send_msg_size[BUFFER_SIZE];
    int next_send_seq_num;
    int peer_ack_seq_num;
    int send_sacked[BUFFER_SIZE];

    // Congestion Avoidance
    float cwnd;
    float ssthresh;
    int dupACKcount;
    cc_state_t cc_state;
    int fast_retransmit_in_progress;

    // For receiving
    char receive_buffer[BUFFER_SIZE][MSG_SIZE];
    int receive_read_pos;
    int receive_size_left;
    wnd_t rwnd;
    int last_ack_seq_num;
    int nospace;
    recv_state_t recv_state[BUFFER_SIZE];
    int rcv_msg_size[BUFFER_SIZE];
} ksocket_t;

// Functions being exposed
int k_socket(int domain, int type, int protocol);
int k_bind(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char source_ip_addr[INET_ADDRSTRLEN], int source_port);
int k_sendto(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char* data, int data_size);
int k_recvfrom(int ktp_fd, char* data, int data_size, char source_ip_addr[INET_ADDRSTRLEN], int source_port);
int k_close(int ktp_fd);
int drop_message(float P);
void init_cc_state(ksocket_t* sock);

#endif