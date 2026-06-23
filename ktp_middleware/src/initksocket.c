#define _POSIX_C_SOURCE 200809L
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
#include <sys/types.h>
#include "ksocket.h"
#include <sys/select.h>
#include <signal.h>
#include <math.h>

ksocket_t* SM;
int semid;
int shmid_global = -1;
int semid_global = -1;

void cleanup_ipc(int signum) {
    if (semid_global != -1) semctl(semid_global, 0, IPC_RMID, 0);
    if (shmid_global != -1) shmctl(shmid_global, IPC_RMID, 0);
    exit(0);
}

static void sem_wait_m(int semid, int semnum) {
    struct sembuf sb = {semnum, -1, 0};
    if (semop(semid, &sb, 1) == -1) {
        perror("semop wait failed");
        exit(EXIT_FAILURE);
    }
}

static void sem_signal_m(int semid, int semnum) {
    struct sembuf sb = {semnum, 1, 0};
    if (semop(semid, &sb, 1) == -1) {
        perror("semop signal failed");
        exit(EXIT_FAILURE);
    }
}

// Function to generate the sack mask
uint32_t generate_sack_mask(ksocket_t* sock) {
    uint32_t mask = 0;
    int base = sock->last_ack_seq_num;
    for (int i = 0; i < 32; i++) {
        int seq = base + 1 + i;
        if (sock->recv_state[seq % BUFFER_SIZE] == R_OUT_OF_ORDER) {
            mask |= (1U << i);
        }
    }
    return mask;
}

void reset_socket(ksocket_t* sock) {
    if (sock->udp_sockfd != -1) close(sock->udp_sockfd);
    sock->status = FREE;
    sock->owner_pid = -1;
    sock->udp_sockfd = -1;
    memset(&sock->local_addr, 0, sizeof(struct sockaddr_in));
    memset(&sock->remote_addr, 0, sizeof(struct sockaddr_in));

    memset(sock->send_buffer, 0, sizeof(sock->send_buffer));
    sock->send_write_pos = 1;
    sock->send_size_left = BUFFER_SIZE;
    sock->swnd.size = BUFFER_SIZE;
    sock->next_send_seq_num = 1;
    
    // Initial CC states
    sock->cwnd = 1.0;
    sock->ssthresh = (float)(BUFFER_SIZE);
    sock->dupACKcount = 0;
    sock->cc_state = CC_SLOW_START;
    sock->fast_retransmit_in_progress = 0;

    for (int j = 0; j < BUFFER_SIZE; j++) {
        sock->swnd.unack_seq_num[j] = -1;
        sock->send_state[j] = S_FREE;
        sock->last_send_time[j].tv_sec = 0;
        sock->last_send_time[j].tv_nsec = 0;
        sock->send_msg_size[j] = 0;
    }

    memset(sock->receive_buffer, 0, sizeof(sock->receive_buffer));
    sock->receive_read_pos = 1;
    sock->receive_size_left = BUFFER_SIZE;
    sock->rwnd.size = BUFFER_SIZE;
    sock->last_ack_seq_num = 0;
    for (int j = 0; j < BUFFER_SIZE; j++) {
        sock->rwnd.unack_seq_num[j] = -1;
        sock->recv_state[j] = R_FREE;
        sock->rcv_msg_size[j] = 0;
    }
    sock->nospace = 0;
}

