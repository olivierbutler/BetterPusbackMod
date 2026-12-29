#ifndef BP_PLUGIN_EXCLUSION_H
#define BP_PLUGIN_EXCLUSION_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>

/* Match the SDK signature, not the versioned display name or install path. */
static inline bool
bp_plugin_exclusion_protected(const char *signature)
{
    const char *xpilot = "org.vatsim.xpilot";
    if (signature == NULL)
        return false;
    for (; *xpilot != '\0'; ++xpilot, ++signature) {
        if (tolower((unsigned char)*signature) != *xpilot)
            return false;
    }
    return *signature == '\0';
}

#endif
