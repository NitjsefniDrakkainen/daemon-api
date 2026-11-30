#define _GNU_SOURCE
#define _POSIX_C_SOURCE    200809L

#include "daemon_config.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <locale.h>

/* -------------------------------------------------------------------------- */
/* Private types                                                              */
/* -------------------------------------------------------------------------- */

/**
 * @brief Configuration key/value entry.
 */
typedef struct
{
    char * key;       /**< Configuration key. */
    char * value;     /**< Configuration value. */
} daemon_config_entry_t;

/**
 * @brief Configuration section containing key/value entries.
 */
typedef struct
{
    char * name;                     /**< Section name; NULL for default section. */
    daemon_config_entry_t * entries; /**< Array of configuration entries. */
    size_t count;                    /**< Number of entries currently stored. */
    size_t capacity;                 /**< Allocated entry array capacity. */
} daemon_config_section_t;

/**
 * @brief Configuration object containing multiple sections.
 */
struct daemon_config
{
    daemon_config_section_t * sections; /**< Array of configuration sections. */
    size_t count;                       /**< Number of sections currently stored. */
    size_t capacity;                    /**< Allocated section array capacity. */
};


/* -------------------------------------------------------------------------- */
/* Private functions                                                          */
/* -------------------------------------------------------------------------- */

/**
 * @brief Remove leading and trailing whitespace from a string.
 *
 * The string is modified in place.
 *
 * @param string String to trim.
 *
 * @return Pointer to the first non-whitespace character.
 */
static char *daemonConfigTrim( char * string );

/**
 * @brief Find an entry by key.
 *
 * @param section Configuration section.
 * @param key Configuration key.
 *
 * @return Pointer to the entry, or NULL if not found.
 */
static daemon_config_entry_t const * daemonConfigFind( daemon_config_section_t const * section,
                                                       char const * key );

/**
 * @brief Validate a configuration key.
 *
 * Valid keys follow the syntax [A-Za-z_][A-Za-z0-9_]*.
 *
 * @param key Configuration key.
 *
 * @return 1 if valid, 0 otherwise.
 */
static int daemonConfigIsValidKey( char const * key );

/**
 * @brief Add a key/value pair to a configuration section.
 *
 * The key must follow the configuration key naming rules.
 * Duplicate keys within the same section are rejected.
 *
 * @param section Configuration section.
 * @param key Configuration key.
 * @param value Configuration value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or key.
 *            - EEXIST Key already exists in the section.
 *            - ENOMEM Memory allocation failed or capacity overflow.
 */
static int daemonConfigAdd( daemon_config_section_t * section,
                            char const * key,
                            char const * value );

/**
 * @brief Find a configuration section by name.
 *
 * @param config Configuration object.
 * @param name Section name; NULL identifies the default section.
 *
 * @return Pointer to the section, or NULL if not found.
 */
static daemon_config_section_t const * daemonConfigFindSection( daemon_config_t const * config,
                                                                char const * name );

/**
 * @brief Add a named configuration section.
 *
 * The section name must follow the configuration key naming rules.
 * Duplicate section names are rejected.
 *
 * @param config Configuration object.
 * @param name Section name.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or section name.
 *            - EEXIST Section already exists.
 *            - ENOMEM Memory allocation failed or capacity overflow.
 */
static int daemonConfigAddSection( daemon_config_t * config,
                                   char const * name );

/**
 * @brief Retrieve a string value from a configuration section.
 *
 * A NULL section name identifies the default section.
 *
 * @param config Configuration object.
 * @param section_name Section name, or NULL for the default section.
 * @param key Configuration key.
 * @param value Pointer receiving the value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument.
 *            - ENOENT Section or key not found.
 */
static int daemonConfigGetSectionValue( daemon_config_t const * config,
                                        char const * section_name,
                                        char const * key,
                                        char const ** value );

/**
 * @brief Convert a string to an int value.
 *
 * Accepts an optional '+' or '-' sign followed by decimal digits,
 * within the range of int.
 * On failure, *value is left unchanged.
 *
 * @param string String to convert.
 * @param value Pointer receiving the converted value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or value.
 */
