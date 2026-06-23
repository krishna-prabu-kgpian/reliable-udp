#include "ksocket.h"

const char FTOK_PATH[] = "/tmp";
const char SHM_PROJ_ID = 'M';
const char SEM_PROJ_ID = 'S';

static void sem_wait(int semid, int semnum) {
    struct sembuf sb = {semnum, -1, 0};
    if (semop(semid, &sb, 1) == -1) {
        perror("semop wait failed");
        exit(EXIT_FAILURE);
    }
}

static void sem_signal(int semid, int semnum) {
    struct sembuf sb = {semnum, 1, 0};
    if (semop(semid, &sb, 1) == -1) {
        perror("semop signal failed");
        exit(EXIT_FAILURE);
    }
}

int get_ipc_resources(int* semid_ptr, ksocket_t** SM_ptr) {
    int shmkey = ftok(FTOK_PATH, SHM_PROJ_ID);
    int shmid = shmget(shmkey, sizeof(ksocket_t) * NUM_SOCKET, IPC_CREAT | 0666);
    if (shmid == -1) {
        perror("shmget failed");
        return -1;
    }
    *SM_ptr = (ksocket_t*)shmat(shmid, NULL, 0);
    if (*SM_ptr == (void*)-1) {
        perror("shmat failed");
        return -1;
    }

    int semkey = ftok(FTOK_PATH, SEM_PROJ_ID);
    *semid_ptr = semget(semkey, NUM_SOCKET, IPC_CREAT | 0666);
    if (*semid_ptr == -1) {
        perror("semget failed");
        return -1;
    }
    return 0;
}

int k_socket(int domain, int type, int protocol) {
    DEBUG_PRINT("[Library: k_socket] Attempting to create socket.\n");
    if (type != SOCK_KTP) {
        errno = ESOCKET;
        DEBUG_PRINT("[Library: k_socket] Wrong socket type specified.\n");
        return -1;
    }
    int semid;
    ksocket_t* SM;
    if(get_ipc_resources(&semid, &SM) < 0) return -1;
    int status = 0;
    int ktp_fd = -1;

    int y = 0;
    for (int i = 0; i < NUM_SOCKET; i++) {
        sem_wait(semid, i);
        if (SM[i].status == FREE) {
            y = 1;
            ktp_fd = i;
            SM[i].status = TO_CREATE;
            SM[i].owner_pid = getpid();
            sem_signal(semid, i);
            break;
        }
        sem_signal(semid, i);
    }
    if (y == 0) {
        DEBUG_PRINT("[Library: k_socket] No Space Available for new socket.\n");
        errno = ENOSPACE;
        status = -1;
        shmdt(SM);
        return status;
    }
    sem_wait(semid, ktp_fd);
    while(SM[ktp_fd].status == TO_CREATE) {
        sem_signal(semid, ktp_fd);
        struct timespec req = {0, 100 * 1000};
        nanosleep(&req, NULL);
        sem_wait(semid, ktp_fd);
    }
    if (SM[ktp_fd].status == FREE) {
        DEBUG_PRINT("[Library: k_socket] Socket Creation Failed for ktp_fd = %d.\n", ktp_fd);
        errno = ECREATFAIL;
        status = -1;
    }
    sem_signal(semid, ktp_fd);
    shmdt(SM);
    DEBUG_PRINT("[Library: k_socket] Socket Created Succesfully, ktp_fd = %d\n", ktp_fd);
    if (status == 0) return ktp_fd;
    else return status;
}

int k_bind(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char source_ip_addr[INET_ADDRSTRLEN], int source_port) {
    DEBUG_PRINT("[Library: k_bind] Attempting to bind socket ktp_fd = %d.\n", ktp_fd);
    int semid;
    ksocket_t* SM;
    if(get_ipc_resources(&semid, &SM) < 0) return -1;
    int status = 0;
    sem_wait(semid, ktp_fd);
    struct sockaddr_in local, remote;
    
    remote.sin_port = htons(destn_port);
    remote.sin_family = AF_INET;
    inet_pton(AF_INET, destn_ip_addr, &remote.sin_addr);

    local.sin_port = htons(source_port);
    local.sin_family = AF_INET;
    inet_pton(AF_INET, source_ip_addr, &local.sin_addr);

    SM[ktp_fd].local_addr = local;
    SM[ktp_fd].remote_addr = remote;

    SM[ktp_fd].status = TO_BIND;
    while(SM[ktp_fd].status == TO_BIND) {
        sem_signal(semid, ktp_fd);
        struct timespec req = {0, 100 * 1000};
        nanosleep(&req, NULL);
        sem_wait(semid, ktp_fd);
    }
    if (SM[ktp_fd].status == CREATED) {
        DEBUG_PRINT("[Library: k_bind] Bind Failed for ktp_fd = %d.\n", ktp_fd);
        errno = EBINDFAIL;
        status = -1;
    } else {
        DEBUG_PRINT("[Library: k_bind] Bind succesful for ktp_fd = %d.\n", ktp_fd);
    }
    sem_signal(semid, ktp_fd);
    shmdt(SM);
    return status;
}

