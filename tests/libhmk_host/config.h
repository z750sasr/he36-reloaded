/* Minimal libhmk configuration used only by the host wear-leveling test. */
#ifndef HE36_LIBHMK_HOST_TEST_CONFIG_H
#define HE36_LIBHMK_HOST_TEST_CONFIG_H

#define NUM_PROFILES 1
#define NUM_LAYERS 1
#define NUM_KEYS 1
#define NUM_ADVANCED_KEYS 1
#define NUM_DYNAMIC_KEYSTROKE_MAX_BINDINGS 4
#define NUM_MACRO_NODES 1

#define WL_VIRTUAL_SIZE 8192u
#define WL_WRITE_LOG_SIZE 8192u

#endif /* HE36_LIBHMK_HOST_TEST_CONFIG_H */
