#include "hw_map.h"

int hw_fan_duty_percent(int on, int speed)
{
    if (!on)
        return 0;
    if (speed <= 1)
        return 40;
    if (speed == 2)
        return 70;
    return 100;
}

void hw_ac_color(int on, AcMode mode, int rgb[3])
{
    rgb[0] = rgb[1] = rgb[2] = 0;
    if (!on)
        return;
    switch (mode) {
    case AC_COOL: rgb[2] = 1; break;   /* xanh lam */
    case AC_HEAT: rgb[0] = 1; break;   /* đỏ */
    case AC_DRY:  rgb[1] = 1; break;   /* xanh lục */
    default:      break;
    }
}
