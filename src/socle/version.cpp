#include "version.h"

#include <ctype.h>

namespace socle {

static const char* sansV(const char* s) { return (s && (*s == 'v' || *s == 'V')) ? s + 1 : (s ? s : ""); }

int compareVersions(const char* a, const char* b) {
    a = sansV(a);
    b = sansV(b);
    for (int part = 0; part < 4; part++) {
        long x = 0, y = 0;
        while (isdigit((unsigned char)*a)) x = x * 10 + (*a++ - '0');
        while (isdigit((unsigned char)*b)) y = y * 10 + (*b++ - '0');
        if (x != y) return x < y ? -1 : 1;
        if (*a) a++;
        if (*b) b++;
    }
    return 0;
}

}  // namespace socle
