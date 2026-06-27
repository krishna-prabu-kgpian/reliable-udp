#define _POSIX_C_SOURCE 200809L
#include "ksocket.h"
#include <signal.h>
#include <sys/select.h>
#include <sys/types.h>

// Define global variables
ksocket_t* SM = NULL;
int semid = -1;
int shmid_global = -1;
int semid_global = -1;
static volatile sig_atomic_t running = 1;
static float loss_probability = KTP_LOSS_PROB;

union semun 
{
    int val;
    struct semid_ds* buf;
    unsigned short* array;
};

// Function to clean up Inter Process Communication Resources
static void cleanup_ipc(void) 
{
    if (SM && SM != (void*)-1) 
    {
        for (int i = 0; i < NUM_SOCKET; i++) 
        {
            if (SM[i].udp_sockfd != -1) close(SM[i].udp_sockfd);
        }
        shmdt(SM);
        SM = NULL;
    }

    if (semid_global != -1) // If semid set, cleanup
    {
        semctl(semid_global, 0, IPC_RMID, 0);
        semid_global = -1;
    }
    if (shmid_global != -1) // If shared memory set, cleanup
    {
        shmctl(shmid_global, IPC_RMID, 0);
        shmid_global = -1;
    }
}

// Signal handler for exit
static void handle_signal_exit(int signum) 
{
    (void)signum;
    if (semid_global != -1) semctl(semid_global, 0, IPC_RMID, 0);
    if (shmid_global != -1) shmctl(shmid_global, IPC_RMID, 0);
    _exit(0);
}

// Acquire lock
static void sem_wait_m(int semnum) 
{
    struct sembuf sb = {semnum, -1, 0};
    while (semop(semid, &sb, 1) == -1) 
    {
        if (errno == EINTR) continue;
        perror("semop wait failed");
        cleanup_ipc();
        exit(EXIT_FAILURE);
    }
}

// Release lock
static void sem_signal_m(int semnum) 
{
    struct sembuf sb = {semnum, 1, 0};
    while (semop(semid, &sb, 1) == -1) 
    {
        if (errno == EINTR) continue;
        perror("semop signal failed");
        cleanup_ipc();
        exit(EXIT_FAILURE);
    }
}

// Sleep for specified time
static void sleep_ms(long ms) 
{
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {}
}

// Finds time elapsed
static int time_elapsed_ns(const struct timespec* start, const struct timespec* end) 
{
    long sec = end->tv_sec - start->tv_sec;
    long nsec = end->tv_nsec - start->tv_nsec;
    if (nsec < 0) 
    {
        sec--;
        nsec += 1000000000L;
    }
    return (sec > T) || (sec == T && nsec > 0);
}

// Converts packet from host to network format
static void packet_host_to_wire(ktp_packet_t* dst, const ktp_packet_t* src) 
{
    *dst = *src;
    dst->header.seq_num = htonl(src->header.seq_num);
    dst->header.msg_size = htons(src->header.msg_size);
    dst->header.ack_num = htonl(src->header.ack_num);
    dst->header.sack_mask = htonl(src->header.sack_mask);
    dst->header.rwnd = htonl(src->header.rwnd);
}

// Converts packet from network to host format
static void packet_wire_to_host(ktp_packet_t* pkt) 
{
    pkt->header.seq_num = ntohl(pkt->header.seq_num);
    pkt->header.msg_size = ntohs(pkt->header.msg_size);
    pkt->header.ack_num = ntohl(pkt->header.ack_num);
    pkt->header.sack_mask = ntohl(pkt->header.sack_mask);
    pkt->header.rwnd = ntohl(pkt->header.rwnd);
}

// Checks if expected matches actual
static int remote_matches(const struct sockaddr_in* actual, const struct sockaddr_in* expected) 
{
    if (actual->sin_family != AF_INET) return 0;
    if (actual->sin_port != expected->sin_port) return 0;
    if (expected->sin_addr.s_addr == INADDR_ANY) return 1;
    return actual->sin_addr.s_addr == expected->sin_addr.s_addr;
}

