/*
 * OrbisMesa::zlib - the one archive in this package that links on its own, so the one that gets a real
 * STATIC IMPORTED target rather than an alias of the group.
 *
 * ⚠ THE PROTOTYPES ARE DECLARED HERE, NOT INCLUDED, AND THAT IS THE TEST. The package installs no
 * zlib.h: Mesa's zlib is a meson wrap pulled in because -Dshader-cache=enabled needs compression, and
 * it is not a zlib portlib - which is also why the archive is installed as libmesa_zlib.a rather than
 * libz.a, so that a stranger's find_package(ZLIB) cannot find the library, miss the header and report
 * "missing: ZLIB_INCLUDE_DIR" about a half-package we invented. sonic3air's _ps4 build globs this same
 * archive out of Mesa's build tree today (CMakeLists.txt:73) with no header either; this target is
 * what that glob becomes. When a real zlib portlib exists it will own the name and the header.
 */

#include <stddef.h>   /* NULL; no zlib.h to get it from - see above */

extern unsigned long crc32(unsigned long crc, const unsigned char *buf, unsigned int len);
extern const char *zlibVersion(void);

int main(int argc, char *argv[])
{
    static const unsigned char data[4] = { 'o', 'r', 'b', 'i' };

    (void)argc;
    (void)argv;

    if (zlibVersion() == NULL)
        return 1;
    return crc32(0UL, data, 4U) == 0UL ? 1 : 0;
}