void* thread_r(void* arg) {
    fd_set readfds, masterfds;
    int max_fd = FD_SETSIZE - 1;
    FD_ZERO(&masterfds);
    
    // Add arrays to track peer ACK for dupACK logic
    int last_ack_from_peer[NUM_SOCKET] = {0};

    while(1) {        
        for (int i = 0; i < NUM_SOCKET; i++) {
        sem_wait_m(semid, i);
            if (SM[i].status == TO_CREATE) {
                int udpfd = socket(AF_INET, SOCK_DGRAM, 0);
                if (udpfd == -1) {
                    SM[i].status = FREE;
                } else {
                    int reuse = 1;
                    setsockopt(udpfd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
                    FD_SET(udpfd, &masterfds);
                    SM[i].udp_sockfd = udpfd;
                    SM[i].status = CREATED;
                }
            }
            else if (SM[i].status == TO_CLOSE) {
                FD_CLR(SM[i].udp_sockfd, &masterfds);
                reset_socket(&SM[i]);
                last_ack_from_peer[i] = 0;
            }
            else if (SM[i].status == TO_BIND) {
                int b = bind(SM[i].udp_sockfd, (struct sockaddr*)&SM[i].local_addr, sizeof(struct sockaddr_in));
                if (b == -1) {
                    SM[i].status = CREATED;
                } else {
                    SM[i].status = BOUND;
                }
            }
        sem_signal_m(semid, i);
        }

        for (int i = 0; i < NUM_SOCKET; i++) {
            sem_wait_m(semid, i);
                if(!SM[i].nospace && SM[i].rwnd.size != 0) {
                    sem_signal_m(semid, i);
                    continue;
                }
                
                int ackToSend = SM[i].last_ack_seq_num;
                while (SM[i].recv_state[(ackToSend + 1) % BUFFER_SIZE] == R_OUT_OF_ORDER) {
                    SM[i].recv_state[(ackToSend + 1) % BUFFER_SIZE] = R_READABLE;
                    ackToSend++;
                }
                SM[i].last_ack_seq_num = ackToSend;

                ktp_packet_t pkt;
                memset(&pkt, 0, sizeof(pkt));
                pkt.header.flags = FLAG_ACK;
                pkt.header.ack_num = ackToSend;
                pkt.header.sack_mask = generate_sack_mask(&SM[i]);
                pkt.header.rwnd = SM[i].rwnd.size;
                
                sendto(SM[i].udp_sockfd, &pkt, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*)&SM[i].remote_addr, sizeof(SM[i].remote_addr));
            sem_signal_m(semid, i);
        }

        struct timeval time_out;
        time_out.tv_sec = 0;
        time_out.tv_usec = 100000;
        readfds = masterfds;
        int ready = select(max_fd + 1, &readfds, NULL, NULL, &time_out);
        
        if (ready <= 0) continue;

        for (int i = 0; i < NUM_SOCKET; i++) {
            sem_wait_m(semid, i);
                if (SM[i].udp_sockfd != -1 && FD_ISSET(SM[i].udp_sockfd, &readfds)) {
                    ktp_packet_t pkt;
                    recvfrom(SM[i].udp_sockfd, &pkt, UDP_DATAGRAM_SIZE, 0, NULL, NULL);
                    
                    if (drop_message(p)) {
                        sem_signal_m(semid, i);
                        continue;
                    }
                    
                    if (pkt.header.flags & FLAG_ACK) {
                        uint32_t ack_num = pkt.header.ack_num;
                        SM[i].swnd.size = pkt.header.rwnd;
                        
                        // Congestion Control (Reno)
                        if (ack_num == last_ack_from_peer[i]) {
                            SM[i].dupACKcount++;
                            if (SM[i].dupACKcount == 3) {
                                SM[i].ssthresh = (SM[i].cwnd / 2.0f > 2.0f) ? (SM[i].cwnd / 2.0f) : 2.0f;
                                SM[i].cwnd = SM[i].ssthresh + 3.0f;
                                SM[i].cc_state = CC_FAST_RECOVERY;
                                SM[i].fast_retransmit_in_progress = 1;
                            } else if (SM[i].dupACKcount > 3 && SM[i].cc_state == CC_FAST_RECOVERY) {
                                SM[i].cwnd += 1.0f;
                            }
                        } else if (ack_num > last_ack_from_peer[i]) {
                            SM[i].dupACKcount = 0;
                            if (SM[i].cc_state == CC_FAST_RECOVERY) {
                                SM[i].cwnd = SM[i].ssthresh;
                                SM[i].cc_state = CC_CONGESTION_AVOIDANCE;
                                SM[i].fast_retransmit_in_progress = 0;
                            } else if (SM[i].cc_state == CC_SLOW_START) {
                                SM[i].cwnd += 1.0f;
                                if (SM[i].cwnd >= SM[i].ssthresh) {
                                    SM[i].cc_state = CC_CONGESTION_AVOIDANCE;
                                }
                            } else if (SM[i].cc_state == CC_CONGESTION_AVOIDANCE) {
                                SM[i].cwnd += 1.0f / (int)SM[i].cwnd;
                            }
                            last_ack_from_peer[i] = ack_num;
                        }

                        // Clean acknowledged elements (Cumulative)
                        for (int pos = 0; pos < BUFFER_SIZE; pos++) {
                            if (SM[i].swnd.unack_seq_num[pos] != -1 && SM[i].swnd.unack_seq_num[pos] <= ack_num) {
                                SM[i].send_state[pos] = S_FREE;
                                SM[i].swnd.unack_seq_num[pos] = -1;
                                SM[i].send_size_left++;
                            }
                        }
                        
                        // Process SACK
                        uint32_t mask = pkt.header.sack_mask;
                        for (int bit = 0; bit < 32; bit++) {
                            if (mask & (1U << bit)) {
                                uint32_t sacked_seq = ack_num + 1 + bit;
                                // We don't mark it S_FREE because sliding window can't move over missing packets,
                                // but we could avoid retransmitting it. Let's just track it internally if needed,
                                // but with fast retransmit, SACK helps thread_s skip sacked packets.
                                // For simplicity, we just keep stringently tracking dupacks.
                            }
                        }

                        if(ack_num + 1 > SM[i].next_send_seq_num) {
                            SM[i].next_send_seq_num = ack_num + 1;
                        }
                    } 
                    else {
                        // Data packet received
                        int seq_num = pkt.header.seq_num;
                        int msg_size = pkt.header.msg_size;
                        
                        // Regardless of what happens, we need to send an ACK back
                        int send_ack = 1;
                        
                        if (SM[i].recv_state[seq_num % BUFFER_SIZE] == R_FREE) {
                            if (seq_num > SM[i].last_ack_seq_num) {
                                // New sequence number
                                SM[i].recv_state[seq_num % BUFFER_SIZE] = R_OUT_OF_ORDER;
                                SM[i].rwnd.unack_seq_num[seq_num % BUFFER_SIZE] = seq_num;
                                memcpy(SM[i].receive_buffer[seq_num % BUFFER_SIZE], pkt.payload, MSG_SIZE);
                                SM[i].rcv_msg_size[seq_num % BUFFER_SIZE] = msg_size;
                                SM[i].receive_size_left--;
                                SM[i].rwnd.size = SM[i].receive_size_left;
                                if(SM[i].rwnd.size == 0) SM[i].nospace = 1;
                                else SM[i].nospace = 0;
                            }
                        }
                        
                        // Try to advance cumulative ACK pointer
                        int ackToSend = SM[i].last_ack_seq_num;
                        while (SM[i].recv_state[(ackToSend + 1) % BUFFER_SIZE] == R_OUT_OF_ORDER) {
                            SM[i].recv_state[(ackToSend + 1) % BUFFER_SIZE] = R_READABLE;
                            ackToSend++;
                        }
                        SM[i].last_ack_seq_num = ackToSend;
                        
                        if (send_ack) {
                            ktp_packet_t ack_pkt;
                            memset(&ack_pkt, 0, sizeof(ack_pkt));
                            ack_pkt.header.flags = FLAG_ACK;
                            ack_pkt.header.ack_num = ackToSend;
                            ack_pkt.header.sack_mask = generate_sack_mask(&SM[i]);
                            ack_pkt.header.rwnd = SM[i].rwnd.size;
                            sendto(SM[i].udp_sockfd, &ack_pkt, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*)&SM[i].remote_addr, sizeof(SM[i].remote_addr));
                        }
                    }
                }
            sem_signal_m(semid, i);
        }
    }
}