// Generates selective acknowledgement mask
static uint32_t generate_sack_mask(const ksocket_t* sock) 
{
    uint32_t mask = 0;
    int base = sock->last_ack_seq_num;
    for (int bit = 0; bit < 32; bit++) 
    {
        int seq = base + 1 + bit;
        int pos = seq % BUFFER_SIZE;
        if (sock->recv_state[pos] == R_OUT_OF_ORDER && sock->rwnd.unack_seq_num[pos] == seq) 
        {
            mask |= (1U << bit);
        }
    }
    return mask;
}

// Resets socket
static void reset_socket(ksocket_t* sock) 
{
    if (sock->udp_sockfd != -1) close(sock->udp_sockfd);
    memset(sock, 0, sizeof(*sock));

    sock->status = FREE;
    sock->owner_pid = -1;
    sock->udp_sockfd = -1;

    sock->send_write_pos = 1;
    sock->send_size_left = BUFFER_SIZE;
    sock->swnd.size = BUFFER_SIZE;
    sock->next_send_seq_num = 1;
    init_cc_state(sock);

    for (int j = 0; j < BUFFER_SIZE; j++) 
    {
        sock->swnd.unack_seq_num[j] = -1;
        sock->send_state[j] = S_FREE;
        sock->send_sacked[j] = 0;
        sock->send_msg_size[j] = 0;
        sock->last_send_time[j].tv_sec = 0;
        sock->last_send_time[j].tv_nsec = 0;
    }

    sock->receive_read_pos = 1;
    sock->receive_size_left = BUFFER_SIZE;
    sock->rwnd.size = BUFFER_SIZE;
    sock->last_ack_seq_num = 0;
    sock->nospace = 0;
    for (int j = 0; j < BUFFER_SIZE; j++) 
    {
        sock->rwnd.unack_seq_num[j] = -1;
        sock->recv_state[j] = R_FREE;
        sock->rcv_msg_size[j] = 0;
    }
}

// Finds send position by sequence number when unacked
static int find_send_pos_by_seq(const ksocket_t* sock, int seq) 
{
    for (int pos = 0; pos < BUFFER_SIZE; pos++) 
    {
        if (sock->send_state[pos] == S_UNACKED && sock->swnd.unack_seq_num[pos] == seq) 
        {
            return pos;
        }
    }
    return -1;
}

// Finds when unacked or tosend
static int find_queued_send_pos_by_seq(const ksocket_t* sock, int seq) 
{
    for (int pos = 0; pos < BUFFER_SIZE; pos++) 
    {
        if ((sock->send_state[pos] == S_TO_SEND || sock->send_state[pos] == S_UNACKED) && sock->swnd.unack_seq_num[pos] == seq) 
        {
            return pos;
        }
    }
    return -1;
}

// Counts number unacked
static int count_unacked(const ksocket_t* sock) 
{
    int count = 0;
    for (int pos = 0; pos < BUFFER_SIZE; pos++) 
    {
        if (sock->send_state[pos] == S_UNACKED) count++;
    }
    return count;
}

// Checks if any unacked after seq
static int has_unacked_after(const ksocket_t* sock, int seq) 
{
    for (int pos = 0; pos < BUFFER_SIZE; pos++) 
    {
        if (sock->send_state[pos] == S_UNACKED && sock->swnd.unack_seq_num[pos] > seq) return 1;
    }
    return 0;
}

// Sends ack assuming semaphore locked
static void send_ack_locked(int idx) 
{
    if (SM[idx].udp_sockfd == -1 || SM[idx].status != BOUND) return;

    ktp_packet_t ack_pkt;
    memset(&ack_pkt, 0, sizeof(ack_pkt));
    ack_pkt.header.flags = FLAG_ACK;
    ack_pkt.header.ack_num = (uint32_t)SM[idx].last_ack_seq_num;
    ack_pkt.header.sack_mask = generate_sack_mask(&SM[idx]);
    ack_pkt.header.rwnd = (uint32_t)SM[idx].rwnd.size;

    ktp_packet_t wire;
    packet_host_to_wire(&wire, &ack_pkt);
    sendto(SM[idx].udp_sockfd, &wire, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*)&SM[idx].remote_addr, sizeof(SM[idx].remote_addr));
}

