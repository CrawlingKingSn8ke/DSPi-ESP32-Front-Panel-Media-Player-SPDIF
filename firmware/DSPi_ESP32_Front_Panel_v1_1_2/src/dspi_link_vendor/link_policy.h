/*
 * link_policy.h - which role may send which command (Link spec 6.3 and 9.3).
 *
 * The classes come from the shared policy/commands.json, turned into C by
 * tools/gen_policy.py. A command the table does not list is config, so a
 * new firmware command is admin-only until classified (Link spec 10.7).
 *
 * Portable: no ESP-IDF headers. Every function only reads constant data, so
 * any task may call them; on the bridge it is the hub task.
 */

#ifndef LINK_POLICY_H
#define LINK_POLICY_H

#include <stdbool.h>
#include <stdint.h>

/* A command's class. CONFIG is zero so that a row missing from the
 * generated table is the strictest class. */
typedef enum {
    LINK_CLASS_CONFIG = 0,
    LINK_CLASS_CONTROL = 1,
    LINK_CLASS_READ = 2,
} link_class_t;

/* A session's role (Link spec 6.3). */
typedef enum {
    LINK_ROLE_VIEWER,
    LINK_ROLE_CONTROL,
    LINK_ROLE_ADMIN,
} link_role_t;

/* Classify the complete command ID. Page zero uses the legacy table. */
link_class_t link_policy_class(uint16_t id, bool is_get);

static inline uint16_t link_policy_command_id(uint8_t request, uint16_t index)
{
    return (uint16_t)((index & 0xff00u) | request);
}

/* Shape only; this grants neither authorization nor device attachment. */
static inline bool link_uart_bulk_set(uint16_t id)
{
    return id == 0x00a1u || id == 0x0240u;
}

static inline bool link_uart_shape_allows(uint16_t id,bool get,uint16_t address,uint16_t length)
{
    if (id == 0x0240u)
        return address == 0 && (get ? length <= 5920u : length == 5920u);
    if (id < 0x100u) {
        if (get && id == 0x00a0u) return length <= 8192u;
        if (!get && id == 0x00a1u) return length <= 8192u;
        return length <= (get ? 132u : 64u);
    }
    return length <= (get ? 256u : 64u);
}

/* True when `role` may send a command of `class_`: a viewer reads, control
 * also controls, and admin may do anything. */
bool link_policy_role_allows(link_role_t role, link_class_t class_);

/* The role's name on the wire: "viewer", "control" or "admin", or
 * "unknown" for a value outside link_role_t. */
const char *link_policy_role_name(link_role_t role);

#endif /* LINK_POLICY_H */