void* thread_s(void* arg) {
    while(1) {
        struct timespec sleep_t;
        sleep_t.tv_sec = (T * 500) / 1000;
        sleep_t.tv_nsec = ((T * 500) % 1000) * 1000000L;
        nanosleep(&sleep_t, NULL);

        for(int ktp_fd = 0; ktp_fd < NUM_SOCKET; ktp_fd++) {
            sem_wait_m(semid, ktp_fd);

            if(SM[ktp_fd].status == FREE || SM[ktp_fd].status != BOUND) {
                sem_signal_m(semid, ktp_fd);
                continue;
            }

            // CC variables limits our max unacked flights
            int effective_wnd = (int)SM[ktp_fd].cwnd < SM[ktp_fd].swnd.size ? (int)SM[ktp_fd].cwnd : SM[ktp_fd].swnd.size;
            if (effective_wnd == 0) effective_wnd = 1; // 1 MSS fallback
            
            // Fast Retransmit Trigger
            if (SM[ktp_fd].fast_retransmit_in_progress) {
                int pos = SM[ktp_fd].last_ack_seq_num % BUFFER_SIZE; 
                // Wait, S_UNACKED starts from next_send_seq_num. Actually, the exact packet missing is last_ack_from_peer + 1
                pos = (SM[ktp_fd].last_ack_seq_num + 1) % BUFFER_SIZE; // It should be in buffer
                if (SM[ktp_fd].send_state[pos] == S_UNACKED) {
                    ktp_packet_t pkt;
                    memset(&pkt, 0, sizeof(pkt));
                    pkt.header.seq_num = SM[ktp_fd].swnd.unack_seq_num[pos];
                    pkt.header.msg_size = SM[ktp_fd].send_msg_size[pos];
                    memcpy(pkt.payload, SM[ktp_fd].send_buffer[pos], MSG_SIZE);
                    sendto(SM[ktp_fd].udp_sockfd, &pkt, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*) &SM[ktp_fd].remote_addr, sizeof(SM[ktp_fd].remote_addr));
                    
                    struct timespec now;
                    clock_gettime(CLOCK_MONOTONIC, &now);
                    SM[ktp_fd].last_send_time[pos] = now;
                }
                SM[ktp_fd].fast_retransmit_in_progress = 0;
            }

            int pos = (SM[ktp_fd].next_send_seq_num) % BUFFER_SIZE;
            int unack_cnt = 0;
            int seq_num = SM[ktp_fd].next_send_seq_num;

            // Recount actually unacked before sending to respect window limit precisely
            for (int k=0; k<BUFFER_SIZE; k++) {
                if (SM[ktp_fd].send_state[k] == S_UNACKED) unack_cnt++;
            }

            for(int k = 0; k < BUFFER_SIZE; k++) {
                if(SM[ktp_fd].send_state[pos] == S_FREE) {
                    break;
                }
                
                if(SM[ktp_fd].send_state[pos] == S_UNACKED) {
                    struct timespec now;
                    clock_gettime(CLOCK_MONOTONIC, &now);
                    struct timespec t = SM[ktp_fd].last_send_time[pos];
                    long sec = now.tv_sec-t.tv_sec;
                    long nsec = now.tv_nsec-t.tv_nsec;
                    if (nsec < 0) { sec--; nsec += 1000000000L; }

                    if(1000000000L*sec + nsec > 1000000000L*T) {
                        // Timeout -> Congestion Collapse
                        SM[ktp_fd].ssthresh = (SM[ktp_fd].cwnd / 2.0f > 2.0f) ? (SM[ktp_fd].cwnd / 2.0f) : 2.0f;
                        SM[ktp_fd].cwnd = 1.0f;
                        SM[ktp_fd].dupACKcount = 0;
                        SM[ktp_fd].cc_state = CC_SLOW_START;

                        ktp_packet_t pkt;
                        memset(&pkt, 0, sizeof(pkt));
                        pkt.header.seq_num = SM[ktp_fd].swnd.unack_seq_num[pos];
                        pkt.header.msg_size = SM[ktp_fd].send_msg_size[pos];
                        memcpy(pkt.payload, SM[ktp_fd].send_buffer[pos], MSG_SIZE);
                        sendto(SM[ktp_fd].udp_sockfd, &pkt, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*) &SM[ktp_fd].remote_addr, sizeof(SM[ktp_fd].remote_addr));
                        SM[ktp_fd].last_send_time[pos] = now;
                    }
                } 
                else if(SM[ktp_fd].send_state[pos] == S_TO_SEND) {
                    if(unack_cnt < effective_wnd) {
                        struct timespec now;
                        clock_gettime(CLOCK_MONOTONIC, &now);
                        
                        ktp_packet_t pkt;
                        memset(&pkt, 0, sizeof(pkt));
                        pkt.header.seq_num = seq_num;
                        pkt.header.msg_size = SM[ktp_fd].send_msg_size[pos];
                        memcpy(pkt.payload, SM[ktp_fd].send_buffer[pos], MSG_SIZE);
                        sendto(SM[ktp_fd].udp_sockfd, &pkt, UDP_DATAGRAM_SIZE, 0, (struct sockaddr*) &SM[ktp_fd].remote_addr, sizeof(SM[ktp_fd].remote_addr));
                        
                        SM[ktp_fd].last_send_time[pos] = now;
                        unack_cnt++;
                        SM[ktp_fd].send_state[pos] = S_UNACKED;
                        SM[ktp_fd].swnd.unack_seq_num[pos] = seq_num;
                    }
                }
                pos = (pos+1) % BUFFER_SIZE;
                seq_num++;
            }
            sem_signal_m(semid, ktp_fd);
        }
    }
}