static int daemonConfigGetIntValue( char const * string,
                                    int * value );

/**
 * @brief Convert a string to an unsigned 8-bit value.
 *
 * Accepts an optional '+' sign followed by decimal digits, in the
 * range 0 to 255. A '-' sign is rejected.
 * On failure, *value is left unchanged.
 *
 * @param string String to convert.
 * @param value Pointer receiving the converted value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or value.
 */
static int daemonConfigGetUInt8Value( char const * string,
                                      uint8_t * value );

/**
 * @brief Convert a string to a double value.
 *
 * Accepts a finite decimal or hexadecimal floating-point number,
 * interpreted using the C numeric locale. Values for which
 * strtod_l() reports a range error are rejected.
 * On failure, *value is left unchanged.
 *
 * @param string String to convert.
 * @param value Pointer receiving the converted value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or value.
 *            - ENOMEM The C numeric locale could not be created.
 */
static int daemonConfigGetDoubleValue( char const * string,
                                       double * value );


/* -------------------------------------------------------------------------- */
/* Public functions                                                           */
/* -------------------------------------------------------------------------- */

int daemonConfigLoad( char const * path,
                      daemon_config_t ** config )
{
    FILE * file;
    daemon_config_t * new_config;
    char * line;
    size_t line_capacity;
    size_t current_section_index;
    ssize_t line_length;
    int saved_errno;

    if( ( path == NULL ) || ( path[ 0 ] == '\0' ) || ( config == NULL ) )
    {
        errno = EINVAL;
        return -1;
    }

    *config = NULL;

    file = fopen( path, "r" );

    if( file == NULL )
    {
        return -1;
    }

    new_config = calloc( 1U, sizeof( *new_config ) );

    if( new_config == NULL )
    {
        saved_errno = errno;
        ( void ) fclose( file );
        errno = saved_errno;
        return -1;
    }

    /* Create the default (unnamed) section. */
    new_config->sections = calloc( 1U, sizeof( *new_config->sections ) );

    if( new_config->sections == NULL )
    {
        saved_errno = errno;
        ( void ) fclose( file );
        daemonConfigFree( new_config );
        errno = saved_errno;
        return -1;
    }

    new_config->count = 1U;
    new_config->capacity = 1U;
    current_section_index = 0U;

    line = NULL;
    line_capacity = 0U;

    for( ;; )
    {
        errno = 0;
        line_length = getline( &line, &line_capacity, file );

        if( line_length < 0 )
        {
            if( errno != 0 )
            {
                goto error;
            }

            if( ferror( file ) != 0 )
            {
                errno = EIO;
                goto error;
            }

            if( feof( file ) != 0 )
            {
                break;
            }

            errno = EIO;
            goto error;
        }

        char * key;
        char * value;
        char * separator;

        /* Reject embedded NUL characters. */
        if( memchr( line, '\0', ( size_t ) line_length ) != NULL )
        {
            errno = EINVAL;
            goto error;
        }

        key = daemonConfigTrim( line );

        /* Ignore blank lines and comments. */
        if( ( key[ 0 ] == '\0' ) || ( key[ 0 ] == '#' ) )
        {
            continue;
        }

        /* Process section header. */
        if( key[ 0 ] == '[' )
        {
            char * section_name;
            char * closing_bracket;

            section_name = key + 1U;
            closing_bracket = strchr( section_name, ']' );

            if( ( closing_bracket == NULL ) ||
                ( closing_bracket[ 1 ] != '\0' ) )
            {
                errno = EINVAL;
                goto error;
            }

            *closing_bracket = '\0';
            section_name = daemonConfigTrim( section_name );

            if( ( section_name[ 0 ] == '\0' ) || ( daemonConfigAddSection( new_config, section_name ) < 0 ) )
            {
                if( section_name[ 0 ] == '\0' )
                {
                    errno = EINVAL;
                }

                goto error;
            }

            current_section_index = new_config->count - 1U;

            continue;
        }

        /* Process key/value pair. */
        separator = strchr( key, '=' );

        if( separator == NULL )
        {
            errno = EINVAL;
            goto error;
        }

        *separator = '\0';

        value = daemonConfigTrim( separator + 1U );
        key = daemonConfigTrim( key );

        if( ( key[ 0 ] == '\0' ) || ( daemonConfigAdd( &new_config->sections[ current_section_index ], key,
                                                       value ) < 0 ) )
        {
            if( key[ 0 ] == '\0' )
            {
                errno = EINVAL;
            }

            goto error;
        }
    }

    free( line );

    if( fclose( file ) != 0 )
    {
        saved_errno = errno;
        daemonConfigFree( new_config );
        errno = saved_errno;
        return -1;
    }

    *config = new_config;

    return 0;

error:
    saved_errno = errno;

    free( line );
    ( void ) fclose( file );
    daemonConfigFree( new_config );

    errno = saved_errno;

    return -1;
}

