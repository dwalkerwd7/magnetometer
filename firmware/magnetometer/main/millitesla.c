#include "millitesla.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

bool mt_parse(const char *text, float *field_mt)
{
    char *end;
    float value = strtof(text, &end);
    if (end == text || *end != '\0' || !isfinite(value) || value == 0 || fabsf(value) > MT_MAX_FIELD) {
        return false;
    }
    *field_mt = value;
    return true;
}

bool mt_scale_ok(float mv_per_mt)
{
    return isfinite(mv_per_mt) && mv_per_mt != 0;
}

bool mt_calibrate(float signal_mv, float field_mt, float *mv_per_mt)
{
    if (!(fabsf(signal_mv) >= MT_MIN_SIGNAL_MV)) {
        return false;
    }
    float scale = signal_mv / field_mt;
    if (!mt_scale_ok(scale)) {
        return false;
    }
    *mv_per_mt = scale;
    return true;
}

void mt_format(char *out, size_t size, float value, const char *unit)
{
    if (fabsf(value) < 0.0005f) {
        value = 0; /* or it would flicker between +0.000 and -0.000 */
    }
    snprintf(out, size, "%+.3f %s", (double)value, unit);
}
