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

// Here we instantiate our methods
// adventurer is the name of the worker thread
void *adventurer(void *client); 
// This method solves hashes by bruteforcing from start to end
uint64_t loneshaSolver(uint64_t start, uint64_t end, const uint8_t *target_hash);
// This method reads the information from the request packet. 
int readRequest(int client_fd, uint8_t *req_buf);

// This struct is used to save the data from an individual request.
struct request
{
    uint64_t start;
    uint64_t end;
    uint8_t hash[32];
    uint8_t prio;
    int client_fd;
};
// Used by the priority queue to save requests in the linked list
struct QueueNode
{
    struct request *data;
    struct QueueNode *next;
};
// This struct is used to create the priority queue
// Every index in the priority queue is one of these structs which enables quick removal and attachment
// of QueueNodes to the priority queue
struct PriorityQueue
{
    struct QueueNode *head;
    struct QueueNode *tail;
};
// The length of the priority queue is instantiated according to the 16 priorities
struct PriorityQueue queues[16] = {0};
// More methods are instantiated
int requestScheduler(struct request *req);
struct request *getRequest(void);
int isQueueEmpty(void);
// Here we define the amount of threads we will create and create an array to save them
#define MAX_THREADS 4
pthread_t party[MAX_THREADS]; //(workers)
//Here we instantiate the mutexes for requests, also called quests
pthread_mutex_t quest_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t quest_available = PTHREAD_COND_INITIALIZER;
// The mutex for the hash table is instantiated
pthread_mutex_t database_mutex = PTHREAD_MUTEX_INITIALIZER;
// The hashtable is instantiated
HashTable database = {0};
// Here the server thread starts. 
// The server has to be provided with a server name and port number. 
int main(int argc, char *argv[])
{
    // Makes sure that the hashtable can only be created once
    // otherwise it will create a memory leak.
    // The hashtable is initialized with 1024 buckets
    if (database.buckets == NULL)
    {
        if (create_hashtable(&database, 1024) != 0)
        {
            return 1;
        }
    }
    // If there are less than two arguments when the server is called then it is missing a port number
    if (argc < 2)
    {
        printf("Please provide port number");
        return 1;
    };
    // We convert the port number from a string in the argument to an integer
    uint16_t port_number = (uint16_t)atoi(argv[1]); 
    // We check if the port number is valid and if not we exit the program
    if (port_number < 1024){
        printf("Please don't pick a restricted port number");
        return 1;
    }
    // We create the TCP socket so the client can connect to our server. 
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    // If there was an error when creating the socket we exit the program
    if (server_fd == -1)
    {
        perror("socket");
        return 1;
    }
    // We finish setting up the server by giving it a specified IP adress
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
    // The server starts listening for the client. 
    if (listen(server_fd, 10) == -1)
    {
        perror("listen");
        close(server_fd);
        return 1;
    }

    printf("Server listening on port %u\n", port_number);
    // We create the work threads, the amount depending on the number specified at the top
    for (int i = 0; i < MAX_THREADS; i++)
    {
        pthread_create(&party[i], NULL, adventurer, NULL);
    }

    printf("Party (workers) created!");
    // We start the primary loop of the server. It will accept clients, create requests and 
    // send them to the priority queue
    while (1)
    {
        // The file descriptor of the client is created
        int client_fd = accept(server_fd, NULL, NULL);
        // If it failed the server tries to listen again
        if (client_fd == -1)
        {
            perror("accept");
            continue;
        }

        printf("Client connected!\n");
        // We prepare the byte array that will be filled with the hash details from the client
        uint8_t req_buf[PACKET_REQUEST_SIZE];
        // We use the method readRequest to make sure the entire request is read
        // If the method failed for some reason we close the client as we have not gotten a sufficient message
        if (readRequest(client_fd, req_buf) != 1)
        {
            printf("Read Failed");
            close(client_fd);
            continue;
        }
        printf("Request successfully received!\n");
        // We instantiated the varibles that will hold the start and end values of the hash
        uint64_t start_net, end_net;
        memcpy(&start_net, &req_buf[PACKET_REQUEST_START_OFFSET], sizeof(uint64_t));
        memcpy(&end_net, &req_buf[PACKET_REQUEST_END_OFFSET], sizeof(uint64_t));
        // We load in the priority from the message
        uint8_t priority = req_buf[PACKET_REQUEST_PRIO_OFFSET];
        // We create a request called newrequest and allocate the apropriate memory
        struct request *newrequest = malloc(sizeof(struct request));
        // We updated all the values of the request. This will be used by the lonesha solver and 
        // the priority queue
        newrequest->start = be64toh(start_net);
        newrequest->end = be64toh(end_net);
        newrequest->client_fd = client_fd;
        newrequest->prio = priority;
        memcpy(
            newrequest->hash, &req_buf[PACKET_REQUEST_HASH_OFFSET], 32);


        // We lock the priority queue with the mutex and then access the resource before unlocking it.
        pthread_mutex_lock(&quest_mutex);

        requestScheduler(newrequest);
        // We make sure to tell the other threads that there is a new request as they might have been sleeping
        pthread_cond_signal(&quest_available);

        pthread_mutex_unlock(&quest_mutex);
    }
    // We don't expect to ever get here, bur if we do we close the server
    close(server_fd);
    return 0;
}
// This method is what each of our worker threads run
// It receives no input, but because of how it is created in pthread_create it needs to receive an argument
void *adventurer(void *arg)
{
    // The worker tells the compiler that the argument is NULL and isn't needed. 
    (void)arg;
    // The worker starts the client handling loop
    while (1)
    {
        // The worker will lock the priority queue before checking if it's empty
        pthread_mutex_lock(&quest_mutex);

        while (isQueueEmpty())
        {
            // If the queue was empty, the thread will sleep until quest_available is changed
            //When the quest_mutex is available the thread will wake again and check if the queue is still empty
            pthread_cond_wait(&quest_available, &quest_mutex);
        }
        // The worker gets the highest priority request from the priority queue
        struct request *quest = getRequest();
        // The worker unlocks the priority queue
        pthread_mutex_unlock(&quest_mutex);

        printf("Quest accepted!\n");
        // We instantiate the answer variable and the int that will serve as a boolean for the hashtable lookup
        uint64_t answer;
        int found_answer = 0;
        // We lock the hashtable and search the hashtable for the hash the client has provided
        pthread_mutex_lock(&database_mutex);
        uint64_t *search = lookup(&database, quest->hash);
        // If the hash found is the same then we have already calculated our answer 
        // and we can send it back immeadiately
        if (search != NULL && *search >= quest->start && *search <= quest->end)
        {
            answer = *search;
            found_answer = 1;
        }
        pthread_mutex_unlock(&database_mutex);
        // If we couldn't find the hash in the hash table we must solve it using loneshasolver. 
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
        // Now we know that we have the answe so we transform it back into big-endian
        uint64_t answer_net = htobe64(answer);
        // Now we instantiate the variables used to send the answer back to the client.
        size_t total_sent = 0;
        const uint8_t *buf = (const uint8_t *)&answer_net;
        // We start attempt to send the response back to the client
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
        // We close the file descriptor and free the memory used by the request.
        close(quest->client_fd);

        free(quest);
    }

    return NULL;
}
// This is our method for solving the lonesha hashes. It receives the start and end point of the hash
// and the hash it is suppose to archieve
uint64_t loneshaSolver(uint64_t start, uint64_t end,
                       const uint8_t *target_hash)
{
    // We start by preparing the varible that will hold the calculated hash
    uint8_t hash[32];
    // If the start is greater than the end there has been an error of some kind
    if (start > end)
        return 0;
    // We load the first bytes as a usigned int.
    uint64_t first_bytes;
    memcpy(&first_bytes, target_hash, 8);
    // Our assumption is that if the first 8 bytes of the hash are the same, then the hash must be the same
    // We start from the start value of message
    for (uint64_t i = start;; i++)
    {
        // We convert the number to little endian
        uint64_t le_val = htole64(i);
        // We run the hash function to see if the number we have generated gives the same hash as we have been given
        lonesha256(hash,
                   (const unsigned char *)&le_val,
                   sizeof(le_val));
        // We take the first 8 bytes of the hash
        uint64_t first_bytes_of_hash;
        memcpy(&first_bytes_of_hash, hash, 8);
        // If the first 8 bytes of the hash we have generated is equal to the target hash then we have found it
        if (first_bytes_of_hash == first_bytes && memcmp(hash, target_hash, 32) == 0){
            // We add the hash and the corresponding solution to the hashtable
            pthread_mutex_lock(&database_mutex);
            insert(&database, hash, i);
            pthread_mutex_unlock(&database_mutex);
            // We then return the solution
            return i;
        }
            
        // If we have reached the end without finding the hash we should break so we can fail
        if (i == end)
            break;
    }

    return 0;
}
// This method is used to read the request coming from the client
int readRequest(int client_fd, uint8_t *req_buf)
{
    //We define the amount we have read as 0
    ssize_t total_read = 0;
    // While the amount we have read is less than the packet size we continue reading
    while (total_read < PACKET_REQUEST_SIZE)
    {
        // We attempt to read the entire Packet
        ssize_t bytes = read(client_fd, req_buf + total_read, PACKET_REQUEST_SIZE - total_read);
        // Stop reading if a read error occurs
        if (bytes <= 0)
        {
            break;
        }
        // We increment the amount we have written
        total_read += bytes;
    }
    // If we are done reading by the amount read is less than the packet size we have an error
    if (total_read < PACKET_REQUEST_SIZE)
    {
        return 0;
    }

    return 1;
}
// This method is responsible for the priority queue
int requestScheduler(struct request *req)
{
    // We start by decreasing the priority we got from the request by one to fit the indexes, which are 0 indexed
    uint8_t p = req -> prio - 1;
    // We create and allocate space for the QueueNode
    struct QueueNode *node = malloc(sizeof(struct QueueNode));
    if (node == NULL)
        return -1;
    // We updated the values of the node, starting with next = NULL as it currently isn't in the queue
    node->data = req;
    node->next = NULL;
    // We take the PriorityQueue node at the index of the priority
    struct PriorityQueue *q = &queues[p];
    //There are two cases either the linked list at the index is empty therefore NULL
    // and the new node is the head and tail
    // or it is not empty and therefore the new node is the new tail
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
// This method is used to get requests from the priority queue
struct request *getRequest(void)
{
    // Starting at index 15 so we always get the highest indexes first.
    for (int p = 15; p >= 0; p--)
    {
        // We get the PriorityQueue node at the corresponding index of the iterator
        struct PriorityQueue *q = &queues[p];
        //If the PriorityQueue node is empty, we skip to the next index
        if (q->head == NULL)
            continue;
        // We get the top node of the linked list as it has waited the longest
        struct QueueNode *node = q->head;
        struct request *req = node->data;
        // We then update the priorityQueue so the next head is the element under the previous head
        q->head = node->next;
        // If there was none, then the tail should also be zero
        // This is the case where there is only one element because then it is the head and the tail
        if (q->head == NULL)
            q->tail = NULL;
        // We delete the node from memory and return the request
        free(node);
        return req;
    }

    return NULL;
}
//This method quickly checks if the queue is empty. It does this by iterating through the priority queue and 
// if any of the indexes isn't NULL then the priority queue is not empty and it returns 0, otherwise it returns 1  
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