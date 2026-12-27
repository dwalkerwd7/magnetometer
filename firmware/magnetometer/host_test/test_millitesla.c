/* Tests the millitesla conversion on a PC. From this folder:
 *   cc -Wall -Wextra -Werror -I../main test_millitesla.c ../main/millitesla.c -lm -o /tmp/test_mt && /tmp/test_mt */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "millitesla.h"

static bool shows(float value, const char *unit, const char *expected)
{
    char text[17];
    mt_format(text, sizeof(text), value, unit);
    return strcmp(text, expected) == 0;
}

int main(void)
{
    float field, scale;
    assert(mt_parse("50", &field) && field == 50.0f);
    assert(mt_parse("-12.5", &field) && field == -12.5f);
    const char *bad[] = {"", "0", "0.0", "abc", "50mT", "nan", "inf", "1e9", "-"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        assert(!mt_parse(bad[i], &field));
    }

    assert(mt_calibrate(100.0f, 50.0f, &scale) && scale == 2.0f);
    assert(mt_calibrate(-100.0f, 50.0f, &scale) && scale == -2.0f); /* sensor facing the other way */
    scale = 7.0f;
    assert(!mt_calibrate(1.0f, 50.0f, &scale) && scale == 7.0f); /* no magnet: scale untouched */
    assert(!mt_calibrate(NAN, 50.0f, &scale));

    assert(mt_scale_ok(-2.0f) && !mt_scale_ok(0.0f) && !mt_scale_ok(NAN) && !mt_scale_ok(INFINITY));

    assert(shows(12.3456f, "mT", "+12.346 mT"));
    assert(shows(-0.25f, "mT", "-0.250 mT"));
    assert(shows(-0.0004f, "mT", "+0.000 mT"));
    assert(shows(-0.0006f, "mT", "-0.001 mT"));
    assert(shows(-2500.0f, "mV", "-2500.000 mV"));

    puts("millitesla tests passed");
    return 0;
}
