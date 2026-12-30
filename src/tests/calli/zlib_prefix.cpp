#include <cstdint>
#include <cstring>
#include "3rd/zlib/zlib.h"

// The executable provides plain zlib symbols. The prefixed ones must come from leanclr.
extern "C" const char* z_zlibVersion();
extern "C" unsigned long z_adler32(unsigned long, const unsigned char*, unsigned int);

int main()
{
    const unsigned char data[] = {0, 7, 255, 19};
    const auto checksum = adler32(1, data, sizeof(data));
    return std::strcmp(zlibVersion(), z_zlibVersion()) == 0 && checksum == z_adler32(1, data, sizeof(data)) ? 0 : 1;
}
