#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "daemon_config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <assert.h>

/* -------------------------------------------------------------------------- */
/* Private functions                                                          */
/* -------------------------------------------------------------------------- */

static int testLoadError(char const *path, int expected_errno)
{
    daemon_config_t *config = NULL;
    int result;

    errno = 0;
    result = daemonConfigLoad(path, &config);

    if (result != -1)
    {
        fprintf(stderr, "Expected load failure: %s\n", path);
        daemonConfigFree(config);
        return -1;
    }

    if (errno != expected_errno)
    {
        fprintf(stderr,
                "Unexpected errno for %s: expected %d, got %d\n",
                path,
                expected_errno,
                errno);
        daemonConfigFree(config);
        return -1;
    }

    if (config != NULL)
    {
        fprintf(stderr, "Configuration pointer should be NULL\n");
        daemonConfigFree(config);
        return -1;
    }

    return 0;
}

static void testWhitespace(void)
{
    daemon_config_t *config = NULL;
    char const *string_value = NULL;
    int int_value = 0;

    if (daemonConfigLoad("config_whitespace.conf", &config) < 0)
    {
        perror("daemonConfigLoad");
        exit(EXIT_FAILURE);
    }

    assert(daemonConfigGetInt(config, "LOG_LEVEL", &int_value) == 0);
    assert(int_value == 2);

    assert(daemonConfigGetString(config, "DAEMON_NAME", &string_value) == 0);
    assert(strcmp(string_value, "test_daemon") == 0);

    assert(daemonConfigGetString(config, "PATH", &string_value) == 0);
    assert(strcmp(string_value, "/tmp/my daemon") == 0);

    assert(daemonConfigGetString(config, "EQUALS_VALUE", &string_value) == 0);
    assert(strcmp(string_value, "key=value=another") == 0);

    assert(daemonConfigGetString(config, "HASH_VALUE", &string_value) == 0);
    assert(strcmp(string_value, "value#with#hash") == 0);

    assert(daemonConfigGetString(config, "TAB_VALUE", &string_value) == 0);
    assert(strcmp(string_value, "tab separated") == 0);

    assert(daemonConfigGetString(config, "EMPTY_VALUE", &string_value) == 0);
    assert(strcmp(string_value, "") == 0);

    daemonConfigFree(config);

    printf("Whitespace and comment test passed.\n");
}

static void testCRLF(void)
{
    daemon_config_t *config = NULL;
    char const *string_value = NULL;
    int int_value = 0;

    if (daemonConfigLoad("config_crlf.conf", &config) < 0)
    {
        perror("daemonConfigLoad");
        exit(EXIT_FAILURE);
    }

    assert(daemonConfigGetInt(config, "LOG_LEVEL", &int_value) == 0);
    assert(int_value == 2);

    assert(daemonConfigGetString(config, "DAEMON_NAME", &string_value) == 0);
    assert(strcmp(string_value, "test_daemon") == 0);

    assert(daemonConfigGetString(config, "PATH", &string_value) == 0);
    assert(strcmp(string_value, "/tmp/test path") == 0);

    daemonConfigFree(config);

    printf("CRLF line ending test passed.\n");
}

/* -------------------------------------------------------------------------- */
/* Main                                                                       */
/* -------------------------------------------------------------------------- */

int main(void)
{
    daemon_config_t *config = NULL;
    char const *string_value;
    int numeric_value = 123;
    int result;
    int file_descriptor;
    char directory[] = "/tmp/daemon-config-test-XXXXXX";
    char unreadable_path[256];

    /* ---------------------------------------------------------------------- */
    /* Empty value                                                            */
    /* ---------------------------------------------------------------------- */

    if (daemonConfigLoad("config_empty_value.conf", &config) < 0)
    {
        perror("config_empty_value.conf");
        goto error;
    }

    if (daemonConfigGetString(config, "EMPTY_VALUE", &string_value) < 0)
    {
        perror("EMPTY_VALUE");
        goto error;
    }

    if (string_value[0] != '\0')
    {
        fprintf(stderr, "Empty string test failed\n");
        goto error;
    }

    if ((daemonConfigGetInt(config, "EMPTY_VALUE", &numeric_value) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Empty numeric value test failed\n");
        goto error;
    }

    if (numeric_value != 123)
    {
        fprintf(stderr, "Output value changed after failed conversion\n");
        goto error;
    }

    daemonConfigFree(config);
    config = NULL;

    printf("Empty value test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Malformed line                                                         */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("config_malformed.conf", EINVAL) < 0)
    {
        goto error;
    }

    printf("Malformed line test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Empty key                                                              */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("config_empty_key.conf", EINVAL) < 0)
    {
        goto error;
    }

    printf("Empty key test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Invalid characters in key.                                             */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("config_invalid_key.conf", EINVAL) < 0)
    {
        goto error;
    }

    printf("Invalid key character test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Key cannot start with a digit.                                         */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("config_invalid_key_start.conf", EINVAL) < 0)
    {
        goto error;
    }

    printf("Invalid key start test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Duplicate key                                                          */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("config_duplicate.conf", EEXIST) < 0)
    {
        goto error;
    }

    printf("Duplicate key test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Missing file                                                           */
    /* ---------------------------------------------------------------------- */

    if (testLoadError("nonexistent_config_file.conf", ENOENT) < 0)
    {
        goto error;
    }

    printf("Missing file test passed.\n");

    /* ---------------------------------------------------------------------- */
    /* Unreadable file                                                        */
    /* ---------------------------------------------------------------------- */

    /*
     * Root can normally bypass file permission restrictions.
     * Skip this test when running as root.
     */
    if (geteuid() != 0)
    {
        if (mkdtemp(directory) == NULL)
        {
            perror("mkdtemp");
            goto error;
        }

        if (snprintf(unreadable_path,
                     sizeof(unreadable_path),
                     "%s/config.conf",
                     directory) >= (int)sizeof(unreadable_path))
        {
            fprintf(stderr, "Test path is too long\n");
            (void)rmdir(directory);
            goto error;
        }

        file_descriptor = open(unreadable_path,
                               O_WRONLY | O_CREAT | O_EXCL,
                               0600);

        if (file_descriptor < 0)
        {
            perror("open");
            (void)rmdir(directory);
            goto error;
        }

        if (close(file_descriptor) < 0)
        {
            perror("close");
            (void)unlink(unreadable_path);
            (void)rmdir(directory);
            goto error;
        }

        if (chmod(unreadable_path, 0000) < 0)
        {
            perror("chmod");
            (void)unlink(unreadable_path);
            (void)rmdir(directory);
            goto error;
        }

        result = testLoadError(unreadable_path, EACCES);

        /* Restore permissions so the file can be removed. */
        (void)chmod(unreadable_path, 0600);
        (void)unlink(unreadable_path);
        (void)rmdir(directory);

        if (result < 0)
        {
            goto error;
        }

        printf("Unreadable file test passed.\n");
    }
    else
    {
        printf("Unreadable file test skipped (running as root).\n");
    }

    testWhitespace();
    testCRLF();

    printf("All configuration error tests passed.\n");

    return EXIT_SUCCESS;

error:
    daemonConfigFree(config);
    return EXIT_FAILURE;
}
