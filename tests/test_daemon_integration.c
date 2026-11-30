
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "daemon.h"
#include "daemon_config.h"
#include "daemon_signal.h"

/*
 * Integration test for the daemon lifecycle, signal and configuration APIs.
 *
 * The test executable is the parent test driver. Each scenario forks a
 * child that runs a foreground daemon. The child reports its state as
 * newline-terminated status lines over a pipe. The parent replaces the
 * configuration file, sends signals and verifies each status line.
 *
 * The parent sends the next signal only after it has received the
 * acknowledgement of the previous one, because standard signals are
 * not queued.
 */

/* -------------------------------------------------------------------------- */
/* Private definitions                                                        */
/* -------------------------------------------------------------------------- */

#define TEST_WORKER_COUNT         (2U)
#define TEST_WORKER_PERIOD_NS     (10000000L)

#define TEST_MESSAGE_TIMEOUT_MS   (10000)
#define TEST_EXIT_TIMEOUT_MS      (60000)

#define TEST_LINE_SIZE            (512U)
#define TEST_PATH_SIZE            (512U)

#define TEST_NO_WORKER_FAILURE    (-1)

#define TEST_PID_FILE_NAME        "daemon.pid"
#define TEST_CONFIG_FILE_NAME     "daemon.conf"
#define TEST_CONFIG_TEMP_NAME     "daemon.conf.tmp"

/* -------------------------------------------------------------------------- */
/* Private types                                                              */
/* -------------------------------------------------------------------------- */

/**
 * @brief Application settings read from a configuration object.
 *
 * String members point into the configuration object they were read
 * from and are valid only while that object exists.
 */
typedef struct
{
    int generation;              /**< Default section, int. */
    char const *name;            /**< Default section, string. */
    double scale;                /**< Default section, double. */
    char const *worker_label;    /**< [worker] section, string. */
    int worker_interval_ms;      /**< [worker] section, int. */
    uint8_t worker_count;        /**< [worker] section, uint8. */
    double sensor_threshold;     /**< [sensor] section, double. */
} test_settings_t;

/**
 * @brief Worker thread context.
 *
 * mask_ok is written before the worker posts the startup semaphore and
 * is read by the main thread after waiting on it. stopped is read by
 * the main thread after pthread_join(). joined is accessed only by the
 * main thread.
 */
typedef struct
{
    unsigned int id;         /**< Worker identifier. */
    atomic_int *running;     /**< Shared shutdown flag; 0 requests stop. */
    sem_t *started;          /**< Posted once the signal mask is checked. */
    int mask_ok;             /**< 1 if all managed signals are blocked. */
    int stopped;             /**< 1 once the worker loop has ended. */
    int joined;              /**< 1 once the thread has been joined. */
} test_worker_t;

/**
 * @brief Child daemon options.
 */
typedef struct
{
    char const *config_path;   /**< Configuration file path. */
    char const *pid_path;      /**< PID-file path. */
    int status_fd;             /**< Status pipe write end. */
    int fail_worker_index;     /**< Simulated pthread_create() failure. */
} test_child_options_t;

/**
 * @brief Parent-side child process state.
 */
typedef struct
{
    pid_t pid;                        /**< Child PID, or -1. */
    int status_fd;                    /**< Status pipe read end, or -1. */
    char buffer[TEST_LINE_SIZE];      /**< Partially received data. */
    size_t length;                    /**< Bytes stored in buffer. */
} test_child_t;

/**
 * @brief Temporary test file paths.
 */
typedef struct
{
    char directory[TEST_PATH_SIZE];     /**< Temporary directory. */
    char config_path[TEST_PATH_SIZE];   /**< Active configuration file. */
    char temp_path[TEST_PATH_SIZE];     /**< Replacement staging file. */
    char pid_path[TEST_PATH_SIZE];      /**< PID file. */
} test_paths_t;

/**
 * @brief One configuration reload step.
 */
typedef struct
{
    char const *description;           /**< Step description. */
    char const *fixture;               /**< Fixture; NULL removes the file. */
    int expected_errno;                /**< 0 if the reload must succeed. */
    test_settings_t const *expected;   /**< Expected active settings. */
} test_reload_step_t;

/* -------------------------------------------------------------------------- */
/* Private variables                                                          */
/* -------------------------------------------------------------------------- */

static test_settings_t const test_settings_initial =
{
    .generation = 1,
    .name = "it_daemon",
    .scale = 0.5,
    .worker_label = "initial",
    .worker_interval_ms = 10,
    .worker_count = 2U,
    .sensor_threshold = 1.5
};

static test_settings_t const test_settings_reload =
{
    .generation = 2,
    .name = "it_daemon_reloaded",
    .scale = 0.25,
    .worker_label = "reloaded",
    .worker_interval_ms = 20,
    .worker_count = 3U,
    .sensor_threshold = 3.0
};

static test_settings_t const test_settings_recover =
{
    .generation = 3,
    .name = "it_daemon_recovered",
    .scale = 2.0,
    .worker_label = "recovered",
    .worker_interval_ms = 30,
    .worker_count = 255U,
    .sensor_threshold = -0.25
};

static test_reload_step_t const test_reload_steps[] =
{
    {
        "valid reload",
        "config_it_reload.conf", 0, &test_settings_reload
    },
    {
        "duplicate key keeps previous configuration",
        "config_it_duplicate.conf", EEXIST, &test_settings_reload
    },
    {
        "malformed line keeps previous configuration",
        "config_it_malformed.conf", EINVAL, &test_settings_reload
    },
    {
        "invalid value keeps previous configuration",
        "config_it_badvalue.conf", EINVAL, &test_settings_reload
    },
    {
        "missing file keeps previous configuration",
        NULL, ENOENT, &test_settings_reload
    },
    {
        "recovery reload",
        "config_it_recover.conf", 0, &test_settings_recover
    }
};

