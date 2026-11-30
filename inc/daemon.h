
#ifndef DAEMON_H
#define DAEMON_H

#include <stdint.h>
#include <sys/types.h>

/**
 * @brief Daemon execution modes.
 */
typedef enum
{
    DAEMON_MODE_FOREGROUND = 0,
    DAEMON_MODE_BACKGROUND,
    DAEMON_MODE_SYSTEMD
} daemon_mode_t;

/**
 * @brief Daemon initialization configuration.
 */
typedef struct
{
    daemon_mode_t mode;

    char const *pid_file;
    char const *working_directory;

    mode_t umask_value;

    uint8_t close_standard_streams;
} daemon_init_config_t;

/**
 * @brief Initialize daemon runtime.
 *
 * In background mode, the original parent process exits after
 * the final daemon process has initialized successfully.
 *
 * @param config Daemon configuration.
 *
 * @return 0 on success in the final daemon process, -1 on failure
 *         in foreground mode or in the original parent process.
 */
int daemonInit(daemon_init_config_t const *config);

/**
 * @brief Release daemon resources.
 */
void daemonShutdown(void);

#endif /* DAEMON_H */
