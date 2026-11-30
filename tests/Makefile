
CC := gcc

INC_DIR := ../inc
SRC_DIR := ../src

CFLAGS := -std=c11 -Wall -Wextra -Werror -g -pthread -lm
INCLUDES := -I$(INC_DIR)

TARGET := test_daemon

SRCS := test_daemon.c $(SRC_DIR)/daemon.c $(SRC_DIR)/daemon_signal.c

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(INCLUDES) $(CFLAGS) $^ -o $@

test_daemon_config: test_daemon_config.c ../src/daemon_config.c
	$(CC) $(INCLUDES) $(CFLAGS) $^ -o $@

test_daemon_config_errors: test_daemon_config_errors.c ../src/daemon_config.c
	$(CC) $(INCLUDES) $(CFLAGS) $^ -o $@

test_daemon_integration: test_daemon_integration.c $(SRC_DIR)/daemon.c \
                         $(SRC_DIR)/daemon_signal.c $(SRC_DIR)/daemon_config.c
	$(CC) $(INCLUDES) $(CFLAGS) $^ -o $@

# test_daemon waits for signals indefinitely, so it is built but not run.
check: $(TARGET) test_daemon_config test_daemon_config_errors \
       test_daemon_integration
	./test_daemon_config
	./test_daemon_config_errors
	./test_daemon_integration
# clean:
# 	rm -f $(TARGET)
clean:
	rm -f test_daemon test_daemon_config test_daemon_config_errors \
	      test_daemon_integration

.PHONY: all check clean
