# tests/foundation Makefile - route_car 01 主机桩测试（WSL Ubuntu gcc 运行）
#
#   make          # 编译全部
#   make test     # 编译并运行全部
#   make clean
CC ?= gcc
CFLAGS = -Wall -Wextra -std=c11 -g -O0
SRC_ROOT = ../../firmware/src
INC = -Ihost_stubs -I$(SRC_ROOT) -I$(SRC_ROOT)/platform -I$(SRC_ROOT)/serial
BUILD = build

ALL_BIN = $(BUILD)/test_resources $(BUILD)/test_uart_port $(BUILD)/test_board_init

all: $(ALL_BIN)

$(BUILD):
	mkdir -p $(BUILD)

# ---- test_resources：资源表 + 创建失败注入 ----
$(BUILD)/resources.o: $(SRC_ROOT)/platform/route_car_resources.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -DROUTE_CAR_TEST_HOOKS -c $< -o $@

$(BUILD)/cmsis_fake.o: host_stubs/cmsis_os2_fake.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(BUILD)/test_resources: test_resources.c $(BUILD)/resources.o $(BUILD)/cmsis_fake.o
	$(CC) $(CFLAGS) $(INC) -DROUTE_CAR_TEST_HOOKS \
	  test_resources.c $(BUILD)/resources.o $(BUILD)/cmsis_fake.o -o $@

# ---- test_uart_port：USART1 环形缓冲/TX ----
$(BUILD)/uart1_port.o: $(SRC_ROOT)/serial/uart1_port.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -DUART1_PORT_HOST_TEST -include at32_fake.h -c $< -o $@

$(BUILD)/at32_fake.o: host_stubs/at32_fake.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -c $< -o $@

$(BUILD)/test_uart_port: test_uart_port.c $(BUILD)/uart1_port.o $(BUILD)/at32_fake.o
	$(CC) $(CFLAGS) $(INC) \
	  test_uart_port.c $(BUILD)/uart1_port.o $(BUILD)/at32_fake.o -o $@

# ---- test_board_init：初始化顺序/停车/LED ----
$(BUILD)/board_init.o: $(SRC_ROOT)/platform/board_init.c | $(BUILD)
	$(CC) $(CFLAGS) $(INC) -DROUTE_CAR_HOST_TEST -include at32_fake.h -c $< -o $@

$(BUILD)/test_board_init: test_board_init.c $(BUILD)/board_init.o \
		$(BUILD)/cmsis_fake.o $(BUILD)/at32_fake.o
	$(CC) $(CFLAGS) $(INC) \
	  test_board_init.c $(BUILD)/board_init.o \
	  $(BUILD)/cmsis_fake.o $(BUILD)/at32_fake.o -o $@

test: $(ALL_BIN)
	@set -e; for t in $(ALL_BIN); do echo "===== $$t ====="; ./$$t; done; echo "ALL FOUNDATION TESTS DONE"

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