/* -------------------------------------------------------------------------- */
/* Common functions                                                           */
/* -------------------------------------------------------------------------- */

/**
 * @brief Format settings as a status-line fragment.
 *
 * Doubles use %a so the parent can compare them exactly.
 *
 * @param buffer Destination buffer.
 * @param size Destination buffer size.
 * @param settings Settings to format.
 *
 * @return 0 on success, -1 on failure.
 */
static int testFormatSettings(char *buffer,
                              size_t size,
                              test_settings_t const *settings)
{
    int length;

    length = snprintf(buffer, size,
                      "gen=%d name=%s scale=%a label=%s interval_ms=%d "
                      "count=%u threshold=%a",
                      settings->generation,
                      settings->name,
                      settings->scale,
                      settings->worker_label,
                      settings->worker_interval_ms,
                      (unsigned int)settings->worker_count,
                      settings->sensor_threshold);

    if ((length < 0) || ((size_t)length >= size))
    {
        errno = EOVERFLOW;
        return -1;
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Child functions                                                            */
/* -------------------------------------------------------------------------- */

/**
 * @brief Read and validate application settings.
 *
 * All values are read with the public getters. interval_ms must also
 * be positive. *settings is written only on success.
 *
 * @param config Configuration object.
 * @param settings Settings destination.
 *
 * @return 0 on success, -1 on failure with errno set.
 */
static int testReadSettings(daemon_config_t const *config,
                            test_settings_t *settings)
{
    test_settings_t candidate;

    if ((daemonConfigGetInt(config, "generation",
                            &candidate.generation) < 0) ||
        (daemonConfigGetString(config, "name", &candidate.name) < 0) ||
        (daemonConfigGetDouble(config, "scale", &candidate.scale) < 0) ||
        (daemonConfigGetSectionString(config, "worker", "label",
                                      &candidate.worker_label) < 0) ||
        (daemonConfigGetSectionInt(config, "worker", "interval_ms",
                                   &candidate.worker_interval_ms) < 0) ||
        (daemonConfigGetSectionUInt8(config, "worker", "count",
                                     &candidate.worker_count) < 0) ||
        (daemonConfigGetSectionDouble(config, "sensor", "threshold",
                                      &candidate.sensor_threshold) < 0))
    {
        return -1;
    }

    if (candidate.worker_interval_ms <= 0)
    {
        errno = EINVAL;
        return -1;
    }

    *settings = candidate;

    return 0;
}

/**
 * @brief Write a buffer completely.
 *
 * @param fd File descriptor.
 * @param buffer Data to write.
 * @param length Data length.
 *
 * @return 0 on success, -1 on failure.
 */
static int testWriteAll(int fd, char const *buffer, size_t length)
{
    ssize_t written;

    while (length > 0U)
    {
        written = write(fd, buffer, length);

        if (written < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            return -1;
        }

        if (written == 0)
        {
            errno = EIO;
            return -1;
        }

        buffer += written;
        length -= (size_t)written;
    }

    return 0;
}

/**
 * @brief Send one status line to the parent.
 *
 * A newline is appended to the formatted message.
 *
 * @param fd Status pipe write end.
 * @param format printf-style format string.
 *
 * @return 0 on success, -1 on failure.
 */
static int testReport(int fd, char const *format, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static int testReport(int fd, char const *format, ...)
{
    char line[TEST_LINE_SIZE];
    va_list arguments;
    int length;

    va_start(arguments, format);
    length = vsnprintf(line, sizeof(line) - 1U, format, arguments);
    va_end(arguments);

    if ((length < 0) || ((size_t)length >= (sizeof(line) - 1U)))
    {
        errno = EOVERFLOW;
        return -1;
    }

    line[length] = '\n';

    return testWriteAll(fd, line, (size_t)length + 1U);
}

/**
 * @brief Report a status line followed by the active settings.
 *
 * @param fd Status pipe write end.
 * @param prefix Status line prefix.
 * @param config Active configuration object.
 *
 * @return 0 on success, -1 on failure.
 */
static int testReportSettings(int fd,
                              char const *prefix,
                              daemon_config_t const *config)
{
    test_settings_t settings;
    char text[TEST_LINE_SIZE];

    if ((testReadSettings(config, &settings) < 0) ||
        (testFormatSettings(text, sizeof(text), &settings) < 0))
    {
        return testReport(fd, "ERROR stage=report errno=%d", errno);
    }

    return testReport(fd, "%s %s", prefix, text);
}

/**
 * @brief Worker thread.
 *
 * Records whether the managed signals are blocked, signals startup and
 * runs until the shutdown flag is cleared. Workers never wait for
 * signals and never access the configuration.
 *
 * @param argument Worker context.
 *
 * @return NULL.
 */
static void *testWorkerThread(void *argument)
{
    test_worker_t *worker = argument;
    sigset_t mask;
    struct timespec delay =
    {
        .tv_sec = 0,
        .tv_nsec = TEST_WORKER_PERIOD_NS
    };

    worker->mask_ok = 0;

    if ((pthread_sigmask(SIG_BLOCK, NULL, &mask) == 0) &&
        (sigismember(&mask, SIGTERM) == 1) &&
        (sigismember(&mask, SIGINT) == 1) &&
        (sigismember(&mask, SIGHUP) == 1))
    {
        worker->mask_ok = 1;
    }

    (void)sem_post(worker->started);

    while (atomic_load_explicit(worker->running,
                                memory_order_acquire) != 0)
    {
        (void)nanosleep(&delay, NULL);
    }

    worker->stopped = 1;

    return NULL;
}

/**
 * @brief Request worker shutdown and join all created workers.
 *
 * Workers that have already been joined are skipped, so the function
 * may be called again. A worker whose join fails remains marked as not
 * joined.
 *
 * @param running Shared shutdown flag.
 * @param threads Thread handles.
 * @param workers Worker contexts.
 * @param created Number of created workers.
 * @param stopped Receives the number of joined workers that ended their
 *                loop.
 *
 * @return Number of joined workers. A value lower than created means
 *         that at least one worker could not be joined.
 */
static unsigned int testStopWorkers(atomic_int *running,
                                    pthread_t const *threads,
                                    test_worker_t *workers,
                                    unsigned int created,
                                    unsigned int *stopped)
{
    unsigned int index;
    unsigned int joined;

    joined = 0U;
    *stopped = 0U;

    atomic_store_explicit(running, 0, memory_order_release);

    for (index = 0U; index < created; index++)
    {
        if ((workers[index].joined == 0) &&
            (pthread_join(threads[index], NULL) == 0))
        {
            workers[index].joined = 1;
        }

        if (workers[index].joined != 0)
        {
            joined++;

            if (workers[index].stopped != 0)
            {
                (*stopped)++;
            }
        }
    }

    return joined;
}

/**
 * @brief Wait on a semaphore, retrying after interruption.
 *
 * @param semaphore Semaphore.
 *
 * @return 0 on success, -1 on failure.
 */
static int testSemaphoreWait(sem_t *semaphore)
{
    while (sem_wait(semaphore) < 0)
    {
        if (errno != EINTR)
        {
            return -1;
        }
    }

    return 0;
}

/**
 * @brief Reload the configuration and report the result.
 *
 * The candidate replaces the active configuration only if it loads and
 * validates. Otherwise the candidate is freed and the active
 * configuration is kept.
 *
 * @param fd Status pipe write end.
 * @param path Configuration file path.
 * @param active Active configuration object.
 *
 * @return 0 if the result was reported, -1 on failure.
 */
static int testChildReload(int fd,
                           char const *path,
                           daemon_config_t **active)
{
    daemon_config_t *candidate;
    test_settings_t settings;
    char prefix[64];
    int reload_errno;

    reload_errno = 0;

    if (daemonConfigLoad(path, &candidate) < 0)
    {
        reload_errno = errno;
    }
    else if (testReadSettings(candidate, &settings) < 0)
    {
        reload_errno = errno;
        daemonConfigFree(candidate);
    }
    else
    {
        daemonConfigFree(*active);
        *active = candidate;
    }

    (void)snprintf(prefix, sizeof(prefix), "RELOAD %s errno=%d",
                   (reload_errno == 0) ? "OK" : "FAIL", reload_errno);

    return testReportSettings(fd, prefix, *active);
}

/**
 * @brief Run the daemon in the child process.
 *
 * @param options Child options.
 *
 * @return Process exit status.
 */
static int testChildRun(test_child_options_t const *options)
{
    daemon_init_config_t init_config =
    {
        .mode = DAEMON_MODE_FOREGROUND,
        .pid_file = options->pid_path,
        .working_directory = NULL,
        .umask_value = 027,
        .close_standard_streams = 0U
    };
    daemon_config_t *active;
    daemon_signal_t signal_event;
    test_settings_t settings;
    test_worker_t workers[TEST_WORKER_COUNT];
    pthread_t threads[TEST_WORKER_COUNT];
    char text[TEST_LINE_SIZE];
    sem_t started;
    atomic_int running;
    unsigned int index;
    unsigned int created;
    unsigned int joined;
    unsigned int stopped;
    unsigned int masks_ok;
    int fd;
    int result;
    int signal_initialized;
    int semaphore_initialized;
    int exit_status;

    fd = options->status_fd;
    active = NULL;
    created = 0U;
    signal_initialized = 0;
    semaphore_initialized = 0;
    exit_status = EXIT_FAILURE;

    atomic_init(&running, 1);

    /* 1. Initialize the daemon. */
    if (daemonInit(&init_config) < 0)
    {
        (void)testReport(fd, "ERROR stage=init errno=%d", errno);
        return EXIT_FAILURE;
    }

    /* 2. Block managed signals before any thread exists. */
    if (daemonSignalInit() < 0)
    {
        (void)testReport(fd, "ERROR stage=signal errno=%d", errno);
        goto cleanup;
    }

    signal_initialized = 1;

    /* 3. Load and validate the initial configuration. */
    if (daemonConfigLoad(options->config_path, &active) < 0)
    {
        (void)testReport(fd, "ERROR stage=load errno=%d", errno);
        goto cleanup;
    }

    if ((testReadSettings(active, &settings) < 0) ||
        (testFormatSettings(text, sizeof(text), &settings) < 0))
    {
        (void)testReport(fd, "ERROR stage=validate errno=%d", errno);
        goto cleanup;
    }

    if (sem_init(&started, 0, 0U) < 0)
    {
        (void)testReport(fd, "ERROR stage=semaphore errno=%d", errno);
        goto cleanup;
    }

    semaphore_initialized = 1;

    /* 4. Start the workers. */
    result = 0;

    for (index = 0U; index < TEST_WORKER_COUNT; index++)
    {
        workers[index].id = index + 1U;
        workers[index].running = &running;
        workers[index].started = &started;
        workers[index].mask_ok = 0;
        workers[index].stopped = 0;
        workers[index].joined = 0;

        if ((int)index == options->fail_worker_index)
        {
            /* Test hook: simulate pthread_create() failure. */
            result = EAGAIN;
        }
        else
        {
            result = pthread_create(&threads[index],
                                    NULL,
                                    testWorkerThread,
                                    &workers[index]);
        }

        if (result != 0)
        {
            break;
        }

        created++;
    }

    if (result != 0)
    {
        joined = testStopWorkers(&running, threads, workers,
                                 created, &stopped);

        (void)testReport(fd,
                         "ERROR stage=workers errno=%d created=%u "
                         "joined=%u stopped=%u",
                         result, created, joined, stopped);
        goto cleanup;
    }

    /* 5. Verify that every worker inherited the managed signal mask. */
    masks_ok = 0U;

    for (index = 0U; index < created; index++)
    {
        if (testSemaphoreWait(&started) < 0)
        {
            (void)testReport(fd, "ERROR stage=startup errno=%d", errno);
            goto cleanup;
        }
    }

    for (index = 0U; index < created; index++)
    {
        if (workers[index].mask_ok != 0)
        {
            masks_ok++;
        }
    }

    if (testReport(fd, "READY pid=%ld masks=%u %s",
                   (long)getpid(), masks_ok, text) < 0)
    {
        goto cleanup;
    }

    /* 6. Main thread owns signal handling and configuration reloads. */
    for (;;)
    {
        if (daemonSignalWait(&signal_event) < 0)
        {
            (void)testReport(fd, "ERROR stage=wait errno=%d", errno);
            goto cleanup;
        }

        if (signal_event == DAEMON_SIGNAL_SHUTDOWN)
        {
            break;
        }

        if ((signal_event == DAEMON_SIGNAL_RELOAD) &&
            (testChildReload(fd, options->config_path, &active) < 0))
        {
            goto cleanup;
        }
    }

    /* 7. Stop and join the workers. */
    joined = testStopWorkers(&running, threads, workers,
                             created, &stopped);

    if ((joined != created) || (stopped != created))
    {
        /*
         * Shutdown failed. Cleanup retries the join, but the exit status
         * remains EXIT_FAILURE even if the retry succeeds.
         */
        (void)testReport(fd, "ERROR stage=join created=%u joined=%u "
                             "stopped=%u", created, joined, stopped);
        goto cleanup;
    }

    if (testReport(fd, "SHUTDOWN joined=%u stopped=%u",
                   joined, stopped) < 0)
    {
        goto cleanup;
    }

    exit_status = EXIT_SUCCESS;

cleanup:
    /* Joins any remaining worker; already joined workers are skipped. */
    joined = testStopWorkers(&running, threads, workers, created, &stopped);

    if (joined != created)
    {
        /*
         * A worker could not be joined. It may still be running and
         * referencing this stack frame and the semaphore, so neither
         * release shared resources nor return. Terminate the process.
         */
        (void)testReport(fd, "ERROR stage=join created=%u joined=%u",
                         created, joined);
        _exit(EXIT_FAILURE);
    }

    if (semaphore_initialized != 0)
    {
        (void)sem_destroy(&started);
    }

    daemonConfigFree(active);

    if ((signal_initialized != 0) && (daemonSignalDeinit() < 0))
    {
        exit_status = EXIT_FAILURE;
    }

    daemonShutdown();

    /*
     * The status pipe is intentionally left open. It is closed by the
     * kernel when the process terminates, so end-of-file tells the
     * parent that the child has finished exiting.
     */

    return exit_status;
}

/* -------------------------------------------------------------------------- */
/* Parent functions                                                           */
/* -------------------------------------------------------------------------- */

/**
 * @brief Get the monotonic time in milliseconds.
 *
 * @param now Receives the current monotonic time.
 *
 * @return 0 on success, -1 on failure.
 */
static int testNowMs(int64_t *now)
{
    struct timespec time_now;

    if (clock_gettime(CLOCK_MONOTONIC, &time_now) < 0)
    {
        return -1;
    }

    *now = ((int64_t)time_now.tv_sec * 1000) +
           (time_now.tv_nsec / 1000000L);

    return 0;
}

/**
 * @brief Wait until the status pipe is readable.
 *
 * @param fd Status pipe read end.
 * @param deadline Monotonic deadline in milliseconds.
 *
 * @return 0 when readable, -1 on failure or timeout (ETIMEDOUT).
 */
static int testPollReadable(int fd, int64_t deadline)
{
    struct pollfd poll_fd;
    int64_t now;
    int64_t remaining;
    int result;

    for (;;)
    {
        if (testNowMs(&now) < 0)
        {
            return -1;
        }

        remaining = deadline - now;

        if (remaining <= 0)
        {
            errno = ETIMEDOUT;
            return -1;
        }

        poll_fd.fd = fd;
        poll_fd.events = POLLIN;
        poll_fd.revents = 0;

        result = poll(&poll_fd, 1U, (int)remaining);

        if (result < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            return -1;
        }

        if (result > 0)
        {
            return 0;
        }
    }
}

/**
 * @brief Read from the status pipe into the child buffer.
 *
 * @param child Child state.
 * @param deadline Monotonic deadline in milliseconds.
 *
 * @return Number of bytes read, 0 at end of file, or -1 on failure.
 */
static ssize_t testChildFill(test_child_t *child, int64_t deadline)
{
    ssize_t received;

    if (child->length >= sizeof(child->buffer))
    {
        errno = EMSGSIZE;
        return -1;
    }

    if (testPollReadable(child->status_fd, deadline) < 0)
    {
        return -1;
    }

    do
    {
        received = read(child->status_fd,
                        child->buffer + child->length,
                        sizeof(child->buffer) - child->length);
    }
    while ((received < 0) && (errno == EINTR));

    if (received > 0)
    {
        child->length += (size_t)received;
    }

    return received;
}

/**
 * @brief Read one status line from the child.
 *
 * @param child Child state.
 * @param line Destination buffer; the newline is removed.
 * @param size Destination buffer size.
 * @param timeout_ms Timeout in milliseconds.
 *
 * @return 0 on success, -1 on failure, timeout or end of file.
 */
static int testChildReadLine(test_child_t *child,
                             char *line,
                             size_t size,
                             int timeout_ms)
{
    int64_t now;
    int64_t deadline;
    char *newline;
    size_t line_length;
    ssize_t received;

    if (testNowMs(&now) < 0)
    {
        return -1;
    }

    deadline = now + timeout_ms;

    for (;;)
    {
        newline = memchr(child->buffer, '\n', child->length);

        if (newline != NULL)
        {
            line_length = (size_t)(newline - child->buffer);

            if (line_length >= size)
            {
                errno = EMSGSIZE;
                return -1;
            }

            memcpy(line, child->buffer, line_length);
            line[line_length] = '\0';

            child->length -= line_length + 1U;
            memmove(child->buffer, newline + 1, child->length);

            return 0;
        }

        received = testChildFill(child, deadline);

        if (received < 0)
        {
            return -1;
        }

        if (received == 0)
        {
            errno = EPIPE;
            return -1;
        }
    }
}

/**
 * @brief Read the next status line and compare it with the expected one.
 *
 * @param child Child state.
 * @param expected Expected status line.
 *
 * @return 0 if the line matches, -1 otherwise.
 */
static int testExpectLine(test_child_t *child, char const *expected)
{
    char line[TEST_LINE_SIZE];

    if (testChildReadLine(child, line, sizeof(line),
                          TEST_MESSAGE_TIMEOUT_MS) < 0)
    {
        fprintf(stderr, "  FAIL: waiting for \"%s\": %s\n",
                expected, strerror(errno));
        return -1;
    }

    if (strcmp(line, expected) != 0)
    {
        fprintf(stderr, "  FAIL: unexpected status\n"
                        "    expected: %s\n"
                        "    received: %s\n",
                expected, line);
        return -1;
    }

    return 0;
}

/**
 * @brief Install a fixture as the active configuration file.
 *
 * The fixture is copied to a staging file, synced to disk and renamed
 * over the configuration file, so a reader never sees a partial file.
 *
 * @param paths Test paths.
 * @param fixture Fixture path, or NULL to remove the configuration file.
 *
 * @return 0 on success, -1 on failure.
 */
static int testInstallConfig(test_paths_t const *paths, char const *fixture)
{
    char buffer[1024];
    ssize_t received;
    int input_fd;
    int output_fd;
    int saved_errno;

    if (fixture == NULL)
    {
        if ((unlink(paths->config_path) < 0) && (errno != ENOENT))
        {
            return -1;
        }

        return 0;
    }

    input_fd = open(fixture, O_RDONLY | O_CLOEXEC);

    if (input_fd < 0)
    {
        return -1;
    }

    output_fd = open(paths->temp_path,
                     O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                     0600);

    if (output_fd < 0)
    {
        saved_errno = errno;
        (void)close(input_fd);
        errno = saved_errno;
        return -1;
    }

    for (;;)
    {
        received = read(input_fd, buffer, sizeof(buffer));

        if (received < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            goto error;
        }

        if (received == 0)
        {
            break;
        }

        if (testWriteAll(output_fd, buffer, (size_t)received) < 0)
        {
            goto error;
        }
    }

    if (fsync(output_fd) < 0)
    {
        goto error;
    }

    (void)close(input_fd);
    input_fd = -1;

    if (close(output_fd) < 0)
    {
        output_fd = -1;
        goto error;
    }

    output_fd = -1;

    if (rename(paths->temp_path, paths->config_path) < 0)
    {
        goto error;
    }

    return 0;

error:
    saved_errno = errno;

    if (input_fd >= 0)
    {
        (void)close(input_fd);
    }

    if (output_fd >= 0)
    {
        (void)close(output_fd);
    }

    (void)unlink(paths->temp_path);

    errno = saved_errno;

    return -1;
}

/**
 * @brief Start a child daemon.
 *
 * @param child Child state to initialize.
 * @param paths Test paths.
 * @param fail_worker_index Worker index whose creation fails, or
 *                          TEST_NO_WORKER_FAILURE.
 *
 * @return 0 in the parent on success, -1 on failure. On failure no
 *         child process exists and no descriptor is left open. The child
 *         process never returns.
 */
static int testChildStart(test_child_t *child,
                          test_paths_t const *paths,
                          int fail_worker_index)
{
    test_child_options_t options;
    int status_pipe[2];
    int saved_errno;
    pid_t pid;

    child->pid = -1;
    child->status_fd = -1;
    child->length = 0U;

    if (pipe(status_pipe) < 0)
    {
        return -1;
    }

    /* Do not duplicate buffered parent output in the child. */
    (void)fflush(NULL);

    pid = fork();

    if (pid < 0)
    {
        saved_errno = errno;
        (void)close(status_pipe[0]);
        (void)close(status_pipe[1]);
        errno = saved_errno;
        return -1;
    }

    if (pid == 0)
    {
        (void)close(status_pipe[0]);

        options.config_path = paths->config_path;
        options.pid_path = paths->pid_path;
        options.status_fd = status_pipe[1];
        options.fail_worker_index = fail_worker_index;

        exit(testChildRun(&options));
    }

    (void)close(status_pipe[1]);

    child->pid = pid;
    child->status_fd = status_pipe[0];

    return 0;
}

/**
 * @brief Kill and reap a child after a failure.
 *
 * This is the cleanup owner for every child: each scenario calls it on
 * its failure path. It does nothing if the child has already been
 * reaped, so it is safe to call after any return from
 * testChildFinish(), testStartDaemon() or testStopDaemon().
 *
 * @param child Child state.
 */
static void testChildKill(test_child_t *child)
{
    if (child->pid > 0)
    {
        (void)kill(child->pid, SIGKILL);

        while ((waitpid(child->pid, NULL, 0) < 0) && (errno == EINTR))
        {
        }

        child->pid = -1;
    }

    if (child->status_fd >= 0)
    {
        (void)close(child->status_fd);
        child->status_fd = -1;
    }
}

/**
 * @brief Wait for the child to exit and verify its exit status.
 *
 * End of file on the status pipe shows that the child process has
 * terminated, after which waitpid() does not block for long.
 *
 * Reaping is not guaranteed on failure. If the clock, the pipe wait
 * (including timeout) or waitpid() fails, the child may still be
 * running or unreaped. After a negative return the caller must call
 * testChildKill(). Once waitpid() has succeeded, child->pid is -1 and
 * testChildKill() does nothing.
 *
 * @param child Child state.
 * @param expected_status Expected exit status.
 *
 * @return 0 on success, -1 on failure.
 */
static int testChildFinish(test_child_t *child, int expected_status)
{
    int64_t now;
    int64_t deadline;
    ssize_t received;
    pid_t result;
    int status;
    int unexpected_output;

    if (testNowMs(&now) < 0)
    {
        fprintf(stderr, "  FAIL: clock_gettime: %s\n", strerror(errno));
        return -1;
    }

    deadline = now + TEST_EXIT_TIMEOUT_MS;

    do
    {
        received = testChildFill(child, deadline);
    }
    while (received > 0);

    if (received < 0)
    {
        fprintf(stderr, "  FAIL: waiting for child exit: %s\n",
                strerror(errno));
        return -1;
    }

    /* The child has terminated; it is still reaped below. */
    unexpected_output = 0;

    if (child->length != 0U)
    {
        if (child->buffer[child->length - 1U] == '\n')
        {
            child->length--;
        }

        fprintf(stderr, "  FAIL: unexpected status before exit: %.*s\n",
                (int)child->length, child->buffer);
        child->length = 0U;
        unexpected_output = 1;
    }

    do
    {
        result = waitpid(child->pid, &status, 0);
    }
    while ((result < 0) && (errno == EINTR));

    if (result < 0)
    {
        fprintf(stderr, "  FAIL: waitpid: %s\n", strerror(errno));
        return -1;
    }

    child->pid = -1;

    (void)close(child->status_fd);
    child->status_fd = -1;

    if (!WIFEXITED(status))
    {
        fprintf(stderr, "  FAIL: child did not exit normally "
                        "(status 0x%x)\n", (unsigned int)status);
        return -1;
    }

    if (WEXITSTATUS(status) != expected_status)
    {
        fprintf(stderr, "  FAIL: child exit status %d, expected %d\n",
                WEXITSTATUS(status), expected_status);
        return -1;
    }

    printf("  ok: child exited with status %d\n", expected_status);

    return (unexpected_output != 0) ? -1 : 0;
}

/**
 * @brief Verify that the PID file contains the child PID.
 *
 * @param paths Test paths.
 * @param pid Expected PID.
 *
 * @return 0 on success, -1 on failure.
 */
static int testCheckPidFile(test_paths_t const *paths, pid_t pid)
{
    FILE *file;
    long file_pid;
    int fields;

    file = fopen(paths->pid_path, "r");

    if (file == NULL)
    {
        fprintf(stderr, "  FAIL: PID file: %s\n", strerror(errno));
        return -1;
    }

    fields = fscanf(file, "%ld", &file_pid);
    (void)fclose(file);

    if ((fields != 1) || (file_pid != (long)pid))
    {
        fprintf(stderr, "  FAIL: PID file does not contain %ld\n",
                (long)pid);
        return -1;
    }

    printf("  ok: PID file contains %ld\n", (long)pid);

    return 0;
}

/**
 * @brief Verify that the PID file has been removed.
 *
 * @param paths Test paths.
 *
 * @return 0 on success, -1 on failure.
 */
static int testCheckPidFileRemoved(test_paths_t const *paths)
{
    struct stat file_stat;

    if ((lstat(paths->pid_path, &file_stat) == 0) || (errno != ENOENT))
    {
        fprintf(stderr, "  FAIL: PID file was not removed\n");
        return -1;
    }

    printf("  ok: PID file removed\n");

    return 0;
}

/**
 * @brief Build an expected status line with settings.
 *
 * @param buffer Destination buffer.
 * @param size Destination buffer size.
 * @param prefix Status line prefix.
 * @param settings Expected settings.
 *
 * @return 0 on success, -1 on failure.
 */
static int testExpectedLine(char *buffer,
                            size_t size,
                            char const *prefix,
                            test_settings_t const *settings)
{
    char text[TEST_LINE_SIZE];
    int length;

    if (testFormatSettings(text, sizeof(text), settings) < 0)
    {
        return -1;
    }

    length = snprintf(buffer, size, "%s %s", prefix, text);

    if ((length < 0) || ((size_t)length >= size))
    {
        errno = EOVERFLOW;
        return -1;
    }

    return 0;
}

/**
 * @brief Start a child with the initial configuration and verify READY.
 *
 * @param child Child state. child->pid must be -1 or a valid child on
 *              entry.
 * @param paths Test paths.
 *
 * @return 0 on success, -1 on failure. After a negative return the
 *         child may still be running; the caller must call
 *         testChildKill().
 */
static int testStartDaemon(test_child_t *child, test_paths_t const *paths)
{
    char prefix[64];
    char expected[TEST_LINE_SIZE];

    if (testInstallConfig(paths, "config_it_initial.conf") < 0)
    {
        fprintf(stderr, "  FAIL: install initial configuration: %s\n",
                strerror(errno));
        return -1;
    }

    if (testChildStart(child, paths, TEST_NO_WORKER_FAILURE) < 0)
    {
        fprintf(stderr, "  FAIL: start child: %s\n", strerror(errno));
        return -1;
    }

    (void)snprintf(prefix, sizeof(prefix), "READY pid=%ld masks=%u",
                   (long)child->pid, TEST_WORKER_COUNT);

    if ((testExpectedLine(expected, sizeof(expected), prefix,
                          &test_settings_initial) < 0) ||
        (testExpectLine(child, expected) < 0))
    {
        return -1;
    }

    printf("  ok: READY with initial configuration, both worker "
           "signal masks verified\n");

    return testCheckPidFile(paths, child->pid);
}

/**
 * @brief Send a shutdown signal and verify a clean shutdown.
 *
 * If the child reports an ERROR, it is given time to finish its own
 * cleanup before the function fails.
 *
 * @param child Child state.
 * @param paths Test paths.
 * @param signal_number SIGTERM or SIGINT.
 *
 * @return 0 on success, -1 on failure. After a negative return the
 *         child may still be running or unreaped; the caller must call
 *         testChildKill().
 */
static int testStopDaemon(test_child_t *child,
                          test_paths_t const *paths,
                          int signal_number)
{
    char expected[TEST_LINE_SIZE];
    char line[TEST_LINE_SIZE];

    if (kill(child->pid, signal_number) < 0)
    {
        fprintf(stderr, "  FAIL: kill: %s\n", strerror(errno));
        return -1;
    }

    (void)snprintf(expected, sizeof(expected),
                   "SHUTDOWN joined=%u stopped=%u",
                   TEST_WORKER_COUNT, TEST_WORKER_COUNT);

    if (testChildReadLine(child, line, sizeof(line),
                          TEST_MESSAGE_TIMEOUT_MS) < 0)
    {
        fprintf(stderr, "  FAIL: waiting for \"%s\": %s\n",
                expected, strerror(errno));
        return -1;
    }

    if (strcmp(line, expected) != 0)
    {
        fprintf(stderr, "  FAIL: unexpected status\n"
                        "    expected: %s\n"
                        "    received: %s\n",
                expected, line);

        if (strncmp(line, "ERROR ", 6U) == 0)
        {
            /*
             * The child reported a shutdown failure and continues with
             * its cleanup. Let it finish instead of killing it; it must
             * still exit with EXIT_FAILURE. If this wait fails, the
             * caller's testChildKill() reaps the child.
             */
            (void)testChildFinish(child, EXIT_FAILURE);
        }

        return -1;
    }

    printf("  ok: %s stopped and joined both workers\n",
           (signal_number == SIGTERM) ? "SIGTERM" : "SIGINT");

    if (testChildFinish(child, EXIT_SUCCESS) < 0)
    {
        return -1;
    }

    return testCheckPidFileRemoved(paths);
}

/**
 * @brief Scenario 1: reloads, failed reloads, recovery and SIGTERM.
 *
 * @param paths Test paths.
 *
 * @return 0 on success, -1 on failure.
 */
static int testScenarioReload(test_paths_t const *paths)
{
    test_child_t child;
    test_reload_step_t const *step;
    char prefix[64];
    char expected[TEST_LINE_SIZE];
    size_t index;

    child.pid = -1;
    child.status_fd = -1;
    child.length = 0U;

    printf("Scenario 1: reload and recovery, SIGTERM shutdown\n");

    if (testStartDaemon(&child, paths) < 0)
    {
        goto error;
    }

    for (index = 0U;
         index < (sizeof(test_reload_steps) / sizeof(test_reload_steps[0]));
         index++)
    {
        step = &test_reload_steps[index];

        if (testInstallConfig(paths, step->fixture) < 0)
        {
            fprintf(stderr, "  FAIL: install %s: %s\n",
                    (step->fixture != NULL) ? step->fixture : "(none)",
                    strerror(errno));
            goto error;
        }

        if (kill(child.pid, SIGHUP) < 0)
        {
            fprintf(stderr, "  FAIL: kill: %s\n", strerror(errno));
            goto error;
        }

        (void)snprintf(prefix, sizeof(prefix), "RELOAD %s errno=%d",
                       (step->expected_errno == 0) ? "OK" : "FAIL",
                       step->expected_errno);

        if ((testExpectedLine(expected, sizeof(expected), prefix,
                              step->expected) < 0) ||
            (testExpectLine(&child, expected) < 0))
        {
            fprintf(stderr, "  FAIL: %s\n", step->description);
            goto error;
        }

        printf("  ok: %s (gen=%d", step->description,
               step->expected->generation);

        if (step->expected_errno != 0)
        {
            printf(", %s", strerror(step->expected_errno));
        }

        printf(")\n");
    }

    if (testStopDaemon(&child, paths, SIGTERM) < 0)
    {
        goto error;
    }

    return 0;

error:
    testChildKill(&child);

    return -1;
}

/**
 * @brief Scenario 2: SIGINT shutdown.
 *
 * @param paths Test paths.
 *
 * @return 0 on success, -1 on failure.
 */
static int testScenarioInterrupt(test_paths_t const *paths)
{
    test_child_t child;

    child.pid = -1;
    child.status_fd = -1;
    child.length = 0U;

    printf("Scenario 2: SIGINT shutdown\n");

    if ((testStartDaemon(&child, paths) < 0) ||
        (testStopDaemon(&child, paths, SIGINT) < 0))
    {
        testChildKill(&child);
        return -1;
    }

    return 0;
}

/**
 * @brief Scenario 3: partial worker creation.
 *
 * Creation of the second worker is made to fail. The child must stop
 * and join the first worker, release all resources and exit with
 * EXIT_FAILURE.
 *
 * @param paths Test paths.
 *
 * @return 0 on success, -1 on failure.
 */
static int testScenarioWorkerFailure(test_paths_t const *paths)
{
    test_child_t child;
    char expected[TEST_LINE_SIZE];
    char line[TEST_LINE_SIZE];

    printf("Scenario 3: partial worker creation failure\n");

    if (testInstallConfig(paths, "config_it_initial.conf") < 0)
    {
        fprintf(stderr, "  FAIL: install initial configuration: %s\n",
                strerror(errno));
        return -1;
    }

    if (testChildStart(&child, paths, 1) < 0)
    {
        fprintf(stderr, "  FAIL: start child: %s\n", strerror(errno));
        return -1;
    }

    (void)snprintf(expected, sizeof(expected),
                   "ERROR stage=workers errno=%d created=1 joined=1 "
                   "stopped=1", EAGAIN);

    if (testChildReadLine(&child, line, sizeof(line),
                          TEST_MESSAGE_TIMEOUT_MS) < 0)
    {
        fprintf(stderr, "  FAIL: waiting for \"%s\": %s\n",
                expected, strerror(errno));
        goto error;
    }

    if (strcmp(line, expected) != 0)
    {
        fprintf(stderr, "  FAIL: unexpected status\n"
                        "    expected: %s\n"
                        "    received: %s\n",
                expected, line);

        if (strncmp(line, "ERROR stage=workers ", 20U) == 0)
        {
            /*
             * Stopping the created worker did not fully succeed. The
             * child continues with its cleanup; let it finish instead of
             * killing it. It must still exit with EXIT_FAILURE. If this
             * wait fails, testChildKill() below reaps the child.
             */
            (void)testChildFinish(&child, EXIT_FAILURE);
        }

        goto error;
    }

    printf("  ok: created worker stopped and joined after failure\n");

    if ((testChildFinish(&child, EXIT_FAILURE) < 0) ||
        (testCheckPidFileRemoved(paths) < 0))
    {
        goto error;
    }

    return 0;

error:
    testChildKill(&child);

    return -1;
}

/**
 * @brief Build a path inside the temporary directory.
 *
 * @param buffer Destination buffer of TEST_PATH_SIZE bytes.
 * @param directory Directory path.
 * @param name File name.
 *
 * @return 0 on success, -1 on failure.
 */
static int testBuildPath(char *buffer, char const *directory, char const *name)
{
    int length;

    length = snprintf(buffer, TEST_PATH_SIZE, "%s/%s", directory, name);

    if ((length < 0) || ((size_t)length >= TEST_PATH_SIZE))
    {
        errno = ENAMETOOLONG;
        return -1;
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Main                                                                       */
/* -------------------------------------------------------------------------- */

int main(void)
{
    test_paths_t paths;
    char const *temp_root;
    int failures;
    int length;

    /* Keep stdout and stderr in order when output is captured. */
    (void)setvbuf(stdout, NULL, _IOLBF, 0U);

    temp_root = getenv("TMPDIR");

    if ((temp_root == NULL) || (temp_root[0] == '\0'))
    {
        temp_root = "/tmp";
    }

    length = snprintf(paths.directory, sizeof(paths.directory),
                      "%s/daemon-it-XXXXXX", temp_root);

    if ((length < 0) || ((size_t)length >= sizeof(paths.directory)))
    {
        fprintf(stderr, "Temporary directory path too long\n");
        return EXIT_FAILURE;
    }

    if (mkdtemp(paths.directory) == NULL)
    {
        perror("mkdtemp");
        return EXIT_FAILURE;
    }

    failures = 0;

    if ((testBuildPath(paths.config_path, paths.directory,
                       TEST_CONFIG_FILE_NAME) < 0) ||
        (testBuildPath(paths.temp_path, paths.directory,
                       TEST_CONFIG_TEMP_NAME) < 0) ||
        (testBuildPath(paths.pid_path, paths.directory,
                       TEST_PID_FILE_NAME) < 0))
    {
        perror("path");
        (void)rmdir(paths.directory);
        return EXIT_FAILURE;
    }

    if (testScenarioReload(&paths) < 0)
    {
        failures++;
    }

    if (testScenarioInterrupt(&paths) < 0)
    {
        failures++;
    }

    if (testScenarioWorkerFailure(&paths) < 0)
    {
        failures++;
    }

    (void)unlink(paths.config_path);
    (void)unlink(paths.temp_path);
    (void)unlink(paths.pid_path);

    if (rmdir(paths.directory) < 0)
    {
        perror("rmdir");
        failures++;
    }

    if (failures != 0)
    {
        fprintf(stderr, "%d integration scenario(s) failed.\n", failures);
        return EXIT_FAILURE;
    }

    printf("All integration tests passed.\n");

    return EXIT_SUCCESS;
}
