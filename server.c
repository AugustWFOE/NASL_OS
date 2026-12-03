#define LONESHA256_STATIC
#include "lonesha256.h"
#include "messages.h"
#include "hashtable.h"
#include "hashtable.c"

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

#include <stdint.h>
#include <string.h>
#include <endian.h>
#include <semaphore.h>
#include <math.h>

#include <errno.h>

#include <stdatomic.h>
#include <stdbool.h>

// sem_t thread_slots;

void *adventurer(void *client); // answeringMachine
uint64_t loneshaSolver(uint64_t start, uint64_t end, const uint8_t *target_hash);
int checkRequestSize(int client_fd, uint8_t *req_buf);

_Atomic uint64_t hash_counter = 0;
#define CHUNK_SIZE 10000


bool claim_uncharted(uint64_t *start){
    uint64_t current = atomic_load(&hash_counter);

    while (1)
    {
        if (current > UINT64_MAX - CHUNK_SIZE){ // Need to check if it would overflow
            return false;                       // Notably
        }

        bool success = atomic_compare_exchange_weak( // Attempting to reserve the chunk
            &hash_counter,
            &current,
            current + CHUNK_SIZE
        );

        if (success)
        {
            *start = current;         // If unsuccessful, current is automatically updated
            return true;              // with the latest value of hash_counter.
        }


    }
}

struct request
{
    uint64_t start;
    uint64_t end;
    uint8_t hash[32];
    uint8_t prio;
    int client_fd;
};
struct QueueNode
{
    struct request *data;
    struct QueueNode *next;
};

struct PriorityQueue
{
    struct QueueNode *head;
    struct QueueNode *tail;
};

struct PriorityQueue queues[16] = {0};

int requestScheduler(struct request *req);
struct request *getRequest(void);
int isQueueEmpty(void);

#define MAX_THREADS 4
pthread_t party[MAX_THREADS]; //(workers)

pthread_mutex_t quest_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t quest_available = PTHREAD_COND_INITIALIZER;

pthread_mutex_t database_mutex = PTHREAD_MUTEX_INITIALIZER;

// pthread_mutex_t answer_mutex = PTHREAD_MUTEX_INITIALIZER;

HashTable database = {0};

int main(int argc, char *argv[])
{
    // Makes sure that the hashtable can only be created ones
    // otherwise it will create a memory leak.
    // The hashtable is initialized with 1024 buckets
    if (database.buckets == NULL)
    {
        if (create_hashtable(&database, 1024) != 0)
        {
            return 1;
        }
    }

    if (argc < 2)
    {
        printf("Please provide port number");
        return 1;
    };

    // if (sem_init(&thread_slots, 0, MAX_THREADS) == -1)
    // {
    //     perror("sem_init");
    //     return 1;
    // }

    uint16_t port_number = (uint16_t)atoi(argv[1]); // Perhaps this should be validated

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (server_fd == -1)
    {
        perror("socket");
        return 1;
    }

    struct sockaddr_in address;

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port_number);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1)
    {
        perror("bind");
        close(server_fd);
        return 1;
    }

    if (listen(server_fd, 10) == -1)
    {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("Server listening on port %u\n", port_number);

    for (int i = 0; i < MAX_THREADS; i++)
    {
        pthread_create(&party[i], NULL, adventurer, NULL);
    } // Should probably handle errors

    printf("Party (workers) created!");

    while (1)
    {
        int client_fd = accept(server_fd, NULL, NULL);

        if (client_fd == -1)
        {
            perror("accept");
            continue;
        }

        printf("Client connected!\n");

        uint8_t req_buf[PACKET_REQUEST_SIZE];

        if (checkRequestSize(client_fd, req_buf) != 1)
        {
            close(client_fd);
            continue;
        }
        printf("Request successfully received!\n");

        uint64_t start_net, end_net;
        memcpy(&start_net, &req_buf[PACKET_REQUEST_START_OFFSET], sizeof(uint64_t));
        memcpy(&end_net, &req_buf[PACKET_REQUEST_END_OFFSET], sizeof(uint64_t));

        uint8_t priority = req_buf[PACKET_REQUEST_PRIO_OFFSET];

        struct request *newrequest = malloc(sizeof(struct request));

        if (newrequest == NULL)
        {
            perror("malloc");
            close(client_fd);
            continue;
        }

        newrequest->start = be64toh(start_net);
        newrequest->end = be64toh(end_net);
        newrequest->client_fd = client_fd;
        newrequest->prio = priority;
        memcpy(
            newrequest->hash, &req_buf[PACKET_REQUEST_HASH_OFFSET], 32);

        // Priotime?
        pthread_mutex_lock(&quest_mutex);

        requestScheduler(newrequest);

        pthread_cond_signal(&quest_available);

        pthread_mutex_unlock(&quest_mutex);

        // Right now creating threads at the beginning

        // sem_wait(&thread_slots);

        // if (pthread_create(&thread, NULL, adventurer, getRequest()) != 0)
        // {
        //     perror("pthread_create");

        //     sem_post(&thread_slots);

        //     close(client_fd);
        //     free(newrequest);
        // }
        // else
        // {
        //     pthread_detach(thread);
        // }
    }

    close(server_fd);
    return 0;
}

