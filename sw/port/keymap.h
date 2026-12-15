/* keymap.h - board input name -> DOOM key (shared by L1 key scripts and the firmware).
 *
 * Board plan: KEY0 = fire, KEY1 = use/open, SW0..SW9 = menu and misc keys.
 * Switches are levels: switch on -> key down, switch off -> key up.
 * Depends on doomkeys.h only (third_party/doomgeneric).
 */
#ifndef DE10_KEYMAP_H
#define DE10_KEYMAP_H

#include <string.h>
#include "doomkeys.h"

typedef struct {
    const char   *name;   /* case-insensitive name used in key scripts */
    unsigned char key;    /* DOOM key code */
} de10_keyname_t;

static const de10_keyname_t de10_keymap[] = {
    /* board inputs */
    { "KEY0", KEY_FIRE },        /* fire */
    { "KEY1", KEY_USE },         /* use / open door */
    { "SW0",  KEY_ENTER },       /* menu: confirm */
    { "SW1",  KEY_ESCAPE },      /* menu: open / back */
    { "SW2",  KEY_UPARROW },     /* menu up (also forward when tilt input is absent) */
    { "SW3",  KEY_DOWNARROW },   /* menu down */
    { "SW4",  KEY_LEFTARROW },   /* menu left / turn left */
    { "SW5",  KEY_RIGHTARROW },  /* menu right / turn right */
    { "SW6",  KEY_TAB },         /* automap */
    { "SW7",  '2' },             /* weapon: pistol */
    { "SW8",  '3' },             /* weapon: shotgun */
    { "SW9",  KEY_RSHIFT },      /* run */
    /* DOOM names, convenient in scripts */
    { "fire",   KEY_FIRE },
    { "use",    KEY_USE },
    { "enter",  KEY_ENTER },
    { "escape", KEY_ESCAPE },
    { "esc",    KEY_ESCAPE },
    { "up",     KEY_UPARROW },
    { "down",   KEY_DOWNARROW },
    { "left",   KEY_LEFTARROW },
    { "right",  KEY_RIGHTARROW },
    { "tab",    KEY_TAB },
    { "shift",  KEY_RSHIFT },
    { "strafel", KEY_STRAFE_L },
    { "strafer", KEY_STRAFE_R },
};

#define DE10_KEYMAP_COUNT ((int)(sizeof(de10_keymap) / sizeof(de10_keymap[0])))

static inline int de10_ascii_lower_eq(const char *a, const char *b)
{
    for (;; a++, b++) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + 32);
        if (ca != cb) return 0;
        if (ca == 0) return 1;
    }
}

/* Returns the DOOM key for a name, or 0 if unknown. A single printable character maps to itself. */
static inline unsigned char de10_key_from_name(const char *name)
{
    int i;
    for (i = 0; i < DE10_KEYMAP_COUNT; i++)
        if (de10_ascii_lower_eq(name, de10_keymap[i].name)) return de10_keymap[i].key;
    if (name[0] && !name[1]) {
        char c = name[0];
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        return (unsigned char)c;
    }
    return 0;
}

#endif /* DE10_KEYMAP_H */
