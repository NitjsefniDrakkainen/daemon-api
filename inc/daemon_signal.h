#ifndef DAEMON_SIGNAL_H
#define DAEMON_SIGNAL_H

/**
 * @defgroup daemon_signal Daemon signal handling
 * @brief Synchronous signal handling API for daemon applications.
 * @{
 */

/**
 * @brief Daemon signal event.
 */
typedef enum
{
    DAEMON_SIGNAL_NONE = 0,
    DAEMON_SIGNAL_SHUTDOWN,
    DAEMON_SIGNAL_RELOAD
} daemon_signal_t;

/**
 * @brief Initialize synchronous signal handling.
 *
 * Blocks SIGTERM, SIGINT and SIGHUP in the calling thread.
 * New threads inherit this signal mask.
 *
 * Must be called before creating worker threads.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonSignalInit(void);

/**
 * @brief Wait for a managed signal.
 *
 * Blocks until SIGTERM, SIGINT or SIGHUP is received.
 *
 * @param signal Pointer to receive the signal event.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonSignalWait(daemon_signal_t *signal);

/**
 * @brief Restore the calling thread's original signal mask.
 *
 * Should be called after all worker threads have stopped.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonSignalDeinit(void);

/** @} */

#endif /* DAEMON_SIGNAL_H */