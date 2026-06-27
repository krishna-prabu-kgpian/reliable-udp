#include "ksocket.h"

// Set the sem shm id and key
const char FTOK_PATH[] = "/tmp";
const char SHM_PROJ_ID = 'M';
const char SEM_PROJ_ID = 'S';

// Define helper functions
static int sem_wait_lib(int semid, int semnum) 
{
    struct sembuf sb = {semnum, -1, 0};
    while (semop(semid, &sb, 1) == -1) 
    {
        if (errno == EINTR) continue;
        return -1;
    }
    return 0;
}

static int sem_signal_lib(int semid, int semnum) 
{
    struct sembuf sb = {semnum, 1, 0};
    while (semop(semid, &sb, 1) == -1) 
    {
        if (errno == EINTR) continue;
        return -1;
    }
    return 0;
}

static void sleep_ms(long ms) 
{
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {}
}

static int valid_ktp_fd(int ktp_fd) 
{
    return ktp_fd >= 0 && ktp_fd < NUM_SOCKET;
}

// Acquire Inter Process Communication Resources
static int get_ipc_resources(int* semid_ptr, ksocket_t** SM_ptr) 
{
    int shmkey = ftok(FTOK_PATH, SHM_PROJ_ID);
    if (shmkey == -1) return -1;
    int shmid = shmget(shmkey, sizeof(ksocket_t) * NUM_SOCKET, 0666);
    if (shmid == -1) 
    {
        errno = ENOENT;
        fprintf(stderr, "KTP middleware is not running. Start it first with ./bin/initksocket\n");
        return -1;
    }
    *SM_ptr = (ksocket_t*)shmat(shmid, NULL, 0);
    if (*SM_ptr == (void*)-1) return -1;
    int semkey = ftok(FTOK_PATH, SEM_PROJ_ID);
    if (semkey == -1) 
    {
        shmdt(*SM_ptr);
        return -1;
    }
    *semid_ptr = semget(semkey, NUM_SOCKET, 0666);
    if (*semid_ptr == -1) 
    {
        shmdt(*SM_ptr);
        errno = ENOENT;
        fprintf(stderr, "KTP middleware semaphore set is missing. Restart ./bin/initksocket\n");
        return -1;
    }
    return 0;
}

// Check if socket reaches a status, wait till it does. If it does not, timeout and make it free. 
static int wait_until_not_status(int semid, ksocket_t* SM, int ktp_fd, sockstatus_t state) 
{
    int waited_ms = 0;
    while (SM[ktp_fd].status == state) 
    {
        if (sem_signal_lib(semid, ktp_fd) == -1) return -1;
        sleep_ms(10);
        waited_ms += 10;
        if (waited_ms >= KTP_DAEMON_WAIT_TIMEOUT_SEC * 1000) 
        {
            if (sem_wait_lib(semid, ktp_fd) == -1) return -1;
            if (SM[ktp_fd].status == state) SM[ktp_fd].status = FREE;
            errno = ETIMEDOUT;
            return -1;
        }
        if (sem_wait_lib(semid, ktp_fd) == -1) return -1;
    }
    return 0;
}

// Check if ip and port matches
static int ip_and_port_match(const struct sockaddr_in* addr, const char* ip, int port) 
{
    struct in_addr expected;
    if (inet_pton(AF_INET, ip, &expected) != 1) return 0;
    return addr->sin_addr.s_addr == expected.s_addr && ntohs(addr->sin_port) == port;
}

// Checks if there is something pending to be sent or unacked
static int has_pending_send_locked(const ksocket_t* sock) 
{
    for (int i = 0; i < BUFFER_SIZE; i++) 
    {
        if (sock->send_state[i] == S_TO_SEND || sock->send_state[i] == S_UNACKED) return 1;
    }
    return 0;
}

// Initializes congestion control state, and puts it in slow start
void init_cc_state(ksocket_t* sock) 
{
    if (!sock) return;
    sock->cwnd = 1.0f;
    sock->ssthresh = (float)BUFFER_SIZE;
    sock->dupACKcount = 0;
    sock->cc_state = CC_SLOW_START;
    sock->fast_retransmit_in_progress = 0;
    sock->peer_ack_seq_num = 0;
}

// Library function to create socket
int k_socket(int domain, int type, int protocol) 
{
    (void)domain;
    (void)protocol;

    if (type != SOCK_KTP) 
    {
        errno = ESOCKET;
        return -1;
    }

    int semid;
    ksocket_t* SM;
    if (get_ipc_resources(&semid, &SM) < 0) return -1;

    int ktp_fd = -1;
    for (int i = 0; i < NUM_SOCKET; i++) 
    {
        if (sem_wait_lib(semid, i) == -1) // Did not succesfully get semaphore
        {
            shmdt(SM);
            return -1;
        }
        if (SM[i].status == FREE)  // If found free, mark it and break
        {
            ktp_fd = i;
            SM[i].status = TO_CREATE;
            SM[i].owner_pid = getpid();
            sem_signal_lib(semid, i);
            break;
        }
        sem_signal_lib(semid, i);
    }

    if (ktp_fd == -1) // If can't find socket
    {
        shmdt(SM);
        errno = ENOSPACE;
        return -1;
    }

    if (sem_wait_lib(semid, ktp_fd) == -1) // Acquire semid for socket which was free
    {
        shmdt(SM);
        return -1;
    }

    int status = 0;
    if (wait_until_not_status(semid, SM, ktp_fd, TO_CREATE) == -1) // Waits till status set by thread
    {
        status = -1;
    } 
    else if (SM[ktp_fd].status == FREE) // If the socket became FREE unexpectedly
    {
        errno = ECREATFAIL;
        status = -1;
    }

    // Release lock and return
    sem_signal_lib(semid, ktp_fd);
    shmdt(SM);
    return status == 0 ? ktp_fd : -1;
}

