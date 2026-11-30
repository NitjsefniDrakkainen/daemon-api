#define _POSIX_C_SOURCE    200809L

#include "daemon_signal.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>

/* -------------------------------------------------------------------------- */
/* Private variables                                                          */
/* -------------------------------------------------------------------------- */

static sigset_t daemon_signal_set;
static sigset_t daemon_previous_mask;

static int daemon_signal_initialized = 0;

/* -------------------------------------------------------------------------- */
/* Public functions                                                           */
/* -------------------------------------------------------------------------- */

int daemonSignalInit( void )
{
    int result;

    if( daemon_signal_initialized != 0 )
    {
        errno = EALREADY;
        return -1;
    }

    if( sigemptyset( &daemon_signal_set ) < 0 )
    {
        return -1;
    }

    if( ( sigaddset( &daemon_signal_set, SIGTERM ) < 0 ) ||
        ( sigaddset( &daemon_signal_set, SIGINT ) < 0 ) ||
        ( sigaddset( &daemon_signal_set, SIGHUP ) < 0 ) )
    {
        return -1;
    }

    /*
     * Block managed signals in the calling thread.
     * New threads will inherit this signal mask.
     */
    result = pthread_sigmask( SIG_BLOCK,
                              &daemon_signal_set,
                              &daemon_previous_mask );

    if( result != 0 )
    {
        errno = result;
        return -1;
    }

    daemon_signal_initialized = 1;

    return 0;
}

int daemonSignalWait( daemon_signal_t * signal )
{
    int signal_number;
    int result;

    if( ( signal == NULL ) || ( daemon_signal_initialized == 0 ) )
    {
        errno = EINVAL;
        return -1;
    }

    *signal = DAEMON_SIGNAL_NONE;

    result = sigwait( &daemon_signal_set, &signal_number );

    if( result != 0 )
    {
        errno = result;
        return -1;
    }

    switch( signal_number )
    {
        case SIGTERM:
        case SIGINT:
            *signal = DAEMON_SIGNAL_SHUTDOWN;
            break;

        case SIGHUP:
            *signal = DAEMON_SIGNAL_RELOAD;
            break;

        default:
            errno = EINVAL;
            return -1;
    }

    return 0;
}

int daemonSignalDeinit( void )
{
    int result;

    if( daemon_signal_initialized == 0 )
    {
        errno = EINVAL;
        return -1;
    }

    /*
     * Restore the calling thread's original signal mask.
     */
    result = pthread_sigmask( SIG_SETMASK,
                              &daemon_previous_mask,
                              NULL );

    if( result != 0 )
    {
        errno = result;
        return -1;
    }

    daemon_signal_initialized = 0;

    return 0;
}
