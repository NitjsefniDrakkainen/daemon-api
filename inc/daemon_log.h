
#ifndef DAEMON_LOG_H
#define DAEMON_LOG_H

#include <stdint.h>

/**
 * @defgroup daemon_log Daemon logging
 * @{
 */

/**
 * @brief Logging severity levels.
 */
typedef enum
{
    DAEMON_LOG_ERROR  = 0,
    DAEMON_LOG_NOTICE = 1,
    DAEMON_LOG_DEBUG  = 2

} daemon_log_level_t;

/**
 * @brief Initialize the logging module.
 *
 * Opens the log file and initializes internal synchronization.
 *
 * @param filename Log file path. NULL selects stderr.
 * @param level Initial logging threshold.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonLogInit(char const *filename, daemon_log_level_t level);

/**
 * @brief Change the logging threshold.
 *
 * @param level New logging threshold.
 */
void daemonLogSetLevel(daemon_log_level_t level);

/**
 * @brief Reopen the current log file.
 *
 * Useful after external log rotation.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonLogReopen(void);

/**
 * @brief Write a log message.
 *
 * @param level Message severity.
 * @param sfile Source filename.
 * @param line Source line number.
 * @param format printf-style format string.
 *
 * @return 0 on success, -1 on failure.
 */
int daemonLogAt(daemon_log_level_t level,
                char const *sfile,
                int line,
                char const *format,
                ...)
#if defined(__GNUC__) || defined(__clang__)
                __attribute__((format(printf, 4, 5)))
#endif
                ;

/**
 * @brief Close the logging module.
 */
void daemonLogClose(void);

/** @} */

#endif /* DAEMON_LOG_H */
