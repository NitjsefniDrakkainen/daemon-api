#define _POSIX_C_SOURCE    200809L

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "daemon_log.h"

/* -------------------------------------------------------------------------- */
/* Private definitions                                                        */
/* -------------------------------------------------------------------------- */

static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

static FILE * g_log_stream = NULL;
static char * g_log_filename = NULL;

static daemon_log_level_t g_log_level = DAEMON_LOG_NOTICE;

/**
 * @brief Logging level names.
 */
static char const * const g_log_level_names[] =
{
    [ DAEMON_LOG_ERROR ] = "ERROR",
    [ DAEMON_LOG_NOTICE ] = "NOTICE",
    [ DAEMON_LOG_DEBUG ] = "DEBUG"
};

/* -------------------------------------------------------------------------- */
/* Public functions                                                            */
/* -------------------------------------------------------------------------- */

int daemonLogInit( char const * filename,
                   daemon_log_level_t level )
{
    FILE * new_stream = NULL;
    char * new_filename = NULL;

    if( level > DAEMON_LOG_DEBUG )
    {
        return -1;
    }

    if( filename != NULL )
    {
        new_filename = strdup( filename );

        if( new_filename == NULL )
        {
            return -1;
        }

        new_stream = fopen( filename, "a" );

        if( new_stream == NULL )
        {
            free( new_filename );
            return -1;
        }
    }

    if( pthread_mutex_lock( &g_log_mutex ) != 0 )
    {
        if( new_stream != NULL )
        {
            ( void ) fclose( new_stream );
        }

        free( new_filename );
        return -1;
    }

    if( ( g_log_stream != NULL ) && ( g_log_stream != stderr ) )
    {
        ( void ) fclose( g_log_stream );
    }

    free( g_log_filename );

    g_log_stream = new_stream;
    g_log_filename = new_filename;
    g_log_level = level;

    ( void ) pthread_mutex_unlock( &g_log_mutex );

    return 0;
}

void daemonLogSetLevel( daemon_log_level_t level )
{
    if( level > DAEMON_LOG_DEBUG )
    {
        return;
    }

    if( pthread_mutex_lock( &g_log_mutex ) == 0 )
    {
        g_log_level = level;
        ( void ) pthread_mutex_unlock( &g_log_mutex );
    }
}

int daemonLogReopen( void )
{
    FILE * new_stream;
    FILE * old_stream;

    if( pthread_mutex_lock( &g_log_mutex ) != 0 )
    {
        return -1;
    }

    if( g_log_filename == NULL )
    {
        ( void ) pthread_mutex_unlock( &g_log_mutex );
        return 0;
    }

    new_stream = fopen( g_log_filename, "a" );

    if( new_stream == NULL )
    {
        ( void ) pthread_mutex_unlock( &g_log_mutex );
        return -1;
    }

    old_stream = g_log_stream;
    g_log_stream = new_stream;

    if( old_stream != NULL )
    {
        ( void ) fclose( old_stream );
    }

    ( void ) pthread_mutex_unlock( &g_log_mutex );

    return 0;
}

int daemonLogAt( daemon_log_level_t level,
                 char const * sfile,
                 int line,
                 char const * format,
                 ... )
{
    struct timespec timestamp = { 0 };
    struct tm local_time;
    char time_buffer[ 32 ];

    va_list args;
    FILE * stream;
    int result = -1;

    if( ( level > DAEMON_LOG_DEBUG ) ||
        ( sfile == NULL ) ||
        ( format == NULL ) )
    {
        return -1;
    }

    if( pthread_mutex_lock( &g_log_mutex ) != 0 )
    {
        return -1;
    }

    if( level > g_log_level )
    {
        ( void ) pthread_mutex_unlock( &g_log_mutex );
        return 0;
    }

    stream = ( g_log_stream != NULL ) ? g_log_stream : stderr;

    if( clock_gettime( CLOCK_REALTIME, &timestamp ) == 0 )
    {
        if( localtime_r( &timestamp.tv_sec, &local_time ) != NULL )
        {
            ( void ) strftime( time_buffer,
                               sizeof( time_buffer ),
                               "%Y-%m-%d %H:%M:%S",
                               &local_time );
        }
        else
        {
            ( void ) snprintf( time_buffer,
                               sizeof( time_buffer ),
                               "unknown-time" );
        }
    }
    else
    {
        ( void ) snprintf( time_buffer,
                           sizeof( time_buffer ),
                           "unknown-time" );
    }

    va_start( args, format );

    if( fprintf( stream,
                 "%s.%03ld [%s] [%ld] %s:%d: ",
                 time_buffer,
                 timestamp.tv_nsec / 1000000L,
                 g_log_level_names[ level ],
                 ( long ) getpid(),
                 sfile,
                 line ) >= 0 )
    {
        if( vfprintf( stream, format, args ) >= 0 )
        {
            if( fputc( '\n', stream ) != EOF )
            {
                result = ( fflush( stream ) == 0 ) ? 0 : -1;
            }
        }
    }

    va_end( args );

    ( void ) pthread_mutex_unlock( &g_log_mutex );

    return result;
}

void daemonLogClose( void )
{
    if( pthread_mutex_lock( &g_log_mutex ) != 0 )
    {
        return;
    }

    if( ( g_log_stream != NULL ) && ( g_log_stream != stderr ) )
    {
        ( void ) fclose( g_log_stream );
    }

    g_log_stream = NULL;

    free( g_log_filename );
    g_log_filename = NULL;

    ( void ) pthread_mutex_unlock( &g_log_mutex );
}
