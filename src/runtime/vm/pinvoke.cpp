#include "host_invokers.h"
#include "pinvoke.h"
#include "bcl/adapter.h"

#include "method.h"
#include "class.h"
#include "metadata/module_def.h"
#include "utils/string_builder.h"
#include "utils/string_util.h"
#include "metadata/metadata_name.h"

namespace leanclr
{
namespace vm
{

// Static maps for internal call functions
static utils::HashMap<const char*, PInvokeRegistry, utils::CStrHasher, utils::CStrCompare>& get_g_internalcall_map()
{
    static utils::HashMap<const char*, PInvokeRegistry, utils::CStrHasher, utils::CStrCompare> value;
    return value;
}

// Register an internal call function by name
void PInvokes::register_pinvoke(const char* name, PInvokeFunction func, PInvokeInvoker invoker)
{
    assert(get_g_internalcall_map().find(name) == get_g_internalcall_map().end() && "PInvoke already registered");
    get_g_internalcall_map()[name] = PInvokeRegistry{func, invoker};
}

// Get internal call by name
const PInvokeRegistry* PInvokes::get_pinvoke(const char* name)
{
    auto it = get_g_internalcall_map().find(name);
    if (it != get_g_internalcall_map().end())
        return &it->second;
    return nullptr;
}

PInvokeFunction PInvokes::get_pinvoke_function(const char* dll_name_no_ext, const char* function_name)
{
    return nullptr;
}

// Get internal call by method info (builds full method name with params)
RtResult<const PInvokeRegistry*> PInvokes::get_pinvoke_by_method(const metadata::RtMethodInfo* method)
{
    // Try with full method name (including parameters)
    utils::Utf8StringBuilder sb;
    {
        // signature: [ModuleName]Namespace.Class.Method(params)
        sb.append_char('[');
        sb.append_cstr(method->parent->image->get_name_no_ext());
        sb.append_char(']');
        size_t length = sb.length();
        RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_with_params(sb, method, metadata::TypeNameFormat::InternalName));
        const char* signature_with_module = sb.get_const_chars();
        auto it = get_g_internalcall_map().find(signature_with_module);
        if (it != get_g_internalcall_map().end())
        {
            RET_ERR_ON_FAIL(HostInvokers::bind(method, it->first, it->second.invoker));
            RET_OK(&it->second);
        }

        // signature: Namespace.Class.Method(params)
        const char* signature_without_module = sb.get_const_chars() + length;
        it = get_g_internalcall_map().find(signature_without_module);
        if (it != get_g_internalcall_map().end())
        {
            RET_ERR_ON_FAIL(HostInvokers::bind(method, it->first, it->second.invoker));
            RET_OK(&it->second);
        }
    }

    // Try with method name without parameters
    {
        // signature: Namespace.Class.Method
        sb.clear();
        sb.append_char('[');
        sb.append_cstr(method->parent->image->get_name_no_ext());
        sb.append_char(']');
        size_t length = sb.length();
        RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::InternalName));

        const char* signature_with_module = sb.get_const_chars();
        auto it = get_g_internalcall_map().find(signature_with_module);
        if (it != get_g_internalcall_map().end())
        {
            RET_ERR_ON_FAIL(HostInvokers::bind(method, it->first, it->second.invoker));
            RET_OK(&it->second);
        }
        const char* signature_without_module = sb.get_const_chars() + length;
        it = get_g_internalcall_map().find(signature_without_module);
        if (it != get_g_internalcall_map().end())
        {
            RET_ERR_ON_FAIL(HostInvokers::bind(method, it->first, it->second.invoker));
            RET_OK(&it->second);
        }

        // Fallback for .NET [LibraryImport] generated local P/Invoke stubs:
        // e.g. "Interop/Kernel32::<GetTimeZoneInformation>g____PInvoke|258_0" -> "Interop/Kernel32::GetTimeZoneInformation"
        const char* marker = std::strstr(signature_without_module, "::<");
        if (marker != nullptr)
        {
            const char* name_start = marker + 3;
            const char* name_end = std::strstr(name_start, ">g____PInvoke|");
            if (name_end != nullptr && name_end > name_start)
            {
                utils::Utf8StringBuilder normalized;
                for (const char* p = signature_without_module; p < marker; ++p)
                    normalized.append_char(*p);
                normalized.append_cstr("::");
                for (const char* p = name_start; p < name_end; ++p)
                    normalized.append_char(*p);
                normalized.sure_null_terminator_but_not_append();
                auto norm_it = get_g_internalcall_map().find(normalized.get_const_chars());
                if (norm_it != get_g_internalcall_map().end())
                {
                    RET_ERR_ON_FAIL(HostInvokers::bind(method, norm_it->first, norm_it->second.invoker));
                    RET_OK(&norm_it->second);
                }
            }
        }
    }

    RET_OK(nullptr);
}

// Initialize internal calls system
void PInvokes::initialize()
{
    bcl::Adapter::register_pinvokes();
}

} // namespace vm
} // namespace leanclr
