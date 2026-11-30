
#include "daemon_config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void)
{
    daemon_config_t *config = NULL;
    char const *daemon_name;
    int log_level = 3;
    uint8_t enable_feature = 0U;
    uint8_t max_connections = 0U;
    double temperature = 0.0;
    double gain = 0.0;

    char const *radio_name;
    int channel;
    uint8_t irq_pin;
    uint8_t enabled;
    double radio_gain;

    if (daemonConfigLoad("config_test.conf", &config) < 0)
    {
        perror("daemonConfigLoad");
        return EXIT_FAILURE;
    }

    if (daemonConfigGetInt(config, "LOG_LEVEL", &log_level) < 0)
    {
        perror("LOG_LEVEL");
        goto error;
    }

    if (daemonConfigGetUInt8(config, "ENABLE_FEATURE",
                             &enable_feature) < 0)
    {
        perror("ENABLE_FEATURE");
        goto error;
    }

    if (daemonConfigGetUInt8(config, "MAX_CONNECTIONS",
                             &max_connections) < 0)
    {
        perror("MAX_CONNECTIONS");
        goto error;
    }

    if (daemonConfigGetString(config, "DAEMON_NAME",
                              &daemon_name) < 0)
    {
        perror("DAEMON_NAME");
        goto error;
    }

    if (daemonConfigGetDouble(config, "TEMPERATURE", &temperature) < 0)
    {
        perror("TEMPERATURE");
        goto error;
    }

    if (daemonConfigGetDouble(config, "GAIN", &gain) < 0)
    {
        perror("GAIN");
        goto error;
    }

    printf("LOG_LEVEL      = %d\n", log_level);
    printf("ENABLE_FEATURE = %u\n", (unsigned int)enable_feature);
    printf("MAX_CONNECTIONS= %u\n", (unsigned int)max_connections);
    printf("DAEMON_NAME    = %s\n", daemon_name);
    printf("TEMPERATURE    = %.2f\n", temperature);
    printf("GAIN           = %.3f\n", gain);

    /* Missing key should return ENOENT. */
    if ((daemonConfigGetInt(config, "MISSING_KEY", &log_level) == 0) ||
        (errno != ENOENT))
    {
        fprintf(stderr, "Missing-key test failed\n");
        goto error;
    }

    /* Invalid integer should return EINVAL. */
    if ((daemonConfigGetInt(config, "INVALID_NUMBER", &log_level) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Invalid-number test failed\n");
        goto error;
    }

    /* uint8_t values above 255 should be rejected. */
    if ((daemonConfigGetUInt8(config, "OUT_OF_RANGE",
                              &max_connections) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Out-of-range test failed\n");
        goto error;
    }

    if ((daemonConfigGetDouble(config, "INVALID_FLOAT", &temperature) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Invalid-float test failed\n");
        goto error;
    }

    if ((daemonConfigGetDouble(config, "INVALID_LOCALE_FLOAT",
                            &temperature) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Invalid-locale-float test failed\n");
        goto error;
    }

    /* Test first NRF24 section. */
    if (daemonConfigGetSectionInt(config, "nrf24_1",
                                  "CHANNEL", &channel) < 0)
    {
        perror("nrf24_1 CHANNEL");
        goto error;
    }

    if (channel != 5)
    {
        fprintf(stderr, "nrf24_1 CHANNEL test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionUInt8(config, "nrf24_1",
                                    "IRQ_PIN", &irq_pin) < 0)
    {
        perror("nrf24_1 IRQ_PIN");
        goto error;
    }

    if (irq_pin != 1U)
    {
        fprintf(stderr, "nrf24_1 IRQ_PIN test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionUInt8(config, "nrf24_1",
                                    "ENABLED", &enabled) < 0)
    {
        perror("nrf24_1 ENABLED");
        goto error;
    }

    if (enabled != 1U)
    {
        fprintf(stderr, "nrf24_1 ENABLED test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionDouble(config, "nrf24_1",
                                     "GAIN", &radio_gain) < 0)
    {
        perror("nrf24_1 GAIN");
        goto error;
    }

    if (radio_gain != 1.25)
    {
        fprintf(stderr, "nrf24_1 GAIN test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionString(config, "nrf24_1",
                                     "NAME", &radio_name) < 0)
    {
        perror("nrf24_1 NAME");
        goto error;
    }

    if (strcmp(radio_name, "radio_one") != 0)
    {
        fprintf(stderr, "nrf24_1 NAME test failed\n");
        goto error;
    }

    /* Test second NRF24 section. */
    if (daemonConfigGetSectionInt(config, "nrf24_2",
                                  "CHANNEL", &channel) < 0)
    {
        perror("nrf24_2 CHANNEL");
        goto error;
    }

    if (channel != 100)
    {
        fprintf(stderr, "nrf24_2 CHANNEL test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionUInt8(config, "nrf24_2",
                                    "IRQ_PIN", &irq_pin) < 0)
    {
        perror("nrf24_2 IRQ_PIN");
        goto error;
    }

    if (irq_pin != 13U)
    {
        fprintf(stderr, "nrf24_2 IRQ_PIN test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionUInt8(config, "nrf24_2",
                                    "ENABLED", &enabled) < 0)
    {
        perror("nrf24_2 ENABLED");
        goto error;
    }

    if (enabled != 0U)
    {
        fprintf(stderr, "nrf24_2 ENABLED test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionDouble(config, "nrf24_2",
                                     "GAIN", &radio_gain) < 0)
    {
        perror("nrf24_2 GAIN");
        goto error;
    }

    if (radio_gain != -0.5)
    {
        fprintf(stderr, "nrf24_2 GAIN test failed\n");
        goto error;
    }

    if (daemonConfigGetSectionString(config, "nrf24_2",
                                     "NAME", &radio_name) < 0)
    {
        perror("nrf24_2 NAME");
        goto error;
    }

    if (strcmp(radio_name, "radio_two") != 0)
    {
        fprintf(stderr, "nrf24_2 NAME test failed\n");
        goto error;
    }

    /* Missing section should return ENOENT. */
    if ((daemonConfigGetSectionInt(config, "nrf24_missing",
                                   "CHANNEL", &channel) == 0) ||
        (errno != ENOENT))
    {
        fprintf(stderr, "Missing-section test failed\n");
        goto error;
    }

    /* Missing key in an existing section should return ENOENT. */
    if ((daemonConfigGetSectionInt(config, "nrf24_1",
                                   "MISSING_KEY", &channel) == 0) ||
        (errno != ENOENT))
    {
        fprintf(stderr, "Missing-section-key test failed\n");
        goto error;
    }

    /* Invalid integer in a section should return EINVAL. */
    channel = 123;

    if ((daemonConfigGetSectionInt(config, "nrf24_1",
                                   "INVALID_NUMBER", &channel) == 0) ||
        (errno != EINVAL) ||
        (channel != 123))
    {
        fprintf(stderr, "Section invalid-integer test failed\n");
        goto error;
    }

    /* uint8_t values above 255 should be rejected in a section. */
    irq_pin = 42U;

    if ((daemonConfigGetSectionUInt8(config, "nrf24_1",
                                     "OUT_OF_RANGE", &irq_pin) == 0) ||
        (errno != EINVAL) ||
        (irq_pin != 42U))
    {
        fprintf(stderr, "Section out-of-range test failed\n");
        goto error;
    }

    /* Invalid double in a section should return EINVAL. */
    radio_gain = 3.5;

    if ((daemonConfigGetSectionDouble(config, "nrf24_1",
                                      "INVALID_FLOAT", &radio_gain) == 0) ||
        (errno != EINVAL) ||
        (radio_gain != 3.5))
    {
        fprintf(stderr, "Section invalid-double test failed\n");
        goto error;
    }

    /* NULL output pointer should return EINVAL. */
    if ((daemonConfigGetSectionInt(config, "nrf24_1",
                                   "CHANNEL", NULL) == 0) ||
        (errno != EINVAL))
    {
        fprintf(stderr, "Section NULL-output test failed\n");
        goto error;
    }

    printf("Named-section tests passed.\n");

    printf("All configuration tests passed.\n");

    daemonConfigFree(config);

    return EXIT_SUCCESS;

error:
    daemonConfigFree(config);
    return EXIT_FAILURE;
}
