#define _POSIX_C_SOURCE    200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>

#include "daemon.h"

/* -------------------------------------------------------------------------- */
/* Private definitions                                                        */
/* -------------------------------------------------------------------------- */

#define DAEMON_PIDFILE_MODE    ( 0644 )

/* -------------------------------------------------------------------------- */
/* Private types                                                              */
/* -------------------------------------------------------------------------- */

typedef struct
{
    int result;
    int error_number;
} daemon_startup_status_t;

/* -------------------------------------------------------------------------- */
/* Private variables                                                          */
/* -------------------------------------------------------------------------- */

static int daemon_pid_fd = -1;
static char * daemon_pid_path = NULL;

static struct stat daemon_pid_stat;

static uint8_t daemon_pid_locked = 0U;
static uint8_t daemon_pid_identity_valid = 0U;
static uint8_t daemon_initialized = 0U;

/* -------------------------------------------------------------------------- */
/* Private functions                                                          */
/* -------------------------------------------------------------------------- */

/**
 * @brief Release PID-file resources.
 *
 * Removes the PID file only if the pathname still references
 * the file originally opened by this process.
 */
static void daemonReleasePidFile( void )
{
    struct stat path_stat;

    if( ( daemon_pid_locked != 0U ) &&
        ( daemon_pid_identity_valid != 0U ) &&
        ( daemon_pid_path != NULL ) )
    {
        if( lstat( daemon_pid_path, &path_stat ) == 0 )
        {
            if( ( path_stat.st_dev == daemon_pid_stat.st_dev ) &&
                ( path_stat.st_ino == daemon_pid_stat.st_ino ) )
            {
                ( void ) unlink( daemon_pid_path );
            }
        }
    }

    if( daemon_pid_fd >= 0 )
    {
        ( void ) close( daemon_pid_fd );
        daemon_pid_fd = -1;
    }

    free( daemon_pid_path );
    daemon_pid_path = NULL;

    daemon_pid_locked = 0U;
    daemon_pid_identity_valid = 0U;
}

/**
 * @brief Create and lock daemon PID file.
 *
 * @param path PID-file path.
 *
 * @return 0 on success, -1 on failure.
 */
static int daemonCreatePidFile( char const * path )
{
    struct flock lock;
    char pid_buffer[ 32 ];
    char const * write_ptr;
    size_t remaining;
    ssize_t written;
    size_t path_length;
    int length;
    int saved_errno;

    if( path == NULL )
    {
        return 0;
    }

    path_length = strlen( path );

    daemon_pid_path = malloc( path_length + 1U );

    if( daemon_pid_path == NULL )
    {
        return -1;
    }

    memcpy( daemon_pid_path, path, path_length + 1U );

    daemon_pid_fd = open( path,
                          O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
                          DAEMON_PIDFILE_MODE );

    if( daemon_pid_fd < 0 )
    {
        saved_errno = errno;
        free( daemon_pid_path );
        daemon_pid_path = NULL;
        errno = saved_errno;
        return -1;
    }

    memset( &lock, 0, sizeof( lock ) );

    lock.l_type = F_WRLCK;
    lock.l_whence = SEEK_SET;
    lock.l_start = 0;
    lock.l_len = 0;

    if( fcntl( daemon_pid_fd, F_SETLK, &lock ) < 0 )
    {
        saved_errno = errno;
        ( void ) close( daemon_pid_fd );
        daemon_pid_fd = -1;

        free( daemon_pid_path );
        daemon_pid_path = NULL;

        errno = saved_errno;
        return -1;
    }

    daemon_pid_locked = 1U;

    if( fstat( daemon_pid_fd, &daemon_pid_stat ) < 0 )
    {
        saved_errno = errno;
        daemonReleasePidFile();
        errno = saved_errno;
        return -1;
    }

    daemon_pid_identity_valid = 1U;

    length = snprintf( pid_buffer, sizeof( pid_buffer ),
                       "%ld\n", ( long ) getpid() );

    if( ( length < 0 ) || ( ( size_t ) length >= sizeof( pid_buffer ) ) )
    {
        saved_errno = EOVERFLOW;
        daemonReleasePidFile();
        errno = saved_errno;
        return -1;
    }

    if( ftruncate( daemon_pid_fd, 0 ) < 0 )
    {
        saved_errno = errno;
        daemonReleasePidFile();
        errno = saved_errno;
        return -1;
    }

    write_ptr = pid_buffer;
    remaining = ( size_t ) length;

    while( remaining > 0U )
    {
        written = write( daemon_pid_fd, write_ptr, remaining );

        if( written < 0 )
        {
            if( errno == EINTR )
            {
                continue;
            }

            saved_errno = errno;
            daemonReleasePidFile();
            errno = saved_errno;
            return -1;
        }

        if( written == 0 )
        {
            saved_errno = EIO;
            daemonReleasePidFile();
            errno = saved_errno;
            return -1;
        }

        write_ptr += written;
        remaining -= ( size_t ) written;
    }

    return 0;
}

