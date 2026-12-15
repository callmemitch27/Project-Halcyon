#include "color_temp_hotkey.h"

int ColorTempHotkey_Update(ColorTempHotkey_t *State, uint16_t Raw)
{
    enum { Up = 0x010, Right = 0x020, Left = 0x040, Down = 0x080, MenuHeld = 0x100, MenuClosed = 0x200 };
    const uint16_t Pressed = Raw & ~State->Last;
    State->Last = Raw;
    if ((Raw & (MenuHeld | MenuClosed)) != (MenuHeld | MenuClosed)) return 0;
    /* Menu + Left/Right is brightness: Up or Down rolled into from Left or
     * Right is not a colour temperature step. */
    if (Raw & (Left | Right)) return 0;
    if ((Pressed & Up) && !(Raw & Down)) return 1;
    if ((Pressed & Down) && !(Raw & Up)) return -1;
    return 0;
}