int k_sendto(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char* data, int data_size) {
    int semid;
    ksocket_t* SM;
    if(get_ipc_resources(&semid, &SM) < 0) return -1;
    int status = 0;
    sem_wait(semid, ktp_fd);
    if (strcmp(inet_ntoa(SM[ktp_fd].remote_addr.sin_addr), destn_ip_addr) != 0 || 
        (destn_port != ntohs(SM[ktp_fd].remote_addr.sin_port))) {
        errno = ENOTBOUND;
        status = -1;
    } else {
        if (SM[ktp_fd].send_size_left == 0) {
            errno = ENOSPACE;
            status = -1;
        } else if (data_size <= MSG_SIZE && data_size > 0) {
            memcpy(SM[ktp_fd].send_buffer[SM[ktp_fd].send_write_pos], data, data_size);
            SM[ktp_fd].send_msg_size[SM[ktp_fd].send_write_pos] = data_size;
            SM[ktp_fd].send_state[SM[ktp_fd].send_write_pos] = S_TO_SEND;
            SM[ktp_fd].send_write_pos = (SM[ktp_fd].send_write_pos + 1) % BUFFER_SIZE;
            SM[ktp_fd].send_size_left--;
            status = data_size;
        } else {
            errno = EMSGSIZE;
            status = -1;
        }
    }
    sem_signal(semid, ktp_fd);
    shmdt(SM);
    return status;
}

int k_recvfrom(int ktp_fd, char* data, int data_size, char source_ip_addr[INET_ADDRSTRLEN], int source_port) {
    int semid;
    ksocket_t* SM;
    if(get_ipc_resources(&semid, &SM) < 0) return -1;
    int retval = 0;
    sem_wait(semid, ktp_fd);
    if (strcmp(inet_ntoa(SM[ktp_fd].remote_addr.sin_addr), source_ip_addr) != 0 || 
        (source_port != ntohs(SM[ktp_fd].remote_addr.sin_port))) {
        errno = ENOTBOUND;
        retval = -1;
    }
    if (retval == 0) {
        if (SM[ktp_fd].recv_state[SM[ktp_fd].receive_read_pos] == R_READABLE) {
            int msg_size = SM[ktp_fd].rcv_msg_size[SM[ktp_fd].receive_read_pos];
            int copy_size = (data_size > msg_size) ? msg_size : data_size; 
            memcpy(data, SM[ktp_fd].receive_buffer[SM[ktp_fd].receive_read_pos], copy_size);
            SM[ktp_fd].recv_state[SM[ktp_fd].receive_read_pos] = R_FREE;
            retval = copy_size;
            SM[ktp_fd].receive_read_pos = (SM[ktp_fd].receive_read_pos + 1) % BUFFER_SIZE;
            SM[ktp_fd].receive_size_left++;
            SM[ktp_fd].rwnd.size = SM[ktp_fd].receive_size_left;
        } else {
            retval = -1;
            errno = ENOMESSAGE;
        }
    }
    sem_signal(semid, ktp_fd);
    shmdt(SM);
    return retval;
}

int k_close(int ktp_fd) {
    int semid;
    ksocket_t* SM;
    if(get_ipc_resources(&semid, &SM) < 0) return -1;

    sem_wait(semid, ktp_fd);
    SM[ktp_fd].status = TO_CLOSE;
    while(SM[ktp_fd].status != FREE) {
        sem_signal(semid, ktp_fd);
        struct timespec req = {0, 100 * 1000};
        nanosleep(&req, NULL);
        sem_wait(semid, ktp_fd);
    }
    sem_signal(semid, ktp_fd);
    shmdt(SM);
    return 0;
}

int drop_message(float P) {
    float x = (float) rand() / (float) RAND_MAX;
    return (x < P) ? 1 : 0;
}