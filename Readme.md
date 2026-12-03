NASL_OS - Operating Systems (02159)

This is a project using multithreaded TCP sockets in C. This server will reverse a given hash,
using sha256. The server employs two data structures; a priority queue and a hashtable.
It also uses mutex to handle race conditions.

To compile the server run the commands (clean is only necessary if there's a server executable):

make clean

make

And for starting the server run:
./server 5003

Repository Structure
* server.c - main
* hashtable.c - implementation of hashtable
* hashtable.h - hashtable declarations
* Makefile – Compilation instructions
* lonesha256.h - SHA-256 implementation.
* messages.h - Defines the request and response packet structure

Branch 
* main - Final implementation
* Without-Hashtable-Experiment - Is main but without the hashtable (Used for Nikolaj's Experiment)
* AugustExperiment - Contains the experiment regarding Work during Idle State
* SimonExperiment - Contains the experiment regarding the moving the hashtable
* LucaBefExperiment - (before the experiment)
* LucaAftExperiment - (after experiment)

* main-basic - Contains the basic version of the server AKA prototype
* NonPrioQueueBranch - Contains the experiment where the queue doesn't sort after priority
* queueFunc - Contains the experiment with the method queuefunc

Authors

* Nikolaj C. Ørskou
Student ID: s245909 
Github name: BobVonAnd s245909@dtu.dk

* Luca Zambelloni
Student ID: s261996 
Github name: lucazambelloni (mail: s26996@dtu.dk) and luke3010z (mail: luca3e0@gmail.com)


* Simon Paus Damsgaard
Student ID: s214528
Github name: SimonDTU and SimonDamsgaard s214528@dtu.dk

* August Witte Feentved Ødum
Student ID: s244681
Github name: AugustWFOE s244681@dtu.dk