void daemonConfigFree( daemon_config_t * config )
{
    size_t section_index;
    size_t entry_index;

    if( config == NULL )
    {
        return;
    }

    for(section_index = 0U; section_index < config->count; section_index++)
    {
        daemon_config_section_t * section = &config->sections[ section_index ];

        free( section->name );

        for(entry_index = 0U;
            entry_index < section->count;
            entry_index++)
        {
            free( section->entries[ entry_index ].key );
            free( section->entries[ entry_index ].value );
        }

        free( section->entries );
    }

    free( config->sections );
    free( config );
}

int daemonConfigGetString( daemon_config_t const * config,
                           char const * key,
                           char const ** value )
{
    return daemonConfigGetSectionValue( config, NULL, key, value );
}

int daemonConfigGetInt( daemon_config_t const * config,
                        char const * key,
                        int * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, NULL, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetIntValue( string, value );
}

int daemonConfigGetUInt8( daemon_config_t const * config,
                          char const * key,
                          uint8_t * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, NULL, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetUInt8Value( string, value );
}

int daemonConfigGetDouble( daemon_config_t const * config,
                           char const * key,
                           double * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, NULL, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetDoubleValue( string, value );
}

int daemonConfigGetSectionString( daemon_config_t const * config,
                                  char const * section,
                                  char const * key,
                                  char const ** value )
{
    return daemonConfigGetSectionValue( config, section, key, value );
}

int daemonConfigGetSectionInt( daemon_config_t const * config,
                               char const * section,
                               char const * key,
                               int * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, section, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetIntValue( string, value );
}

int daemonConfigGetSectionUInt8( daemon_config_t const * config,
                                 char const * section,
                                 char const * key,
                                 uint8_t * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, section, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetUInt8Value( string, value );
}

int daemonConfigGetSectionDouble( daemon_config_t const * config,
                                  char const * section,
                                  char const * key,
                                  double * value )
{
    char const * string;

    if( value == NULL )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigGetSectionValue( config, section, key, &string ) < 0 )
    {
        return -1;
    }

    return daemonConfigGetDoubleValue( string, value );
}

/* -------------------------------------------------------------------------- */
/* Private functions definitions                                              */
/* -------------------------------------------------------------------------- */

static char *daemonConfigTrim( char * string )
{
    char * end;

    while( isspace( ( unsigned char ) *string ) != 0 )
    {
        string++;
    }

    end = string + strlen( string );

    while( ( end > string ) &&
           ( isspace( ( unsigned char ) end[ -1 ] ) != 0 ) )
    {
        end--;
    }

    *end = '\0';

    return string;
}

static daemon_config_entry_t const * daemonConfigFind( daemon_config_section_t const * section,
                                                       char const * key )
{
    size_t index;

    for(index = 0U; index < section->count; index++)
    {
        if( strcmp( section->entries[ index ].key, key ) == 0 )
        {
            return &section->entries[ index ];
        }
    }

    return NULL;
}

