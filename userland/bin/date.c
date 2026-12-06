#include <stdio.h>
#include <time.h>
int main(void) {
    long t = time(0), days = t / 86400, rem = t % 86400;
    long z = days + 719468, era = z / 146097, doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, y = yoe + era * 400;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    long d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    static const char *wd[] = { "Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed" };
    static const char *mn[] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };
    printf("%s %s %2ld %02ld:%02ld:%02ld UTC %ld\n", wd[days % 7], mn[m - 1], d, rem / 3600, rem / 60 % 60, rem % 60, y);
    return 0;
}
