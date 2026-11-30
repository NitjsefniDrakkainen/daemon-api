
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>
#include <stdint.h>
#include <errno.h>
#include <string.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>

#include "daemon.h"
#include "daemon_signal.h"

/* -------------------------------------------------------------------------- */
/* Private variables                                                          */
/* -------------------------------------------------------------------------- */


/* -------------------------------------------------------------------------- */
/* Private functions                                                          */
/* -------------------------------------------------------------------------- */

typedef struct
{
    unsigned int id;
    atomic_int *running;
} worker_context_t;


static void *workerThread(void *argument)
{
    worker_context_t const *context = argument;
    struct timespec delay =
    {
        .tv_sec = 1,
        .tv_nsec = 0
    };

    while (atomic_load_explicit(context->running,
                                memory_order_relaxed) != 0)
    {
        printf("Worker %u: running...\n", context->id);

        (void)nanosleep(&delay, NULL);
    }

    printf("Worker %u: stopped.\n", context->id);

    return NULL;
}

/* -------------------------------------------------------------------------- */
/* Main                                                                       */
/* -------------------------------------------------------------------------- */

int main(void)
{
    daemon_init_config_t config =
    {
        .mode = DAEMON_MODE_FOREGROUND,
        .pid_file = "/tmp/daemon-test.pid",
        .working_directory = NULL,
        .umask_value = 027,
        .close_standard_streams = 0U
    };

    if (daemonInit(&config) != 0)
    {
        perror("daemonInit");
        return 1;
    }

    if (daemonSignalInit() < 0)
    {
        perror("daemonSignalInit");
        daemonShutdown();
        return EXIT_FAILURE;
    }

    pthread_t workers[2];
    worker_context_t worker_context[2];
    atomic_int workers_running = ATOMIC_VAR_INIT(1);
    unsigned int workers_created = 0U;
    int result;

    for (unsigned int i = 0U; i < 2U; i++)
    {
        worker_context[i].id = i + 1U;
        worker_context[i].running = &workers_running;

        result = pthread_create(&workers[i],
                                NULL,
                                workerThread,
                                &worker_context[i]);

        if (result != 0)
        {
            fprintf(stderr, "pthread_create: %s\n", strerror(result));
            break;
        }

        workers_created++;
    }

    daemon_signal_t signal_event;
    uint8_t running = 1U;

    printf("Daemon initialized. PID: %ld\n", (long)getpid());

    while (running != 0U)
    {
        if (daemonSignalWait(&signal_event) < 0)
        {
            perror("daemonSignalWait");
            break;
        }

        switch (signal_event)
        {
            case DAEMON_SIGNAL_RELOAD:
                printf("Configuration reload requested.\n");

                /* Configuration reload will go here. */
                break;

            case DAEMON_SIGNAL_SHUTDOWN:
                printf("Shutdown requested.\n");
                running = 0U;
                break;

            case DAEMON_SIGNAL_NONE:
            default:
                /* None */
                break;
        }
    }

    printf("Shutting down...\n");

    atomic_store_explicit(&workers_running,
                        0,
                        memory_order_relaxed);

    for (unsigned int i = 0U; i < workers_created; i++)
    {
        result = pthread_join(workers[i], NULL);

        if (result != 0)
        {
            fprintf(stderr, "pthread_join: %s\n", strerror(result));
        }
    }

    if (daemonSignalDeinit() < 0)
    {
        perror("daemonSignalDeinit");
    }

    daemonShutdown();

    printf("Shutdown complete.\n");

    return EXIT_SUCCESS;
}
