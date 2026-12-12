#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && !defined(LEANCLR_PLATFORM_WIN)
#include "globalization.h"
#include "native_call.h"
#include "vm/pinvoke.h"

namespace leanclr::pinvokes
{
using U = uint16_t;
using CU = const uint16_t;

// Native entry points in the .NET 10 globalization support library. The managed
// CoreLib owns marshaling and releases sort handles through CloseSortHandle.
extern "C"
{
    int GlobalizationNative_LoadICU();
    int GlobalizationNative_GetICUVersion();
    int GlobalizationNative_GetLocaleName(CU*, U*, int);
    int GlobalizationNative_GetLocaleInfoInt(CU*, uint32_t, int*);
    int GlobalizationNative_GetLocaleInfoString(CU*, uint32_t, U*, int, CU*);
    int GlobalizationNative_GetLocaleInfoGroupingSizes(CU*, uint32_t, int*, int*);
    int GlobalizationNative_IsPredefinedLocale(CU*);
    int GlobalizationNative_GetLocaleTimeFormat(CU*, int, U*, int);
    int GlobalizationNative_GetLocales(U*, int);
    int GlobalizationNative_GetSortHandle(const char*, void**);
    void GlobalizationNative_CloseSortHandle(void*);
    int GlobalizationNative_CompareString(void*, CU*, int, CU*, int, int);
    int GlobalizationNative_IndexOf(void*, CU*, int, CU*, int, int, int*);
    int GlobalizationNative_LastIndexOf(void*, CU*, int, CU*, int, int, int*);
    int GlobalizationNative_StartsWith(void*, CU*, int, CU*, int, int, int*);
    int GlobalizationNative_EndsWith(void*, CU*, int, CU*, int, int, int*);
    int GlobalizationNative_GetSortKey(void*, CU*, int, uint8_t*, int, int);
    int GlobalizationNative_GetSortVersion(void*);
    void GlobalizationNative_ChangeCase(CU*, int, U*, int, int);
    void GlobalizationNative_ChangeCaseInvariant(CU*, int, U*, int, int);
    void GlobalizationNative_ChangeCaseTurkish(CU*, int, U*, int, int);
    void GlobalizationNative_InitOrdinalCasingPage(int, U*);
    int GlobalizationNative_IsNormalized(int, CU*, int);
    int GlobalizationNative_NormalizeString(int, CU*, int, U*, int);
    int GlobalizationNative_ToAscii(uint32_t, CU*, int, U*, int);
    int GlobalizationNative_ToUnicode(uint32_t, CU*, int, U*, int);
    int GlobalizationNative_WindowsIdToIanaId(CU*, const char*, U*, int);
    int GlobalizationNative_IanaIdToWindowsId(CU*, U*, int);
}

void register_globalization()
{
    vm::PInvokes::register_pinvoke("Interop/Globalization::LoadICU", nullptr, NativeCall<GlobalizationNative_LoadICU>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::GetICUVersion", nullptr, NativeCall<GlobalizationNative_GetICUVersion>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocaleName>g____PInvoke|29_0", nullptr, NativeCall<GlobalizationNative_GetLocaleName>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocaleInfoInt>g____PInvoke|34_0", nullptr,
                                   NativeCall<GlobalizationNative_GetLocaleInfoInt>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocaleInfoString>g____PInvoke|30_0", nullptr,
                                   NativeCall<GlobalizationNative_GetLocaleInfoString>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocaleInfoGroupingSizes>g____PInvoke|35_0", nullptr,
                                   NativeCall<GlobalizationNative_GetLocaleInfoGroupingSizes>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<IsPredefinedLocale>g____PInvoke|32_0", nullptr,
                                   NativeCall<GlobalizationNative_IsPredefinedLocale>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocaleTimeFormat>g____PInvoke|33_0", nullptr,
                                   NativeCall<GlobalizationNative_GetLocaleTimeFormat>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetLocales>g____PInvoke|36_0", nullptr, NativeCall<GlobalizationNative_GetLocales>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<GetSortHandle>g____PInvoke|10_0", nullptr, NativeCall<GlobalizationNative_GetSortHandle>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::CloseSortHandle", nullptr, NativeCall<GlobalizationNative_CloseSortHandle>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::CompareString", nullptr, NativeCall<GlobalizationNative_CompareString>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::IndexOf", nullptr, NativeCall<GlobalizationNative_IndexOf>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::LastIndexOf", nullptr, NativeCall<GlobalizationNative_LastIndexOf>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<StartsWith>g____PInvoke|15_0", nullptr, NativeCall<GlobalizationNative_StartsWith>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<EndsWith>g____PInvoke|16_0", nullptr, NativeCall<GlobalizationNative_EndsWith>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::GetSortKey", nullptr, NativeCall<GlobalizationNative_GetSortKey>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::GetSortVersion", nullptr, NativeCall<GlobalizationNative_GetSortVersion>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<ChangeCase>g____PInvoke|6_0", nullptr, NativeCall<GlobalizationNative_ChangeCase>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<ChangeCaseInvariant>g____PInvoke|7_0", nullptr,
                                   NativeCall<GlobalizationNative_ChangeCaseInvariant>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<ChangeCaseTurkish>g____PInvoke|8_0", nullptr,
                                   NativeCall<GlobalizationNative_ChangeCaseTurkish>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::InitOrdinalCasingPage", nullptr, NativeCall<GlobalizationNative_InitOrdinalCasingPage>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::IsNormalized", nullptr, NativeCall<GlobalizationNative_IsNormalized>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::NormalizeString", nullptr, NativeCall<GlobalizationNative_NormalizeString>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::ToAscii", nullptr, NativeCall<GlobalizationNative_ToAscii>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::ToUnicode", nullptr, NativeCall<GlobalizationNative_ToUnicode>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<WindowsIdToIanaId>g____PInvoke|42_0", nullptr,
                                   NativeCall<GlobalizationNative_WindowsIdToIanaId>::run);
    vm::PInvokes::register_pinvoke("Interop/Globalization::<IanaIdToWindowsId>g____PInvoke|43_0", nullptr,
                                   NativeCall<GlobalizationNative_IanaIdToWindowsId>::run);
}
} // namespace leanclr::pinvokes
#endif
