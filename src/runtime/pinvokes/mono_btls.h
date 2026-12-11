#pragma once
#include "metadata/rt_metadata.h"

namespace leanclr::mono
{
void register_btls_imports();
bool btls_is_available();
metadata::RtNativeMethodPointer get_btls_callback(const metadata::RtMethodInfo* method);
} // namespace leanclr::mono
