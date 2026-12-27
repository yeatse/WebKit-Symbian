/* What mbedTLS asks of its platform. ssl.dll provides tls_calloc, tls_free and
 * the mutexes. */
#include "common.h"
#include "mbedtls/platform_util.h"
#include <string.h>

/* Only for texts nothing here shows. */
int tls_snprintf(char *text, size_t size, const char *format, ...)
{
    (void) format;
    if (size)
        *text = 0;
    return 0;
}

struct tm *mbedtls_platform_gmtime_r(const mbedtls_time_t *time, struct tm *result)
{
    const long second = 86400, days = *time / second - (*time % second < 0), rest = *time - days * second;
    /* the civil calendar in eras of 400 years that begin in March */
    const long shifted = days + 719468, era = (shifted >= 0 ? shifted : shifted - 146096) / 146097, doe = shifted - era * 146097;
    const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    memset(result, 0, sizeof(*result));
    result->tm_mday = (int) (doy - (153 * mp + 2) / 5 + 1);
    result->tm_mon = (int) (mp < 10 ? mp + 2 : mp - 10);
    result->tm_year = (int) (yoe + era * 400 + (mp >= 10) - 1900);
    result->tm_hour = (int) (rest / 3600);
    result->tm_min = (int) (rest / 60 % 60);
    result->tm_sec = (int) (rest % 60);
    return result;
}