static int daemonConfigIsValidKey( char const * key )
{
    size_t index;

    if( ( key == NULL ) || ( key[ 0 ] == '\0' ) )
    {
        return 0;
    }

    if( !( ( ( key[ 0 ] >= 'A' ) && ( key[ 0 ] <= 'Z' ) ) ||
           ( ( key[ 0 ] >= 'a' ) && ( key[ 0 ] <= 'z' ) ) ||
           ( key[ 0 ] == '_' ) ) )
    {
        return 0;
    }

    for(index = 1U; key[ index ] != '\0'; index++)
    {
        if( !( ( ( key[ index ] >= 'A' ) && ( key[ index ] <= 'Z' ) ) ||
               ( ( key[ index ] >= 'a' ) && ( key[ index ] <= 'z' ) ) ||
               ( ( key[ index ] >= '0' ) && ( key[ index ] <= '9' ) ) ||
               ( key[ index ] == '_' ) ) )
        {
            return 0;
        }
    }

    return 1;
}

static int daemonConfigAdd( daemon_config_section_t * section,
                            char const * key,
                            char const * value )
{
    daemon_config_entry_t * entries;
    char * key_copy;
    char * value_copy;
    size_t new_capacity;

    if( ( section == NULL ) || ( key == NULL ) ||
        ( value == NULL ) || ( daemonConfigIsValidKey( key ) == 0 ) )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigFind( section, key ) != NULL )
    {
        errno = EEXIST;
        return -1;
    }

    key_copy = strdup( key );

    if( key_copy == NULL )
    {
        return -1;
    }

    value_copy = strdup( value );

    if( value_copy == NULL )
    {
        free( key_copy );
        return -1;
    }

    if( section->count == section->capacity )
    {
        if( section->capacity == 0U )
        {
            new_capacity = 8U;
        }
        else
        {
            if( section->capacity > ( SIZE_MAX / 2U ) )
            {
                free( key_copy );
                free( value_copy );
                errno = ENOMEM;
                return -1;
            }

            new_capacity = section->capacity * 2U;
        }

        if( new_capacity > ( SIZE_MAX / sizeof( *entries ) ) )
        {
            free( key_copy );
            free( value_copy );
            errno = ENOMEM;
            return -1;
        }

        entries = realloc( section->entries,
                           new_capacity * sizeof( *entries ) );

        if( entries == NULL )
        {
            free( key_copy );
            free( value_copy );
            return -1;
        }

        section->entries = entries;
        section->capacity = new_capacity;
    }

    section->entries[ section->count ].key = key_copy;
    section->entries[ section->count ].value = value_copy;
    section->count++;

    return 0;
}

static daemon_config_section_t const * daemonConfigFindSection( daemon_config_t const * config,
                                                                char const * name )
{
    size_t i;

    for(i = 0U; i < config->count; i++)
    {
        if( ( name == NULL ) && ( config->sections[ i ].name == NULL ) )
        {
            return &config->sections[ i ];
        }

        if( ( name != NULL ) &&
            ( config->sections[ i ].name != NULL ) &&
            ( strcmp( config->sections[ i ].name, name ) == 0 ) )
        {
            return &config->sections[ i ];
        }
    }

    return NULL;
}

static int daemonConfigAddSection( daemon_config_t * config,
                                   char const * name )
{
    daemon_config_section_t * new_sections;
    char * name_copy;
    size_t new_capacity;

    if( ( config == NULL ) || ( name == NULL ) )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigIsValidKey( name ) == 0 )
    {
        errno = EINVAL;
        return -1;
    }

    if( daemonConfigFindSection( config, name ) != NULL )
    {
        errno = EEXIST;
        return -1;
    }

    name_copy = strdup( name );

    if( name_copy == NULL )
    {
        return -1;
    }

    if( config->count == config->capacity )
    {
        if( config->capacity > ( SIZE_MAX / 2U ) )
        {
            free( name_copy );
            errno = ENOMEM;
            return -1;
        }

        new_capacity = ( config->capacity == 0U ) ? 8U : config->capacity * 2U;

        if( new_capacity > ( SIZE_MAX / sizeof( *new_sections ) ) )
        {
            free( name_copy );
            errno = ENOMEM;
            return -1;
        }

        new_sections = realloc( config->sections,
                                new_capacity * sizeof( *new_sections ) );

        if( new_sections == NULL )
        {
            free( name_copy );
            return -1;
        }

        config->sections = new_sections;
        config->capacity = new_capacity;
    }

    config->sections[ config->count ].name = name_copy;
    config->sections[ config->count ].entries = NULL;
    config->sections[ config->count ].count = 0U;
    config->sections[ config->count ].capacity = 0U;

    config->count++;

    return 0;
}