// Sends data assuming semaphore locked
static void send_data_locked(int idx, int pos, int seq, int retransmit) 
{
    if (SM[idx].udp_sockfd == -1 || SM[idx].status != BOUND) return;

    ktp_packet_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.header.seq_num = (uint32_t)seq;
    pkt.header.msg_size = (uint16_t)SM[idx].send_msg_size[pos];
    memcpy(pkt.payload, SM[idx].send_buffer[pos], MSG_SIZE);

    ktp_packet_t wire;
    packet_host_to_wire(&wire, &pkt);
    sendto(SM[idx].udp_sockfd, &wire, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*)&SM[idx].remote_addr, sizeof(SM[idx].remote_addr));

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    SM[idx].last_send_time[pos] = now;

    if (!retransmit) 
    {
        SM[idx].send_state[pos] = S_UNACKED;
        SM[idx].swnd.unack_seq_num[pos] = seq;
        SM[idx].send_sacked[pos] = 0;
    }
}

// On timeout when semaphore locked, initiate congestion control
static void on_timeout_locked(int idx) 
{
    SM[idx].ssthresh = (SM[idx].cwnd / 2.0f > 2.0f) ? (SM[idx].cwnd / 2.0f) : 2.0f;
    SM[idx].cwnd = 1.0f;
    SM[idx].dupACKcount = 0;
    SM[idx].cc_state = CC_SLOW_START;
    SM[idx].fast_retransmit_in_progress = 0;
}

// Handle acks when semaphore locked
static void handle_ack_locked(int idx, const ktp_packet_t* pkt) 
{
    int ack_num = (int)pkt->header.ack_num;
    if (ack_num < 0) return;
    int advertised = (int)pkt->header.rwnd;
    if (advertised < 0) advertised = 0;
    if (advertised > BUFFER_SIZE) advertised = BUFFER_SIZE;
    SM[idx].swnd.size = advertised;
    if (ack_num == SM[idx].peer_ack_seq_num && has_unacked_after(&SM[idx], ack_num)) 
    {
        SM[idx].dupACKcount++;
        if (SM[idx].dupACKcount == 3) // Initiate congestion control
        {
            SM[idx].ssthresh = (SM[idx].cwnd / 2.0f > 2.0f) ? (SM[idx].cwnd / 2.0f) : 2.0f;
            SM[idx].cwnd = SM[idx].ssthresh + 3.0f;
            SM[idx].cc_state = CC_FAST_RECOVERY;
            SM[idx].fast_retransmit_in_progress = 1;
        } 
        else if (SM[idx].dupACKcount > 3 && SM[idx].cc_state == CC_FAST_RECOVERY) // Continue incrementing cwnd
        {
            SM[idx].cwnd += 1.0f;
        }
    } 
    else if (ack_num > SM[idx].peer_ack_seq_num) 
    {
        SM[idx].dupACKcount = 0;
        if (SM[idx].cc_state == CC_FAST_RECOVERY) // Get out of fast recovery, into congestion avoidance
        {
            SM[idx].cwnd = SM[idx].ssthresh;
            SM[idx].cc_state = CC_CONGESTION_AVOIDANCE;
            SM[idx].fast_retransmit_in_progress = 0;
        }
        else if (SM[idx].cc_state == CC_SLOW_START) // For slow start case
        {
            SM[idx].cwnd += 1.0f;
            if (SM[idx].cwnd >= SM[idx].ssthresh) SM[idx].cc_state = CC_CONGESTION_AVOIDANCE;
        } 
        else if (SM[idx].cc_state == CC_CONGESTION_AVOIDANCE) // For congestion avoidance
        {
            int cwnd_i = (int)SM[idx].cwnd;
            if (cwnd_i < 1) cwnd_i = 1;
            SM[idx].cwnd += 1.0f / (float)cwnd_i;
        }
        SM[idx].peer_ack_seq_num = ack_num;
    }

    for (int pos = 0; pos < BUFFER_SIZE; pos++) 
    {
        if (SM[idx].send_state[pos] == S_UNACKED && SM[idx].swnd.unack_seq_num[pos] <= ack_num) // Update buffer
        {
            SM[idx].send_state[pos] = S_FREE;
            SM[idx].swnd.unack_seq_num[pos] = -1;
            SM[idx].send_sacked[pos] = 0;
            SM[idx].send_msg_size[pos] = 0;
            if (SM[idx].send_size_left < BUFFER_SIZE) SM[idx].send_size_left++;
        }
    }

    uint32_t mask = pkt->header.sack_mask;
    for (int bit = 0; bit < 32; bit++) 
    {
        if (mask & (1U << bit)) 
        {
            int sacked_seq = ack_num + 1 + bit;
            int pos = find_send_pos_by_seq(&SM[idx], sacked_seq);
            if (pos != -1) SM[idx].send_sacked[pos] = 1;
        }
    }
}