void *adventurer(void *arg)
{

    (void)arg;

    while (1)
    {

        pthread_mutex_lock(&quest_mutex);

        if (!isQueueEmpty())
        {

            struct request *quest = getRequest();

        pthread_mutex_unlock(&quest_mutex);

        printf("Quest accepted!\n");

        uint64_t answer;
        int found_answer = 0;

        pthread_mutex_lock(&database_mutex);
        uint64_t *search = lookup(&database, quest->hash);
        

        if (search != NULL && *search >= quest->start && *search <= quest->end)
        {
            answer = *search;
            found_answer = 1;
        }
        pthread_mutex_unlock(&database_mutex);

        if(found_answer == 0)
        {
            printf(
                "Searching from %llu to %llu\n",
                (unsigned long long)quest->start,
                (unsigned long long)quest->end);

            answer = loneshaSolver(
                quest->start,
                quest->end,
                quest->hash);
        }

        uint64_t answer_net = htobe64(answer);

        size_t total_sent = 0;
        const uint8_t *buf = (const uint8_t *)&answer_net;

        while (total_sent < PACKET_RESPONSE_SIZE)
        {
            ssize_t bytes = send(
                quest->client_fd,
                buf + total_sent,
                PACKET_RESPONSE_SIZE - total_sent,
                MSG_NOSIGNAL);

            if (bytes < 0)
            {
                if (errno == EINTR)
                    continue;

                perror("send");
                break;
            }

            if (bytes == 0)
            {
                fprintf(stderr, "send returned 0\n");
                break;
            }

            total_sent += (size_t)bytes;
        }

        close(quest->client_fd);

        free(quest);
            
        } else { 

            pthread_mutex_unlock(&quest_mutex);

            //printf("No quests, grinding instead!");

            uint64_t old_counter;
            if (claim_uncharted(&old_counter)){ // Successfully reserved a chunk
                for (uint64_t offset = 0; offset < CHUNK_SIZE; offset++) //Using an offset to prevent i from overflowing and messing up the loop
                {
                    uint64_t i = old_counter + offset;

                    uint8_t hash[32];
                    uint64_t le_val = htole64(i);

                    lonesha256(hash, (const unsigned char *)&le_val, sizeof(le_val));

                    pthread_mutex_lock(&database_mutex); //Still need mutexes, ideally should be batch inserted but will do for now
                    int result = insert(&database, hash, i);
                    pthread_mutex_unlock(&database_mutex);

                    if (result != 0)
                        fprintf(stderr, "Hashtable insertion failed somehow\n");
                }
            }
            else
            {
                printf("Everything has been charted, awaiting new quests.");
                    pthread_mutex_lock(&quest_mutex); //Need to lock again for cond_wait

                    while (isQueueEmpty())
                    {
                        pthread_cond_wait(&quest_available, &quest_mutex);
                    }

                    pthread_mutex_unlock(&quest_mutex);
        }
            
            
        }

    
    }

    return NULL;
}

uint64_t loneshaSolver(uint64_t start, uint64_t end,
                       const uint8_t *target_hash)
{
    uint8_t hash[32];

    if (start > end)
        return 0;

    for (uint64_t i = start;; i++)
    {
        uint64_t le_val = htole64(i);

        lonesha256(hash,
                   (const unsigned char *)&le_val,
                   sizeof(le_val));

        if (memcmp(hash, target_hash, 32) == 0){
            pthread_mutex_lock(&database_mutex);
            insert(&database, hash, i);
            pthread_mutex_unlock(&database_mutex);
            return i;
        }
            

        if (i == end)
            break;
    }

    return 0;
}

int checkRequestSize(int client_fd, uint8_t *req_buf)
{
    ssize_t total_read = 0;
    while (total_read < PACKET_REQUEST_SIZE)
    {
        ssize_t bytes = read(client_fd, req_buf + total_read, PACKET_REQUEST_SIZE - total_read);
        if (bytes <= 0)
        {
            break;
        }
        total_read += bytes;
    }

    if (total_read < PACKET_REQUEST_SIZE)
    {
        return 0;
    }

    return 1;
}

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     if (interval < 500000){
//         priority = priority + 2;
//     }
//     else if (interval < 1000000){
//         priority = priority + 1;
//     }
//     return priority;
// }

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     return interval * priority * priority;
// }

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     return (uint64_t)sqrt((double)interval) * priority;
// }

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     if (interval <= 1) return priority;
//     return (uint64_t)log2((double)interval) * priority;
// }

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     if (interval <= 1) return priority;
//     return (uint64_t)log2(log2((double)interval + 2.0) +1.0) * priority;
// }

// uint64_t queueFunc(uint64_t interval, uint8_t priority){
//     if (interval <= 1) return priority;

//     double inverse_range = 1000000.0 / log2((double)interval);
//     return (uint64_t)(inverse_range * (double)priority);
// }

int requestScheduler(struct request *req)
{
    uint8_t p = req -> prio - 1;

    struct QueueNode *node = malloc(sizeof(struct QueueNode));
    if (node == NULL)
        return -1;

    node->data = req;
    node->next = NULL;

    struct PriorityQueue *q = &queues[p];

    if (q->tail == NULL)
    {
        q->head = node;
        q->tail = node;
    }
    else
    {
        q->tail->next = node;
        q->tail = node;
    }

    return 0;
}

struct request *getRequest(void)
{
    for (int p = 15; p >= 0; p--)
    {
        struct PriorityQueue *q = &queues[p];

        if (q->head == NULL)
            continue;

        struct QueueNode *node = q->head;
        struct request *req = node->data;

        q->head = node->next;

        if (q->head == NULL)
            q->tail = NULL;

        free(node);
        return req;
    }

    return NULL;
}

int isQueueEmpty(void)
{
    for (int p = 0; p < 16; p++)
    {
        if (queues[p].head != NULL)
        {
            return 0;
        }
    }
    return 1;
}