static int daemonConfigGetSectionValue( daemon_config_t const * config,
                                        char const * section_name,
                                        char const * key,
                                        char const ** value )
{
    daemon_config_section_t const * section;
    daemon_config_entry_t const * entry;

    if( ( config == NULL ) || ( value == NULL ) ||
        ( daemonConfigIsValidKey( key ) == 0 ) )
    {
        errno = EINVAL;
        return -1;
    }

    if( ( section_name != NULL ) &&
        ( daemonConfigIsValidKey( section_name ) == 0 ) )
    {
        errno = EINVAL;
        return -1;
    }

    section = daemonConfigFindSection( config, section_name );

    if( section == NULL )
    {
        errno = ENOENT;
        return -1;
    }

    entry = daemonConfigFind( section, key );

    if( entry == NULL )
    {
        errno = ENOENT;
        return -1;
    }

    *value = entry->value;

    return 0;
}

static int daemonConfigGetIntValue( char const * string,
                                    int * value )
{
    char * end;
    long parsed_value;

    if( ( string == NULL ) || ( value == NULL ) || ( string[ 0 ] == '\0' ) )
    {
        errno = EINVAL;
        return -1;
    }

    errno = 0;
    parsed_value = strtol( string, &end, 10 );

    if( ( errno == ERANGE ) ||
        ( end == string ) ||
        ( *end != '\0' ) ||
        ( parsed_value < INT_MIN ) ||
        ( parsed_value > INT_MAX ) )
    {
        errno = EINVAL;
        return -1;
    }

    *value = ( int ) parsed_value;

    return 0;
}

static int daemonConfigGetUInt8Value( char const * string,
                                      uint8_t * value )
{
    char * end;
    unsigned long parsed_value;

    if( ( string == NULL ) || ( value == NULL ) ||
        ( string[ 0 ] == '\0' ) || ( string[ 0 ] == '-' ) )
    {
        errno = EINVAL;
        return -1;
    }

    errno = 0;
    parsed_value = strtoul( string, &end, 10 );

    if( ( errno == ERANGE ) ||
        ( end == string ) ||
        ( *end != '\0' ) ||
        ( parsed_value > UINT8_MAX ) )
    {
        errno = EINVAL;
        return -1;
    }

    *value = ( uint8_t ) parsed_value;

    return 0;
}

static int daemonConfigGetDoubleValue( char const * string,
                                       double * value )
{
    char * end;
    double parsed_value;
    locale_t c_locale;
    int saved_errno;

    if( ( string == NULL ) || ( value == NULL ) || ( string[ 0 ] == '\0' ) )
    {
        errno = EINVAL;
        return -1;
    }

    /* Create a locale using the standard C numeric format. */
    c_locale = newlocale( LC_NUMERIC_MASK, "C", ( locale_t ) 0 );

    if( c_locale == ( locale_t ) 0 )
    {
        return -1;
    }

    errno = 0;
    parsed_value = strtod_l( string, &end, c_locale );
    saved_errno = errno;

    freelocale( c_locale );

    if( ( saved_errno == ERANGE ) ||
        ( end == string ) ||
        ( *end != '\0' ) ||
        ( isfinite( parsed_value ) == 0 ) )
    {
        errno = EINVAL;
        return -1;
    }

    *value = parsed_value;

    return 0;
}
