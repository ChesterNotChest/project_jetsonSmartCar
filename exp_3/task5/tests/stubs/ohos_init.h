#ifndef TEST_OHOS_INIT_H
#define TEST_OHOS_INIT_H

#define APP_FEATURE_INIT(func) \
    __attribute__((unused)) static void (*const test_app_feature_init_##func)(void) = (func)

#endif