/**
 * @brief Configure process environment.
 *
 * @param config Daemon configuration.
 *
 * @return 0 on success, -1 on failure.
 */
static int daemonSetupProcess( daemon_init_config_t const * config )
{
    int null_fd;

    ( void ) umask( config->umask_value );

    if( ( config->working_directory != NULL ) &&
        ( chdir( config->working_directory ) < 0 ) )
    {
        return -1;
    }

    if( config->close_standard_streams != 0U )
    {
        null_fd = open( "/dev/null", O_RDWR );

        if( null_fd < 0 )
        {
            return -1;
        }

        if( ( dup2( null_fd, STDIN_FILENO ) < 0 ) ||
            ( dup2( null_fd, STDOUT_FILENO ) < 0 ) ||
            ( dup2( null_fd, STDERR_FILENO ) < 0 ) )
        {
            int saved_errno = errno;

            if( null_fd > STDERR_FILENO )
            {
                ( void ) close( null_fd );
            }

            errno = saved_errno;
            return -1;
        }

        if( null_fd > STDERR_FILENO )
        {
            ( void ) close( null_fd );
        }
    }

    return 0;
}

/**
 * @brief Write daemon startup status to parent.
 *
 * @param fd Pipe descriptor.
 * @param result Startup result.
 * @param error_number Error number.
 *
 * @return 0 on success, -1 on failure.
 */
static int daemonWriteStartupStatus( int fd,
                                     int result,
                                     int error_number )
{
    daemon_startup_status_t status;
    char const * buffer;
    size_t remaining;
    ssize_t written;

    status.result = result;
    status.error_number = error_number;

    buffer = ( char const * ) &status;
    remaining = sizeof( status );

    while( remaining > 0U )
    {
        written = write( fd, buffer, remaining );

        if( written < 0 )
        {
            if( errno == EINTR )
            {
                continue;
            }

            return -1;
        }

        if( written == 0 )
        {
            errno = EIO;
            return -1;
        }

        buffer += written;
        remaining -= ( size_t ) written;
    }

    return 0;
}

/**
 * @brief Read daemon startup status from child.
 *
 * @param fd Pipe descriptor.
 * @param status Startup status destination.
 *
 * @return 0 on success, -1 on failure.
 */
static int daemonReadStartupStatus( int fd,
                                    daemon_startup_status_t * status )
{
    char * buffer;
    size_t remaining;
    ssize_t received;

    buffer = ( char * ) status;
    remaining = sizeof( *status );

    while( remaining > 0U )
    {
        received = read( fd, buffer, remaining );

        if( received < 0 )
        {
            if( errno == EINTR )
            {
                continue;
            }

            return -1;
        }

        if( received == 0 )
        {
            errno = EIO;
            return -1;
        }

        buffer += received;
        remaining -= ( size_t ) received;
    }

    return 0;
}

/**
 * @brief Initialize background daemon process.
 *
 * Executed by the first child process.
 *
 * @param config Daemon configuration.
 * @param status_fd Startup-status pipe descriptor.
 *
 * @return 0 in final daemon process.
 */
