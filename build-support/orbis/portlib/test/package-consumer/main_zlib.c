/*
 * Compresses a few bytes with functions from two members of the archive.
 *
 * SPDX-License-Identifier: MIT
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
