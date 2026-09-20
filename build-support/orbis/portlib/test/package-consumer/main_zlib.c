/*
 * The zlib portlib, from a project that has never heard of Mesa.
 *
 * ⚠ IT INCLUDES <zlib.h>, AND UNTIL 2026-09-20 IT COULD NOT. This file used to declare crc32 and
 * zlibVersion by hand, with a comment explaining that the package deliberately installed no header
 * and that the archive was therefore named libmesa_zlib.a - so that a stranger's find_package(ZLIB)
 * could not find the library, miss zlib.h and report "missing: ZLIB_INCLUDE_DIR" about a
 * half-package we had invented. The portlib now installs include/zlib.h, include/zconf.h and a
 * ZLIBConfig.cmake, the archive has the libz.a name back, and this file is the proof: an include of
 * the ordinary header and calls to the functions a real consumer makes.
 *
 * ⚠ compress2 AND deflateEnd ARE NOT DECORATION. They live in compress.c and deflate.c, two
 * different members of the archive, so an executable can only define both if the whole archive is
 * on the link line rather than one lucky member of it. deflateInit is a MACRO over deflateInit_ in
 * zlib.h, which is also how this checks that the header in the prefix is zlib's own and not a stub
 * written to make a package look complete.
 */

#include <zlib.h>
#include <string.h>

int main(int argc, char *argv[])
{
    static const unsigned char in[16] = "orbisorbisorbis";
    unsigned char out[64];
    uLongf out_len = (uLongf)sizeof out;
    z_stream s;

    (void)argc;
    (void)argv;

    if (compress2(out, &out_len, in, (uLong)sizeof in, Z_BEST_COMPRESSION) != Z_OK)
        return 1;

    memset(&s, 0, sizeof s);
    if (deflateInit(&s, Z_BEST_COMPRESSION) != Z_OK)
        return 1;
    if (deflateEnd(&s) != Z_OK)
        return 1;

    /* The version the header declares has to be the one the archive was built from. A prefix
     * carrying zlib.h from one wrap and libz.a from another fails here rather than on hardware. */
    if (strcmp(zlibVersion(), ZLIB_VERSION) != 0)
        return 1;

    return out_len == 0 ? 1 : 0;
}
