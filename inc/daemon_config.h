
#ifndef DAEMON_CONFIG_H
#define DAEMON_CONFIG_H

#include <stdint.h>

/**
 * @defgroup daemon_config Daemon configuration
 * @brief Configuration file parsing and value access.
 * @{
 */

/**
 * @brief Opaque configuration object.
 */
typedef struct daemon_config daemon_config_t;

/**
 * @brief Load a configuration file.
 *
 * Loads key=value pairs from a configuration file. Keys before the
 * first section header belong to the default section. Named sections
 * use INI-style [section_name] headers; each header starts a new
 * section that lasts until the next header or the end of the file.
 * Once a named section has started, the default section cannot be
 * reopened.
 *
 * Keys and section names must match [A-Za-z_][A-Za-z0-9_]*. Leading
 * and trailing whitespace around keys, values and section names is
 * removed. Values may be empty.
 *
 * Blank lines and lines whose first non-whitespace character is '#'
 * are ignored. Inline comments are not supported: a '#' elsewhere in a
 * key=value line is part of the value.
 *
 * Duplicate keys within a section are rejected. The same key may
 * appear in different sections. Duplicate section names are rejected,
 * so a named section cannot be reopened later in the file.
 *
 * @param path Configuration file path.
 * @param config Pointer receiving the configuration object. On failure,
 *               *config is set to NULL if config is not NULL.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument, invalid configuration syntax, invalid
 *              key or section name, or embedded NUL character.
 *            - EEXIST Duplicate key within a section, or duplicate section.
 *            - ENOMEM Memory allocation failed.
 *            - EIO Error reading the file.
 *            - Any value set by fopen(), getline() or fclose().
 */
int daemonConfigLoad(char const *path, daemon_config_t **config);

/**
 * @brief Free a configuration object and all associated resources.
 *
 * Releases all section names, keys, values, and dynamically allocated
 * arrays owned by the configuration object.
 *
 * @param config Configuration object. NULL is accepted.
 */
void daemonConfigFree(daemon_config_t *config);

/**
 * @brief Get a string configuration value.
 *
 * Looks up the key in the default section. The returned string is
 * owned by the configuration object and remains valid until
 * daemonConfigFree() is called.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param key Configuration key.
 * @param value Pointer to receive the string value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or key.
 *            - ENOENT Key not found.
 */
int daemonConfigGetString(daemon_config_t const *config,
                          char const *key,
                          char const **value);

/**
 * @brief Get an integer configuration value.
 *
 * Looks up the key in the default section.
 *
 * The value must be an optional '+' or '-' sign followed by decimal
 * digits, within the range of int.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param key Configuration key.
 * @param value Pointer to receive the integer value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or key, or the value cannot be
 *              converted.
 *            - ENOENT Key not found.
 */
int daemonConfigGetInt(daemon_config_t const *config,
                       char const *key,
                       int *value);

/**
 * @brief Get an unsigned 8-bit configuration value.
 *
 * Looks up the key in the default section.
 *
 * The value must be an optional '+' sign followed by decimal digits,
 * in the range 0 to 255. A '-' sign is rejected.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param key Configuration key.
 * @param value Pointer to receive the value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or key, or the value cannot be
 *              converted.
 *            - ENOENT Key not found.
 */
int daemonConfigGetUInt8(daemon_config_t const *config,
                         char const *key,
                         uint8_t *value);

/**
 * @brief Get a floating-point configuration value.
 *
 * Looks up the key in the default section.
 *
 * The value must be a valid finite decimal or hexadecimal floating-point
 * number, interpreted using the C numeric locale. Values for which
 * strtod_l() reports a range error are rejected.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param key Configuration key.
 * @param value Pointer to receive the floating-point value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument or key, or the value cannot be
 *              converted.
 *            - ENOENT Key not found.
 *            - ENOMEM The C numeric locale could not be created.
 */
int daemonConfigGetDouble(daemon_config_t const *config,
                          char const *key,
                          double *value);

/**
 * @brief Get a string configuration value from a section.
 *
 * The returned string is owned by the configuration object and remains
 * valid until daemonConfigFree() is called.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param section Section name, or NULL for the default section.
 * @param key Configuration key.
 * @param value Pointer to receive the string value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument, key or section name.
 *            - ENOENT Section or key not found.
 */
int daemonConfigGetSectionString(daemon_config_t const *config,
                                 char const *section,
                                 char const *key,
                                 char const **value);

/**
 * @brief Get an integer configuration value from a section.
 *
 * The value must be an optional '+' or '-' sign followed by decimal
 * digits, within the range of int.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param section Section name, or NULL for the default section.
 * @param key Configuration key.
 * @param value Pointer to receive the integer value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument, key or section name, or the value
 *              cannot be converted.
 *            - ENOENT Section or key not found.
 */
int daemonConfigGetSectionInt(daemon_config_t const *config,
                              char const *section,
                              char const *key,
                              int *value);

/**
 * @brief Get an unsigned 8-bit configuration value from a section.
 *
 * The value must be an optional '+' sign followed by decimal digits,
 * in the range 0 to 255. A '-' sign is rejected.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param section Section name, or NULL for the default section.
 * @param key Configuration key.
 * @param value Pointer to receive the value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument, key or section name, or the value
 *              cannot be converted.
 *            - ENOENT Section or key not found.
 */
int daemonConfigGetSectionUInt8(daemon_config_t const *config,
                                char const *section,
                                char const *key,
                                uint8_t *value);

/**
 * @brief Get a floating-point configuration value from a section.
 *
 * The value must be a valid finite decimal or hexadecimal floating-point
 * number, interpreted using the C numeric locale. Values for which
 * strtod_l() reports a range error are rejected.
 *
 * On failure, *value is left unchanged.
 *
 * @param config Configuration object.
 * @param section Section name, or NULL for the default section.
 * @param key Configuration key.
 * @param value Pointer to receive the floating-point value.
 *
 * @retval 0  Success.
 * @retval -1 Failure; errno is set to one of:
 *            - EINVAL Invalid argument, key or section name, or the value
 *              cannot be converted.
 *            - ENOENT Section or key not found.
 *            - ENOMEM The C numeric locale could not be created.
 */
int daemonConfigGetSectionDouble(daemon_config_t const *config,
                                 char const *section,
                                 char const *key,
                                 double *value);

/** @} */

#endif /* DAEMON_CONFIG_H */
