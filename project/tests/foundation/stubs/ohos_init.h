#ifndef OHOS_INIT_STUB_H
#define OHOS_INIT_STUB_H

typedef void (*InitCall)(void);

/* Registers the entry symbol in the translation unit without section magic on
 * the host; tests call RouteCarEntry directly. */
#define APP_FEATURE_INIT(func) \
    static const InitCall route_car_stub_entry_ref __attribute__((used, unused)) = (func)

#endif
