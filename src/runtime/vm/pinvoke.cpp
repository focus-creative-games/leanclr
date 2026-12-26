#include "host_invokers.h"
#include "pinvoke.h"
#include <cstdio>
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
    }

    // LibraryImport helpers have compiler-generated names and changing suffixes.
    // Prefer explicit managed bindings above. Never strip a name and retry across DLLs.
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(std::optional<metadata::RowImplMap>, row, Method::get_imp_map_info(method));
    if (row)
    {
        auto* image = method->parent->image;
        auto scope = image->get_cli_image().read_module_ref(row->import_scope);
        if (scope)
        {
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const char*, dll, image->get_string(scope->name));
            if (const char* library = bcl::Adapter::import_library(dll))
            {
                DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const char*, entry, image->get_string(row->import_name));
                sb.clear();
                sb.append_char('@');
                sb.append_cstr(library);
                sb.append_char('!');
                sb.append_cstr(entry);
                sb.append_char('#');
                char arity[12];
                std::snprintf(arity, sizeof(arity), "%u", static_cast<unsigned>(method->parameter_count));
                sb.append_cstr(arity);
                sb.append_char('\0');
                auto it = get_g_internalcall_map().find(sb.get_const_chars());
                if (it != get_g_internalcall_map().end())
                {
                    RET_ERR_ON_FAIL(HostInvokers::bind(method, it->first, it->second.invoker));
                    RET_OK(&it->second);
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
