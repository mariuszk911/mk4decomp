/* WP1.6 host test: the no-device joystick publish. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "portable/mem_model.h"

unsigned char *g_mk4Arena;
unsigned int g_mk4ArenaSize;

void MK4_NativeJoystickPublish(void);
unsigned int Input_PollJoystick(int which);

int main(void)
{
    unsigned i;

    g_mk4Arena = (unsigned char *)calloc(1, 0x400000u);
    assert(g_mk4Arena != 0);
    g_mk4ArenaSize = 0x400000u;

    memset(MK4_VA(unsigned char, 0x007b0188u), 0xaa, 16);
    *MK4_VA(unsigned int, 0x00543b68u) = 0u;
    *MK4_VA(unsigned int, 0x00543b6cu) = 0u;

    MK4_NativeJoystickPublish();

    for (i = 0; i < 16u; i++)
        assert(((unsigned char *)MK4_VA(unsigned char, 0x007b0188u))[i] == 0u);
    assert(*MK4_VA(unsigned int, 0x00543b68u) == 0xffffffffu);
    assert(*MK4_VA(unsigned int, 0x00543b6cu) == 0xffffffffu);

    assert(Input_PollJoystick(0) == 0u);
    assert(Input_PollJoystick(1) == 0u);
    assert(Input_PollJoystick(-1) == 0u);
    return 0;
}