static void advance_receive_ack_locked(int idx) 
{
    int ack = SM[idx].last_ack_seq_num;
    while (SM[idx].recv_state[(ack + 1) % BUFFER_SIZE] == R_OUT_OF_ORDER) 
    {
        SM[idx].recv_state[(ack + 1) % BUFFER_SIZE] = R_READABLE;
        ack++;
    }
    SM[idx].last_ack_seq_num = ack;
}

static void handle_data_locked(int idx, const ktp_packet_t* pkt) 
{
    int seq_num = (int)pkt->header.seq_num;
    int msg_size = (int)pkt->header.msg_size;

    if (seq_num <= 0 || msg_size < 0 || msg_size > MSG_SIZE) 
    {
        send_ack_locked(idx);
        return;
    }

    if (seq_num > SM[idx].last_ack_seq_num && seq_num <= SM[idx].last_ack_seq_num + BUFFER_SIZE) 
    {
        int pos = seq_num % BUFFER_SIZE;
        if (SM[idx].recv_state[pos] == R_FREE && SM[idx].receive_size_left > 0) 
        {
            memcpy(SM[idx].receive_buffer[pos], pkt->payload, (size_t)msg_size);
            if (msg_size < MSG_SIZE) 
            {
                memset(SM[idx].receive_buffer[pos] + msg_size, 0, (size_t)(MSG_SIZE - msg_size));
            }
            SM[idx].rcv_msg_size[pos] = msg_size;
            SM[idx].recv_state[pos] = R_OUT_OF_ORDER;
            SM[idx].rwnd.unack_seq_num[pos] = seq_num;
            SM[idx].receive_size_left--;
            SM[idx].rwnd.size = SM[idx].receive_size_left;
            SM[idx].nospace = (SM[idx].rwnd.size == 0);
        }
    }
    advance_receive_ack_locked(idx);
    send_ack_locked(idx);
}