// Library function to bind
int k_bind(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char source_ip_addr[INET_ADDRSTRLEN], int source_port) 
{
    if (!valid_ktp_fd(ktp_fd)) // If ktp_fd is invalid
    {
        errno = EBADF;
        return -1;
    }

    int semid;
    ksocket_t* SM;
    if (get_ipc_resources(&semid, &SM) < 0) return -1;

    // Acquire locks
    if (sem_wait_lib(semid, ktp_fd) == -1) 
    {
        shmdt(SM);
        return -1;
    }

    if (SM[ktp_fd].status != CREATED || SM[ktp_fd].owner_pid != getpid()) // Check if socket was bound correctly or not
    {
        sem_signal_lib(semid, ktp_fd);
        shmdt(SM);
        errno = ENOTBOUND;
        return -1;
    }

    struct sockaddr_in local;
    struct sockaddr_in remote;
    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));

    local.sin_family = AF_INET;
    local.sin_port = htons(source_port);
    if (inet_pton(AF_INET, source_ip_addr, &local.sin_addr) != 1) // Check invalid val
    {
        sem_signal_lib(semid, ktp_fd);
        shmdt(SM);
        errno = EINVAL;
        return -1;
    }

    remote.sin_family = AF_INET;
    remote.sin_port = htons(destn_port);
    if (inet_pton(AF_INET, destn_ip_addr, &remote.sin_addr) != 1) // Check invalid val
    {
        sem_signal_lib(semid, ktp_fd);
        shmdt(SM);
        errno = EINVAL;
        return -1;
    }

    SM[ktp_fd].local_addr = local;
    SM[ktp_fd].remote_addr = remote;
    SM[ktp_fd].status = TO_BIND;

    int status = 0;
    if (wait_until_not_status(semid, SM, ktp_fd, TO_BIND) == -1) // Waits till thread binds socket
    {
        status = -1;
    } 
    else if (SM[ktp_fd].status != BOUND) // Checks for unexpected error
    {
        errno = EBINDFAIL;
        status = -1;
    }

    // Release locks
    sem_signal_lib(semid, ktp_fd);
    shmdt(SM);
    return status;
}

// Library function for sending
int k_sendto(int ktp_fd, char destn_ip_addr[INET_ADDRSTRLEN], int destn_port, char* data, int data_size) 
{
    if (!valid_ktp_fd(ktp_fd)) // Check if ktp_fd was valid or not
    {
        errno = EBADF;
        return -1;
    }
    if (!data || data_size <= 0 || data_size > MSG_SIZE) // If data is empty or too big or invalid val
    {
        errno = EMSGSIZE;
        return -1;
    }

    int semid;
    ksocket_t* SM;
    if (get_ipc_resources(&semid, &SM) < 0) return -1; // Acquire IPC resources

    if (sem_wait_lib(semid, ktp_fd) == -1) // Acquire lock
    {
        shmdt(SM);
        return -1;
    }

    int status;
    // Check if bound
    if (SM[ktp_fd].status != BOUND || SM[ktp_fd].owner_pid != getpid() || !ip_and_port_match(&SM[ktp_fd].remote_addr, destn_ip_addr, destn_port)) 
    {
        errno = ENOTBOUND;
        status = -1;
    } 
    else if (SM[ktp_fd].send_size_left <= 0) // Check if size left
    {
        errno = ENOSPACE;
        status = -1;
    } 
    else 
    {
        int pos = SM[ktp_fd].send_write_pos;
        memcpy(SM[ktp_fd].send_buffer[pos], data, (size_t)data_size); // Fill data
        if (data_size < MSG_SIZE) // If space left
        {
            memset(SM[ktp_fd].send_buffer[pos] + data_size, 0, (size_t)(MSG_SIZE - data_size));
        }
        // Mark socket as ready to send, and update sender buffer
        SM[ktp_fd].send_msg_size[pos] = data_size;
        SM[ktp_fd].send_state[pos] = S_TO_SEND;
        SM[ktp_fd].send_sacked[pos] = 0;
        SM[ktp_fd].swnd.unack_seq_num[pos] = SM[ktp_fd].next_send_seq_num++;
        SM[ktp_fd].send_write_pos = (pos + 1) % BUFFER_SIZE;
        SM[ktp_fd].send_size_left--;
        status = data_size;
    }

    // Signal and return
    sem_signal_lib(semid, ktp_fd);
    shmdt(SM);
    return status;
}

