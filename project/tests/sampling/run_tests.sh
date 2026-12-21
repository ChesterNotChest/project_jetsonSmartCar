#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g -fno-pie -no-pie
  -Istubs
  -I../../firmware/src
  -I../../firmware/src/platform
  -I../../firmware/src/serial
  -I../../firmware/src/sampling)
STUBS=(stubs/sampling_stubs.c)

mkdir -p build

echo "[run] python reference"
python3 sampling_reference.py
echo "[run] resource table validation"
python3 ../../firmware/scripts/route_car_resources.py

echo "[build] test_sensor_adc (with ROUTE_CAR_TEST_HOOKS)"
"$CC" "${CFLAGS[@]}" -DROUTE_CAR_TEST_HOOKS \
  test_sensor_adc.c \
  ../../firmware/src/sampling/sensor_adc.c \
  ../../firmware/src/sampling/sensor_pm25.c \
  "${STUBS[@]}" -o build/test_sensor_adc

echo "[build] test_sensor_mq2"
"$CC" "${CFLAGS[@]}" \
  test_sensor_mq2.c \
  ../../firmware/src/sampling/sensor_mq2.c \
  ../../firmware/src/sampling/sensor_adc.c \
  ../../firmware/src/sampling/sensor_pm25.c \
  "${STUBS[@]}" -o build/test_sensor_mq2

echo "[build] test_sensor_pm25"
"$CC" "${CFLAGS[@]}" \
  test_sensor_pm25.c \
  ../../firmware/src/sampling/sensor_pm25.c \
  ../../firmware/src/sampling/sensor_adc.c \
  "${STUBS[@]}" -o build/test_sensor_pm25

echo "[build] test_sampling_service"
"$CC" "${CFLAGS[@]}" \
  test_sampling_service.c \
  ../../firmware/src/sampling/sampling_service.c \
  "${STUBS[@]}" -o build/test_sampling_service

echo "[build] test_result_samples"
"$CC" "${CFLAGS[@]}" -DROUTE_CAR_HOST_TEST \
  test_result_samples.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/result_store.c \
  -o build/test_result_samples

echo "[run] test_sensor_adc"
./build/test_sensor_adc
echo "[run] test_sensor_mq2"
./build/test_sensor_mq2
echo "[run] test_sensor_pm25"
./build/test_sensor_pm25
echo "[run] test_sampling_service"
./build/test_sampling_service
echo "[run] test_result_samples"
./build/test_result_samples

echo "ALL SAMPLING HOST TESTS PASSED"