// To process requests like creating, binding, etc
static void process_control_requests_locked(int idx, fd_set* masterfds) 
{
    if (SM[idx].status == TO_CREATE) // Case create
    {
        int udpfd = socket(AF_INET, SOCK_DGRAM, 0);
        if (udpfd == -1) // udp socket creation fail
        {
            SM[idx].status = FREE;
            return;
        }
        int reuse = 1;
        setsockopt(udpfd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        SM[idx].udp_sockfd = udpfd;
        SM[idx].status = CREATED;
        FD_SET(udpfd, masterfds);
    } 
    else if (SM[idx].status == TO_BIND) // Case bind
    {
        if (bind(SM[idx].udp_sockfd, (struct sockaddr*)&SM[idx].local_addr, sizeof(struct sockaddr_in)) == -1) // binding fail
        {
            SM[idx].status = CREATED;
        } 
        else 
        {
            SM[idx].status = BOUND;
        }
    } 
    else if (SM[idx].status == TO_CLOSE) // case close
    {
        if (SM[idx].udp_sockfd != -1) FD_CLR(SM[idx].udp_sockfd, masterfds);
        reset_socket(&SM[idx]);
    }
}

static void* thread_r(void* arg) // Code for thread R (Receive)
{
    (void)arg;
    fd_set readfds, masterfds; // Set the fd sets
    FD_ZERO(&masterfds);

    while (running) 
    {
        FD_ZERO(&masterfds);
        int max_fd = -1; 
        for (int i = 0; i < NUM_SOCKET; i++) 
        {
            sem_wait_m(i); // Acquire lock for ith socket
            process_control_requests_locked(i, &masterfds); // Process requests if any of the ith socket
            if (SM[i].status == BOUND && SM[i].udp_sockfd != -1)
            {
                FD_SET(SM[i].udp_sockfd, &masterfds); // If Socket is bound, then add it to FD_SET
                if (SM[i].udp_sockfd > max_fd) max_fd = SM[i].udp_sockfd; // Check if max_fd needs to be updated
                if (SM[i].last_ack_seq_num > 0 || SM[i].receive_size_left < BUFFER_SIZE || SM[i].nospace) 
                {
                    send_ack_locked(i);
                }
                if (SM[i].nospace && SM[i].rwnd.size > 0) SM[i].nospace = 0; // If space left, reset nospace
            }
            sem_signal_m(i);
        }

        if (max_fd < 0) // If nothing, then sleep
        {
            sleep_ms(50);
            continue;
        }

        struct timeval time_out; // Set timeout struct
        time_out.tv_sec = 0;
        time_out.tv_usec = 100000;
        readfds = masterfds;
        int ready = select(max_fd + 1, &readfds, NULL, NULL, &time_out); // Wait for any fd
        if (ready <= 0) continue;

        for (int i = 0; i < NUM_SOCKET; i++) 
        {
            sem_wait_m(i); // Acquire lock
            if (SM[i].status == BOUND && SM[i].udp_sockfd != -1 && FD_ISSET(SM[i].udp_sockfd, &readfds)) // Check if socket bound and if message came on this udp
            {
                ktp_packet_t wire;
                struct sockaddr_in from;
                socklen_t from_len = sizeof(from);
                ssize_t n = recvfrom(SM[i].udp_sockfd, &wire, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*)&from, &from_len); // Receive packet

                if (n >= (ssize_t)sizeof(ktp_packet_header_t) && remote_matches(&from, &SM[i].remote_addr)) // If remote matches
                {
                    ktp_packet_t pkt = wire;
                    packet_wire_to_host(&pkt); // Convert format

                    if (!drop_message(loss_probability)) // Check if Drop Message, if not continue
                    {
                        if (pkt.header.flags & FLAG_ACK) handle_ack_locked(i, &pkt); // If ack
                        else handle_data_locked(i, &pkt); // If data
                    }
                }
            }
            sem_signal_m(i); // Release Lock
        }
    }
    return NULL;
}

static void* thread_s(void* arg) // Thread S (Sending)
{
    (void)arg;
    while (running) 
    {
        sleep_ms(T * 500); // Sleep 

        for (int idx = 0; idx < NUM_SOCKET; idx++) 
        {
            sem_wait_m(idx); // Acquire lock
            if (SM[idx].status != BOUND)  // If not bound continue
            {
                sem_signal_m(idx);
                continue;
            }

            if (SM[idx].fast_retransmit_in_progress) // If fast retransmit in progress
            {
                int missing_seq = SM[idx].peer_ack_seq_num + 1;
                int pos = find_send_pos_by_seq(&SM[idx], missing_seq);
                if (pos != -1) send_data_locked(idx, pos, missing_seq, 1);
                SM[idx].fast_retransmit_in_progress = 0;
            }

            struct timespec now;
            clock_gettime(CLOCK_MONOTONIC, &now);
            for (int pos = 0; pos < BUFFER_SIZE; pos++) 
            {
                if (SM[idx].send_state[pos] == S_UNACKED && time_elapsed_ns(&SM[idx].last_send_time[pos], &now)) // If timeout
                {
                    on_timeout_locked(idx);
                    send_data_locked(idx, pos, SM[idx].swnd.unack_seq_num[pos], 1);
                }
            }

            // Congestion control
            int effective_wnd = (int)SM[idx].cwnd;
            if (effective_wnd < 1) effective_wnd = 1;
            if (effective_wnd > SM[idx].swnd.size) effective_wnd = SM[idx].swnd.size;
            if (effective_wnd > BUFFER_SIZE) effective_wnd = BUFFER_SIZE;

            int unack_cnt = count_unacked(&SM[idx]);
            if (effective_wnd == 0 && unack_cnt == 0) effective_wnd = 1;
            for (int seq_num = SM[idx].peer_ack_seq_num + 1; seq_num < SM[idx].next_send_seq_num && unack_cnt < effective_wnd; seq_num++) 
            {
                int pos = find_queued_send_pos_by_seq(&SM[idx], seq_num);
                if (pos != -1 && SM[idx].send_state[pos] == S_TO_SEND) 
                {
                    send_data_locked(idx, pos, seq_num, 0);
                    unack_cnt++;
                }
            }
            sem_signal_m(idx); // Relase lock
        }
    }
    return NULL;
}

