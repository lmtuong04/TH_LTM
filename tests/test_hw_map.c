#include "test.h"
#include "hw_map.h"

static void test_fan_duty(void)
{
    CHECK(hw_fan_duty_percent(0, 3) == 0);
    CHECK(hw_fan_duty_percent(0, 1) == 0);
    CHECK(hw_fan_duty_percent(1, 1) == 40);
    CHECK(hw_fan_duty_percent(1, 2) == 70);
    CHECK(hw_fan_duty_percent(1, 3) == 100);
    /* speed ngoài 1..3 quy về mức gần nhất */
    CHECK(hw_fan_duty_percent(1, 0) == 40);
    CHECK(hw_fan_duty_percent(1, 99) == 100);
}

static void test_ac_color(void)
{
    int rgb[3];

    hw_ac_color(0, AC_COOL, rgb);
    CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 0);

    hw_ac_color(1, AC_COOL, rgb);
    CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 1);   /* xanh lam */

    hw_ac_color(1, AC_HEAT, rgb);
    CHECK(rgb[0] == 1 && rgb[1] == 0 && rgb[2] == 0);   /* đỏ */

    hw_ac_color(1, AC_DRY, rgb);
    CHECK(rgb[0] == 0 && rgb[1] == 1 && rgb[2] == 0);   /* xanh lục */

    /* mode lạ -> default: tắt hết màu */
    hw_ac_color(1, (AcMode)99, rgb);
    CHECK(rgb[0] == 0 && rgb[1] == 0 && rgb[2] == 0);
}

int main(void)
{
    RUN(test_fan_duty);
    RUN(test_ac_color);
    return TEST_DONE();
}
