#ifdef NON_MATCHING
/**
 * ClampNegPair (0x49a170) - portable build only; the matching build keeps
 * the original bytes in the band files.
 */
#include "portable/mem_model.h"

extern void ThreeChanPackClamp(int arg);
extern void CopyThreeFields(int group);
extern void Wrapper_ScaledChainPushCall_004ef878(void);

/* Floor bounce for the current group (0x54205c). Its height +0x58 is
 * checked against the floor band [-3.0, 0): below -3.0 it is put back on
 * -3.0, at or above 0 on 0, inside the band nothing happens. A bounce
 * flashes the group (colour 0x117d11), copies its fields, reverses the
 * two velocity components +0x70 and +0x68 and runs the bounce chain. */
void ClampNegPair(void)
{
    unsigned int group = *MK4_VA(unsigned int, 0x54205cu);
    int y = (int)MK4_NODE_AT(unsigned int, group, 0x58);
    int floor;

    *MK4_VA(unsigned int, 0x54206cu) = (unsigned int)y;
    *MK4_VA(unsigned int, 0x542070u) = 0xfffd0000u;      /* -3.0 */
    if (y >= (int)0xfffd0000) {
        *MK4_VA(unsigned int, 0x542070u) = 0;
        if (y < 0)
            return;
    }
    floor = (int)*MK4_VA(unsigned int, 0x542070u);

    ThreeChanPackClamp(0x117d11);
    CopyThreeFields((int)*MK4_VA(unsigned int, 0x54205cu));
    MK4_NODE_AT(unsigned int, group, 0x58) = (unsigned int)floor;
    MK4_NODE_AT(unsigned int, group, 0x70) = -MK4_NODE_AT(unsigned int, group, 0x70);
    MK4_NODE_AT(unsigned int, group, 0x68) = -MK4_NODE_AT(unsigned int, group, 0x68);
    *MK4_VA(unsigned int, 0x54206cu) = MK4_NODE_AT(unsigned int, group, 0x68);
    Wrapper_ScaledChainPushCall_004ef878();
}
#endif /* NON_MATCHING */