// Library function to receive
int k_recvfrom(int ktp_fd, char* data, int data_size, char source_ip_addr[INET_ADDRSTRLEN], int source_port) 
{
    if (!valid_ktp_fd(ktp_fd)) // If invalid ktp_fd
    {
        errno = EBADF;
        return -1;
    }
    if (!data || data_size <= 0) // If no data or invalid data
    {
        errno = EINVAL;
        return -1;
    }

    int semid;
    ksocket_t* SM;
    if (get_ipc_resources(&semid, &SM) < 0) return -1; // Acquire IPC Resources

    if (sem_wait_lib(semid, ktp_fd) == -1) // Acquire lock
    {
        shmdt(SM);
        return -1;
    }

    int retval = 0;
    // Check bound
    if (SM[ktp_fd].status != BOUND || SM[ktp_fd].owner_pid != getpid() || !ip_and_port_match(&SM[ktp_fd].remote_addr, source_ip_addr, source_port)) 
    {
        errno = ENOTBOUND;
        retval = -1;
    } 
    else if (SM[ktp_fd].recv_state[SM[ktp_fd].receive_read_pos] == R_READABLE) // Check if data is readable
    {
        int msg_size = SM[ktp_fd].rcv_msg_size[SM[ktp_fd].receive_read_pos];
        int copy_size = data_size > msg_size ? msg_size : data_size;
        memcpy(data, SM[ktp_fd].receive_buffer[SM[ktp_fd].receive_read_pos], (size_t)copy_size); // Extract memory
        // Mark buffer slot as free, and update buffer
        SM[ktp_fd].recv_state[SM[ktp_fd].receive_read_pos] = R_FREE;
        SM[ktp_fd].rwnd.unack_seq_num[SM[ktp_fd].receive_read_pos] = -1;
        SM[ktp_fd].rcv_msg_size[SM[ktp_fd].receive_read_pos] = 0;
        SM[ktp_fd].receive_read_pos = (SM[ktp_fd].receive_read_pos + 1) % BUFFER_SIZE;
        if (SM[ktp_fd].receive_size_left < BUFFER_SIZE) SM[ktp_fd].receive_size_left++;
        SM[ktp_fd].rwnd.size = SM[ktp_fd].receive_size_left;
        retval = copy_size;
    } 
    else 
    {
        errno = ENOMESSAGE;
        retval = -1;
    }

    // Release lock
    sem_signal_lib(semid, ktp_fd);
    shmdt(SM);
    return retval;
}

// Library function to close
int k_close(int ktp_fd) 
{
    if (!valid_ktp_fd(ktp_fd)) // If invalid ktp_fd
    {
        errno = EBADF;
        return -1;
    }

    int semid;
    ksocket_t* SM;
    if (get_ipc_resources(&semid, &SM) < 0) return -1; // Acquire IPC resources

    int waited_ms = 0;
    while (1) 
    {
        if (sem_wait_lib(semid, ktp_fd) == -1) // Acquire lock
        {
            shmdt(SM);
            return -1;
        }

        if (SM[ktp_fd].status == FREE) // If socket succesfully freed, return after releasing lock
        {
            sem_signal_lib(semid, ktp_fd);
            shmdt(SM);
            return 0;
        }
        if (SM[ktp_fd].owner_pid != getpid()) 
        {
            sem_signal_lib(semid, ktp_fd);
            shmdt(SM);
            errno = EBADF;
            return -1;
        }

        if (!has_pending_send_locked(&SM[ktp_fd])) // If no data pending to be sent, signal and break out of loop.
        {
            sem_signal_lib(semid, ktp_fd);
            break;
        }

        sem_signal_lib(semid, ktp_fd);
        if (waited_ms >= KTP_CLOSE_DRAIN_TIMEOUT_SEC * 1000) // If timeout on releasing lock
        {
            shmdt(SM);
            errno = ETIMEDOUT;
            return -1;
        }
        sleep_ms(100);
        waited_ms += 100;
    }

    // Keep the UDP socket alive briefly so the daemon can answer duplicate data retransmissions caused by a lost final ACK.
    sleep(KTP_CLOSE_LINGER_SEC);

    if (sem_wait_lib(semid, ktp_fd) == -1) 
    {
        shmdt(SM);
        return -1;
    }
    if (SM[ktp_fd].status != FREE) SM[ktp_fd].status = TO_CLOSE;

    waited_ms = 0;
    while (SM[ktp_fd].status != FREE) 
    {
        sem_signal_lib(semid, ktp_fd);
        if (waited_ms >= KTP_DAEMON_WAIT_TIMEOUT_SEC * 1000) 
        {
            shmdt(SM);
            errno = ETIMEDOUT;
            return -1;
        }
        sleep_ms(10);
        waited_ms += 10;
        if (sem_wait_lib(semid, ktp_fd) == -1) 
        {
            shmdt(SM);
            return -1;
        }
    }
    sem_signal_lib(semid, ktp_fd);
    shmdt(SM);
    return 0;
}

// Function to determine drop message
int drop_message(float P) 
{
    float x = (float)rand() / (float)RAND_MAX;
    return (x < P) ? 1 : 0;
}