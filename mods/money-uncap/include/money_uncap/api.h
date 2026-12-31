#ifndef MONEY_UNCAP_API_H
#define MONEY_UNCAP_API_H

#include <vise.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MONEY_UNCAP_API_MAJOR 1u
#define MONEY_UNCAP_API_MINOR 0u

typedef enum money_uncap_mode {
    MONEY_UNCAP_MODE_STANDBY    = 0, /* No active hook or native VISE cap API */
    MONEY_UNCAP_MODE_NATIVE_API = 1, /* Delegating to native VISE economy cap API */
    MONEY_UNCAP_MODE_HOOK       = 2  /* Active VISE ABI 1.6 detour hook */
} money_uncap_mode_t;

/*
 * Size-tagged C11 interop table exported by money_uncap.asi via
 * `money_uncap_get_api_v1()`. Allows third-party trainers and mods to inspect
 * or toggle the money cap state without linking against Money Uncap.
 */
typedef struct money_uncap_api_v1 {
    uint32_t size;      /* sizeof(money_uncap_api_v1) */
    uint16_t abi_major; /* MONEY_UNCAP_API_MAJOR */
    uint16_t abi_minor; /* MONEY_UNCAP_API_MINOR */

    /* Returns 1 when "Remove Money Cap" is enabled, 0 otherwise. */
    int32_t (VISE_CALL *is_uncapped)(void);

    /* Enables (1) or disables (0) "Remove Money Cap", persists config, and emits event. */
    vise_status_t (VISE_CALL *set_uncapped)(int32_t enabled);

    /* Returns the configured safe ceiling (clamped <= $2,000,000,000). */
    int64_t (VISE_CALL *get_ceiling)(void);

    /* Returns 1 when a hook or native VISE backend is actively enforcing the override. */
    int32_t (VISE_CALL *is_backend_active)(void);

    /* Returns a money_uncap_mode_t value describing the active backend. */
    int32_t (VISE_CALL *get_mode)(void);
} money_uncap_api_v1;

typedef const money_uncap_api_v1* (VISE_CALL *money_uncap_get_api_v1_fn)(void);

#ifdef __cplusplus
}
#endif

#endif /* MONEY_UNCAP_API_H */
