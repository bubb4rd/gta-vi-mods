#ifndef MONEY_UNCAP_VISE_MENU_EXT_H
#define MONEY_UNCAP_VISE_MENU_EXT_H

/*
 * Minimal C11 declaration of vise-menu.asi's exported `vise_menu_get_ext_v1()`
 * table (ABI 1.0..1.2, MIT-licensed VISE SDK extension contract).
 * Loaded dynamically via GetModuleHandleW(L"vise-menu.asi") so money_uncap.asi
 * has zero hard dependency on vise-menu.
 */

#include <vise.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISE_MENU_EXT_ABI_MAJOR 1u

typedef uint64_t vise_menu_ext_handle_t;

typedef void (VISE_CALL *vise_menu_action_fn)(void* user);
typedef void (VISE_CALL *vise_menu_toggle_fn)(void* user, int32_t enabled);
typedef void (VISE_CALL *vise_menu_int_fn)(void* user, int32_t value);
typedef void (VISE_CALL *vise_menu_float_fn)(void* user, float value);

typedef struct vise_menu_ext_v1 {
    uint32_t size;
    uint16_t abi_major;
    uint16_t abi_minor;

    vise_status_t (VISE_CALL *register_submenu)(
        const char* page_id,
        const char* title,
        const char* description,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_submenu)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *register_action)(
        const char* page_id,
        const char* label,
        const char* description,
        vise_menu_action_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_toggle)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        vise_menu_toggle_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *unregister_item)(
        vise_menu_ext_handle_t handle);

    vise_status_t (VISE_CALL *set_toggle_state)(
        vise_menu_ext_handle_t handle,
        int32_t enabled);

    /* ABI 1.1 */
    int32_t (VISE_CALL *is_menu_open)(void);

    /* ABI 1.2 */
    vise_status_t (VISE_CALL *register_int)(
        const char* page_id,
        const char* label,
        const char* description,
        int32_t initial_value,
        int32_t min_value,
        int32_t max_value,
        int32_t step,
        vise_menu_int_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_float)(
        const char* page_id,
        const char* label,
        const char* description,
        float initial_value,
        float min_value,
        float max_value,
        float step,
        vise_menu_float_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_list)(
        const char* page_id,
        const char* label,
        const char* description,
        const char* const* options,
        uint32_t option_count,
        int32_t initial_index,
        vise_menu_int_fn fn,
        void* user,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *register_header)(
        const char* page_id,
        const char* label,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *set_int)(vise_menu_ext_handle_t handle, int32_t value);
    vise_status_t (VISE_CALL *set_float)(vise_menu_ext_handle_t handle, float value);
    vise_status_t (VISE_CALL *set_list_index)(vise_menu_ext_handle_t handle, int32_t index);

    vise_status_t (VISE_CALL *register_info)(
        const char* page_id,
        const char* label,
        const char* text,
        vise_menu_ext_handle_t* out_handle);

    vise_status_t (VISE_CALL *set_info_text)(vise_menu_ext_handle_t handle, const char* text);
    vise_status_t (VISE_CALL *set_label)(vise_menu_ext_handle_t handle, const char* label);
    vise_status_t (VISE_CALL *set_description)(vise_menu_ext_handle_t handle, const char* description);
    vise_status_t (VISE_CALL *set_visible)(vise_menu_ext_handle_t handle, int32_t visible);
} vise_menu_ext_v1;

typedef const vise_menu_ext_v1* (VISE_CALL *vise_menu_get_ext_v1_fn)(void);

#ifdef __cplusplus
}
#endif

#endif /* MONEY_UNCAP_VISE_MENU_EXT_H */