int main() {
    signal(SIGINT,  cleanup_ipc);
    signal(SIGTERM, cleanup_ipc);

    int shmkey = ftok(FTOK_PATH, SHM_PROJ_ID);
    int stale = shmget(shmkey, 0, 0);
    if (stale != -1) shmctl(stale, IPC_RMID, 0);

    int shmid = shmget(shmkey, sizeof(ksocket_t) * NUM_SOCKET, IPC_CREAT | IPC_EXCL | 0666);
    if (shmid == -1) { perror("shmget failed"); exit(EXIT_FAILURE); }
    shmid_global = shmid;
    
    SM = (ksocket_t*)shmat(shmid, NULL, 0);
    if (SM == (void*)-1) { perror("shmat failed"); exit(EXIT_FAILURE); }

    int semkey = ftok(FTOK_PATH, SEM_PROJ_ID);
    stale = semget(semkey, 0, 0);
    if (stale != -1) semctl(stale, 0, IPC_RMID, 0);

    semid = semget(semkey, NUM_SOCKET, IPC_CREAT | IPC_EXCL | 0666);
    if (semid == -1) { perror("semget failed"); exit(EXIT_FAILURE); }
    semid_global = semid;

    for(int i = 0; i < NUM_SOCKET; i++) {
        reset_socket(&SM[i]);
    }

    for(int i = 0; i < NUM_SOCKET; i++) {
        sem_signal_m(semid, i);
    }

    pid_t gc_pid = fork();
    if (gc_pid < 0) {
        perror("Fork failed for garbage collector");
        exit(EXIT_FAILURE);
    }
    else if (gc_pid == 0) {
        while (1) {
            sleep(3);
            for (int i = 0; i < NUM_SOCKET; i++) {
                sem_wait_m(semid, i);
                if (SM[i].status != FREE && SM[i].owner_pid > 0) {
                    if (kill(SM[i].owner_pid, 0) == -1 && errno == ESRCH) {
                        if (SM[i].udp_sockfd != -1) {
                            SM[i].status = TO_CLOSE;
                            while(SM[i].status != FREE) {
                                sem_signal_m(semid, i);
                                struct timespec req = {0, 100 * 1000};
                                nanosleep(&req, NULL);
                                sem_wait_m(semid, i);
                            }
                        }
                    }
                }
                sem_signal_m(semid, i);
            }
        }
        exit(0);
    }
    
    pthread_t r_thread_id, s_thread_id;
    pthread_create(&r_thread_id, NULL, thread_r, NULL);
    pthread_create(&s_thread_id, NULL, thread_s, NULL);
    pthread_join(r_thread_id, NULL);
    pthread_join(s_thread_id, NULL);
}