static void* thread_gc(void* arg) // Garbage Collector
{
    (void)arg;
    while (running) 
    {
        sleep(3);
        for (int i = 0; i < NUM_SOCKET; i++) 
        {
            sem_wait_m(i);
            if (SM[i].status != FREE && SM[i].owner_pid > 0) // If socket not free and pid > 0
            {
                if (kill(SM[i].owner_pid, 0) == -1 && errno == ESRCH) // If no reply on signal, mark it as to close
                {
                    SM[i].status = TO_CLOSE;
                }
            }
            sem_signal_m(i);
        }
    }
    return NULL;
}

int main(void) 
{
    // set signals
    signal(SIGINT, handle_signal_exit);
    signal(SIGTERM, handle_signal_exit);
    const char* seed_env = getenv("KTP_RANDOM_SEED");
    srand(seed_env ? (unsigned int)strtoul(seed_env, NULL, 10) : 1U);
    const char* loss_env = getenv("KTP_LOSS_PROB");
    if (loss_env) 
    {
        float configured = strtof(loss_env, NULL);
        if (configured >= 0.0f && configured <= 1.0f) loss_probability = configured;
    }

    // Set all IPC resources
    int shmkey = ftok(FTOK_PATH, SHM_PROJ_ID);
    if (shmkey == -1) 
    {
        perror("ftok failed");
        exit(EXIT_FAILURE);
    }
    int stale_shm = shmget(shmkey, 0, 0);
    if (stale_shm != -1) shmctl(stale_shm, IPC_RMID, 0);

    int semkey = ftok(FTOK_PATH, SEM_PROJ_ID);
    if (semkey == -1) 
    {
        perror("ftok failed");
        exit(EXIT_FAILURE);
    }
    int stale_sem = semget(semkey, 0, 0);
    if (stale_sem != -1) semctl(stale_sem, 0, IPC_RMID, 0);

    shmid_global = shmget(shmkey, sizeof(ksocket_t) * NUM_SOCKET, IPC_CREAT | IPC_EXCL | 0666);
    if (shmid_global == -1) 
    {
        perror("shmget failed");
        exit(EXIT_FAILURE);
    }

    SM = (ksocket_t*)shmat(shmid_global, NULL, 0);
    if (SM == (void*)-1) 
    {
        perror("shmat failed");
        cleanup_ipc();
        exit(EXIT_FAILURE);
    }

    semid = semget(semkey, NUM_SOCKET, IPC_CREAT | IPC_EXCL | 0666);
    if (semid == -1) 
    {
        perror("semget failed");
        cleanup_ipc();
        exit(EXIT_FAILURE);
    }
    semid_global = semid;

    memset(SM, 0, sizeof(ksocket_t) * NUM_SOCKET);
    for (int i = 0; i < NUM_SOCKET; i++) 
    {
        SM[i].udp_sockfd = -1;
        reset_socket(&SM[i]);
        union semun arg;
        arg.val = 1;
        if (semctl(semid, i, SETVAL, arg) == -1) 
        {
            perror("semctl SETVAL failed");
            cleanup_ipc();
            exit(EXIT_FAILURE);
        }
    }

    printf("KTP middleware daemon started. loss_prob=%.3f timeout=%ds sockets=%d buffer=%d\n", (double)loss_probability, T, NUM_SOCKET, BUFFER_SIZE);
    fflush(stdout);

    // Set threads
    pthread_t r_thread_id, s_thread_id, gc_thread_id;
    if (pthread_create(&r_thread_id, NULL, thread_r, NULL) != 0 || pthread_create(&s_thread_id, NULL, thread_s, NULL) != 0 || pthread_create(&gc_thread_id, NULL, thread_gc, NULL) != 0) 
    {
        perror("pthread_create failed");
        cleanup_ipc();
        exit(EXIT_FAILURE);
    }

    pthread_join(r_thread_id, NULL);
    pthread_join(s_thread_id, NULL);
    pthread_join(gc_thread_id, NULL);
    cleanup_ipc();
    return 0;
}
