#include <stdint.h>
#include <inttypes.h>

const char *int64_decimal_format = "%" PRId64;

_Static_assert(sizeof(int64_t) == 8, "Expected a 64-bit integer type");
