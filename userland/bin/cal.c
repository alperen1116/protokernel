/* cal [MONTH YEAR] : calendar of a month (today by default, UTC) */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>
static int leap(int y) { return (y % 4 == 0 && y % 100) || y % 400 == 0; }
static int mdays(int y, int m) { static const int d[] = { 31,28,31,30,31,30,31,31,30,31,30,31 }; return m == 2 && leap(y) ? 29 : d[m - 1]; }
static int dow(int y, int m, int d) { static const int t[] = { 0,3,2,5,0,3,5,1,4,6,2,4 }; if (m < 3) y--; return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7; }
int main(int argc, char **argv) {
    long days = (long)time(0) / 86400; int y = 1970, m = 1, today = 0;
    long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097, doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    today = (int)(doy - (153 * mp + 2) / 5 + 1); m = (int)(mp < 10 ? mp + 3 : mp - 9); y = (int)(yoe + era * 400 + (m <= 2));
    int cy = y, cm = m, td = today;
    if (argc >= 3) { cm = atoi(argv[1]); cy = atoi(argv[2]); td = 0; if (cm < 1 || cm > 12 || cy < 1) { fprintf(stderr, "usage: cal [MONTH YEAR]\n"); return 1; } }
    static const char *mn[] = { "January","February","March","April","May","June","July","August","September","October","November","December" };
    char title[40]; snprintf(title, sizeof title, "%s %d", mn[cm - 1], cy);
    printf("%*s\n", (20 + (int)strlen(title)) / 2, title);
    puts("Su Mo Tu We Th Fr Sa");
    int start = dow(cy, cm, 1);
    for (int k = 0; k < start; k++) printf("   ");
    for (int d = 1; d <= mdays(cy, cm); d++) {
        if (d == td && cy == y && cm == m) printf("\033[7m%2d\033[0m ", d); else printf("%2d ", d);
        if ((start + d) % 7 == 0) putchar('\n');
    }
    if ((start + mdays(cy, cm)) % 7) putchar('\n');
    return 0;
}
