#include "platform/route_car_debug.h"

#ifndef EXPECT_DEBUG
#define EXPECT_DEBUG 0
#endif

#if ROUTE_CAR_DEBUG != EXPECT_DEBUG
#error "ROUTE_CAR_DEBUG switch mapping mismatch"
#endif

int main(void)
{
    return (ROUTE_CAR_DEBUG == EXPECT_DEBUG) ? 0 : 1;
}
