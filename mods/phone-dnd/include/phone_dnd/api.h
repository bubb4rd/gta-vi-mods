#ifndef PHONE_DND_API_H
#define PHONE_DND_API_H

#include <vise.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PHONE_DND_API_MAJOR 1u
#define PHONE_DND_API_MINOR 0u

typedef enum phone_dnd_category_flags {
    PHONE_DND_CAT_TEXTS            = 1u << 0u,
    PHONE_DND_CAT_CALLS            = 1u << 1u,
    PHONE_DND_CAT_SNAPMATIC_SOCIAL = 1u << 2u,
    PHONE_DND_CAT_WORLD_FEEDS      = 1u << 3u,
    PHONE_DND_CAT_PHONE_AUDIO      = 1u << 4u,
    PHONE_DND_CAT_PHONE_PROMPTS    = 1u << 5u
} phone_dnd_category_flags_t;

/*
 * Size-tagged C11 interop table exported by phone_dnd.asi via
 * `phone_dnd_get_api_v1()`. Lets trainers and other VISE mods query or toggle
 * Do Not Disturb without linking against Phone DND.
 */
typedef struct phone_dnd_api_v1 {
    uint32_t size;      /* sizeof(phone_dnd_api_v1) */
    uint16_t abi_major; /* PHONE_DND_API_MAJOR */
    uint16_t abi_minor; /* PHONE_DND_API_MINOR */

    /* Returns 1 when Do Not Disturb is active, 0 otherwise. */
    int32_t (VISE_CALL *is_enabled)(void);

    /* Enables (1) or disables (0) Do Not Disturb, persists config, updates UI, and emits event. */
    vise_status_t (VISE_CALL *set_enabled)(int32_t enabled);

    /* Returns bitmask of active PHONE_DND_CAT_* filters (0 if DND is disabled). */
    uint32_t (VISE_CALL *get_active_categories)(void);

    /* Returns count of installed 1.0.2.1 suppression hooks. */
    uint32_t (VISE_CALL *get_hook_count)(void);

    /* Returns total notifications/sounds/prompts suppressed this session. */
    uint64_t (VISE_CALL *get_suppressed_count)(void);
} phone_dnd_api_v1;

typedef const phone_dnd_api_v1* (VISE_CALL *phone_dnd_get_api_v1_fn)(void);

#ifdef __cplusplus
}
#endif

#endif /* PHONE_DND_API_H */