static int daemonBackgroundInit( daemon_init_config_t const * config,
                                 int status_fd )
{
    pid_t pid;
    int saved_errno;

    /* Create a new session and detach from controlling terminal. */
    if( setsid() < 0 )
    {
        saved_errno = errno;
        ( void ) daemonWriteStartupStatus( status_fd, -1, saved_errno );
        ( void ) close( status_fd );
        _exit( EXIT_FAILURE );
    }

    /* Second fork. */
    pid = fork();

    if( pid < 0 )
    {
        saved_errno = errno;
        ( void ) daemonWriteStartupStatus( status_fd, -1, saved_errno );
        ( void ) close( status_fd );
        _exit( EXIT_FAILURE );
    }

    if( pid > 0 )
    {
        /* Intermediate child exits. */
        ( void ) close( status_fd );
        _exit( EXIT_SUCCESS );
    }

    /* Final daemon process. */

    if( daemonSetupProcess( config ) < 0 )
    {
        saved_errno = errno;
        ( void ) daemonWriteStartupStatus( status_fd, -1, saved_errno );
        ( void ) close( status_fd );
        _exit( EXIT_FAILURE );
    }

    if( daemonCreatePidFile( config->pid_file ) < 0 )
    {
        saved_errno = errno;
        ( void ) daemonWriteStartupStatus( status_fd, -1, saved_errno );
        ( void ) close( status_fd );
        _exit( EXIT_FAILURE );
    }

    daemon_initialized = 1U;

    if( daemonWriteStartupStatus( status_fd, 0, 0 ) < 0 )
    {
        daemonShutdown();
        ( void ) close( status_fd );
        _exit( EXIT_FAILURE );
    }

    ( void ) close( status_fd );

    return 0;
}

/**
 * @brief Wait for a child process to terminate.
 *
 * @param child_pid PID of the child process.
 *
 * @return 0 on success, -1 on failure.
 */
static int daemonWaitForChild( pid_t child_pid )
{
    int status;
    pid_t result;

    do
    {
        result = waitpid( child_pid, &status, 0 );
    }
    while( ( result < 0 ) && ( errno == EINTR ) );

    if( result < 0 )
    {
        return -1;
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Public functions                                                           */
/* -------------------------------------------------------------------------- */

int daemonInit( daemon_init_config_t const * config )
{
    int status_pipe[ 2 ];
    pid_t pid;
    daemon_startup_status_t status;
    int saved_errno;

    if( ( config == NULL ) || ( daemon_initialized != 0U ) )
    {
        errno = EINVAL;
        return -1;
    }

    if( ( config->mode != DAEMON_MODE_FOREGROUND ) &&
        ( config->mode != DAEMON_MODE_BACKGROUND ) &&
        ( config->mode != DAEMON_MODE_SYSTEMD ) )
    {
        errno = EINVAL;
        return -1;
    }

    /* Foreground and systemd modes use the current process. */
    if( config->mode != DAEMON_MODE_BACKGROUND )
    {
        if( daemonSetupProcess( config ) < 0 )
        {
            return -1;
        }

        if( daemonCreatePidFile( config->pid_file ) < 0 )
        {
            return -1;
        }

        daemon_initialized = 1U;

        return 0;
    }

    /* Create startup-status pipe. */
    if( pipe( status_pipe ) < 0 )
    {
        return -1;
    }

    /* First fork. */
    pid = fork();

    if( pid < 0 )
    {
        saved_errno = errno;

        ( void ) close( status_pipe[ 0 ] );
        ( void ) close( status_pipe[ 1 ] );

        errno = saved_errno;
        return -1;
    }

    if( pid > 0 )
    {
        int read_result;
        int read_errno;

        ( void ) close( status_pipe[ 1 ] );

        read_result = daemonReadStartupStatus( status_pipe[ 0 ], &status );
        read_errno = errno;

        ( void ) close( status_pipe[ 0 ] );

        /*
         * Reap the first child (the intermediate process).
         */
        if( daemonWaitForChild( pid ) < 0 )
        {
            return -1;
        }

        if( read_result < 0 )
        {
            errno = read_errno;
            return -1;
        }

        if( status.result != 0 )
        {
            errno = status.error_number;
            return -1;
        }

        /*
         * Startup succeeded. The original parent exits;
         * the final daemon process continues independently.
         */
        _exit( EXIT_SUCCESS );
    }

    /* First child process. */

    ( void ) close( status_pipe[ 0 ] );

    return daemonBackgroundInit( config, status_pipe[ 1 ] );
}

void daemonShutdown( void )
{
    if( daemon_initialized == 0U )
    {
        return;
    }

    daemonReleasePidFile();

    daemon_initialized = 0U;
}
