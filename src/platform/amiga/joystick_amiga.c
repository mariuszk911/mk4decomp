/**
 * Amiga joystick adapter (WP1.6) - no-device baseline.
 *
 * The SDL backend opens game controllers; the Amiga target has no gamepad
 * backend yet (gameport.device/lowlevel.library support is a later item).
 * Publishing zero device counts and -1 selections keeps the JOYSTICK
 * options screen honest: it shows no devices and refuses to bind a button,
 * instead of offering a phantom pad whose poll always returns zero.
 */
#include <string.h>

#include "types.h"
#include "portable/mem_model.h"

void MK4_NativeJoystickPublish(void)
{
    unsigned char *counts = (unsigned char *)MK4_VA(unsigned char, 0x007b0188u);
    unsigned int *sel = (unsigned int *)MK4_VA(unsigned int, 0x00543b68u);

    memset(counts, 0, 16);
    sel[0] = 0xffffffffu;
    sel[1] = 0xffffffffu;
}

unsigned int Input_PollJoystick(int which)
{
    (void)which;
    return 0;
}
