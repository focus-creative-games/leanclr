#include <iterator>
#include "bcl/mono/managed_layouts.h"
#include "system_globalization_cultureinfo.h"
#include "icall_base.h"
#include "host/services.h"

#include "utils/string_builder.h"
#include "utils/string_util.h"
#include "vm/class.h"
#include "vm/object.h"
#include "vm/rt_array.h"
#include "vm/rt_string.h"

#include "culture_locale_strings.inc"

namespace leanclr
{
namespace icalls
{
using namespace locales;

namespace
{

// Layout must match System.Globalization.CultureInfo/Data in corlib.
using KnownCulture = CultureInfoEntry;

static void assign_known_culture(vm::RtCultureInfo* ci, const KnownCulture& culture)
{
    ci->lcid = culture.lcid;
    ci->parent_lcid = culture.parent_lcid;
    ci->datetime_index = culture.datetime_format_index;
    ci->number_index = culture.number_format_index;
    ci->default_calendar_type = culture.calendar_type;
    ci->text_info_data = reinterpret_cast<const char*>(&culture.text_info);

    ci->name = vm::String::create_string_from_utf8cstr(idx2string(culture.name));
    ci->englishname = vm::String::create_string_from_utf8cstr(idx2string(culture.englishname));
    ci->nativename = vm::String::create_string_from_utf8cstr(idx2string(culture.nativename));
    ci->iso2lang = vm::String::create_string_from_utf8cstr(idx2string(culture.iso2lang));
    ci->iso3lang = vm::String::create_string_from_utf8cstr(idx2string(culture.iso3lang));
    ci->win3lang = vm::String::create_string_from_utf8cstr(idx2string(culture.win3lang));
    ci->territory = idx2string(culture.territory)[0] != '\0' ? vm::String::create_string_from_utf8cstr(idx2string(culture.territory)) : nullptr;
}

static const KnownCulture* find_known_culture_by_name(const char* name)
{
    if (name == nullptr || name[0] == '\0')
    {
        return nullptr;
    }

    for (const KnownCulture& culture : culture_entries)
    {
        if (utils::StringUtil::equals_ignorecase(name, idx2string(culture.name)))
        {
            return &culture;
        }
    }
    return nullptr;
}

static const KnownCulture* find_known_culture_by_lcid(int32_t lcid)
{
    for (const KnownCulture& culture : culture_entries)
    {
        if (culture.lcid == lcid)
        {
            return &culture;
        }
    }
    return nullptr;
}

static bool culture_matches_filter(const KnownCulture& culture, bool neutral, bool specific, bool /*installed*/) noexcept
{
    const bool is_neutral = idx2string(culture.territory)[0] == '\0';
    const bool is_specific = !is_neutral;
    return (neutral && is_neutral) || (specific && is_specific);
}

static RtResult<vm::RtCultureInfo*> create_culture_from_known(const KnownCulture& culture) noexcept
{
    auto cls_cultureinfo = vm::Class::get_corlib_types().cls_cultureinfo;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtObject*, obj, LEANCLR_NEWOBJ_INTERNAL(cls_cultureinfo, "internal_get_cultures"));
    auto* ci = static_cast<vm::RtCultureInfo*>(obj);
    assign_known_culture(ci, culture);
    ci->constructed = true;
    RET_OK(ci);
}

} // namespace

RtResult<bool> SystemGlobalizationCultureInfo::construct_internal_locale_from_lcid(vm::RtCultureInfo* _this, int32_t culture_lcid) noexcept
{
    if (_this == nullptr)
    {
        RET_OK(false);
    }

    const KnownCulture* culture = find_known_culture_by_lcid(culture_lcid);
    if (culture == nullptr)
    {
        RET_OK(false);
    }

    assign_known_culture(_this, *culture);
    RET_OK(true);
}

/// @icall: System.Globalization.CultureInfo::construct_internal_locale_from_lcid(System.Int32)
static RtResultVoid construct_internal_locale_from_lcid_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                                const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto _this = EvalStackOp::get_param<vm::RtCultureInfo*>(params, 0);
    auto culture_lcid = EvalStackOp::get_param<int32_t>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemGlobalizationCultureInfo::construct_internal_locale_from_lcid(_this, culture_lcid));
    EvalStackOp::set_return(ret, static_cast<int32_t>(result));
    RET_VOID_OK();
}

RtResult<bool> SystemGlobalizationCultureInfo::construct_internal_locale_from_name(vm::RtCultureInfo* _this, vm::RtString* name) noexcept
{
    if (_this == nullptr || name == nullptr)
    {
        RET_OK(false);
    }

    utils::Utf8StringBuilder name_utf8(vm::String::get_chars_ptr(name), static_cast<size_t>(vm::String::get_length(name)));
    const KnownCulture* culture = find_known_culture_by_name(name_utf8.get_const_chars());
    if (culture == nullptr)
    {
        RET_OK(false);
    }

    assign_known_culture(_this, *culture);
    RET_OK(true);
}

/// @icall: System.Globalization.CultureInfo::construct_internal_locale_from_name(System.String)
static RtResultVoid construct_internal_locale_from_name_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                                const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto _this = EvalStackOp::get_param<vm::RtCultureInfo*>(params, 0);
    auto name = EvalStackOp::get_param<vm::RtString*>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemGlobalizationCultureInfo::construct_internal_locale_from_name(_this, name));
    EvalStackOp::set_return(ret, static_cast<int32_t>(result));
    RET_VOID_OK();
}

RtResult<vm::RtString*> SystemGlobalizationCultureInfo::get_current_locale_name() noexcept
{
    const char* locale = nullptr;
    if (host::Services::query_string(host::StringQuery::LocaleName, nullptr, &locale) || !locale || !*locale)
        return static_cast<vm::RtString*>(nullptr);

    // POSIX locale identifiers may include an encoding or variant, for
    // example fr_FR.UTF-8. CultureInfo expects the culture name on its own.
    char name[85];
    size_t length = 0;
    for (; locale[length] && locale[length] != '.' && locale[length] != '@'; ++length)
    {
        if (length == sizeof(name) - 1)
            return static_cast<vm::RtString*>(nullptr);
        name[length] = locale[length] == '_' ? '-' : locale[length];
    }
    name[length] = 0;
    const auto* culture = find_known_culture_by_name(name);
    return culture ? vm::String::create_string_from_utf8cstr(idx2string(culture->name)) : static_cast<vm::RtString*>(nullptr);
}

/// @icall: System.Globalization.CultureInfo::get_current_locale_name
static RtResultVoid get_current_locale_name_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                    const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtString*, locale_name, SystemGlobalizationCultureInfo::get_current_locale_name());
    EvalStackOp::set_return(ret, locale_name);
    RET_VOID_OK();
}

RtResult<vm::RtArray*> SystemGlobalizationCultureInfo::internal_get_cultures(bool neutral, bool specific, bool installed) noexcept
{
    int32_t count = 0;
    for (const KnownCulture& culture : culture_entries)
    {
        if (!culture_matches_filter(culture, neutral, specific, installed))
        {
            continue;
        }
        ++count;
    }

    // InvariantCulture is not in the culture table; il2cpp/mono reserve the first slot when neutral is requested.
    if (neutral)
    {
        ++count;
    }

    auto cls_cultureinfo = vm::Class::get_corlib_types().cls_cultureinfo;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtArray*, cultures,
                                            LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(cls_cultureinfo, count, "internal_get_cultures"));

    int32_t index = 0;
    if (neutral)
    {
        vm::Array::set_array_data_at<vm::RtCultureInfo*>(cultures, index++, nullptr);
    }

    for (const KnownCulture& culture : culture_entries)
    {
        if (!culture_matches_filter(culture, neutral, specific, installed))
        {
            continue;
        }

        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtCultureInfo*, ci, create_culture_from_known(culture));
        vm::Array::set_array_data_at<vm::RtCultureInfo*>(cultures, index, ci);
        ++index;
    }

    RET_OK(cultures);
}

RtResultVoid SystemGlobalizationCultureInfo::set_user_preferred_culture_info_in_app_x(vm::RtCultureInfo* /*_this*/, vm::RtString* /*name*/) noexcept
{
    RET_VOID_OK();
}

RtResultVoid SystemGlobalizationCultureInfo::initialize_user_preferred_culture_info_in_app_x(vm::RtMulticastDelegate* /*onCultureInfoChangedInAppX*/) noexcept
{
    WARN_NOT_IMPLEMENTED_ERROR_THEN_RETURN_VOID("System.Globalization.CultureInfo::initialize_user_preferred_culture_info_in_app_x");
}

/// @icall: System.Globalization.CultureInfo::SetUserPreferredCultureInfoInAppX(System.String)
static RtResultVoid set_user_preferred_culture_info_in_app_x_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                                     const interp::RtStackObject* params, interp::RtStackObject* /*ret*/) noexcept
{
    auto _this = EvalStackOp::get_param<vm::RtCultureInfo*>(params, 0);
    auto name = EvalStackOp::get_param<vm::RtString*>(params, 1);
    return SystemGlobalizationCultureInfo::set_user_preferred_culture_info_in_app_x(_this, name);
}

/// @icall: System.Globalization.CultureInfo::InitializeUserPreferredCultureInfoInAppX(System.Globalization.CultureInfo/OnCultureInfoChangedDelegate)
static RtResultVoid initialize_user_preferred_culture_info_in_app_x_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                                            const interp::RtStackObject* params, interp::RtStackObject* /*ret*/) noexcept
{
    auto on_changed = EvalStackOp::get_param<vm::RtMulticastDelegate*>(params, 0);
    return SystemGlobalizationCultureInfo::initialize_user_preferred_culture_info_in_app_x(on_changed);
}

/// @icall: System.Globalization.CultureInfo::internal_get_cultures(System.Boolean,System.Boolean,System.Boolean)
static RtResultVoid internal_get_cultures_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                                  const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto neutral = EvalStackOp::get_param<bool>(params, 0);
    auto specific = EvalStackOp::get_param<bool>(params, 1);
    auto installed = EvalStackOp::get_param<bool>(params, 2);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtArray*, cultures, SystemGlobalizationCultureInfo::internal_get_cultures(neutral, specific, installed));
    EvalStackOp::set_return(ret, cultures);
    RET_VOID_OK();
}

static RtResultVoid region_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                   interp::RtStackObject* r) noexcept
{
    auto* region = EvalStackOp::get_param<vm::RtRegionInfo*>(p, 0);
    auto* name = EvalStackOp::get_param<vm::RtString*>(p, 1);
    if (!region || !name)
        RET_ERR(RtErr::ArgumentNull);
    utils::Utf8StringBuilder text(vm::String::get_chars_ptr(name), static_cast<size_t>(vm::String::get_length(name)));
    for (const auto& key : region_name_entries)
    {
        if (!utils::StringUtil::equals_ignorecase(text.get_const_chars(), idx2string(key.name)))
            continue;
        const auto& e = region_entries[key.region_entry_index];
        region->geo_id = e.geo_id;
        region->iso2name = vm::String::create_string_from_utf8cstr(idx2string(e.iso2name));
        region->iso3name = vm::String::create_string_from_utf8cstr(idx2string(e.iso3name));
        region->win3name = vm::String::create_string_from_utf8cstr(idx2string(e.win3name));
        region->english_name = vm::String::create_string_from_utf8cstr(idx2string(e.english_name));
        region->native_name = vm::String::create_string_from_utf8cstr(idx2string(e.native_name));
        region->currency_symbol = vm::String::create_string_from_utf8cstr(idx2string(e.currency_symbol));
        region->iso_currency_symbol = vm::String::create_string_from_utf8cstr(idx2string(e.iso_currency_symbol));
        region->currency_english_name = vm::String::create_string_from_utf8cstr(idx2string(e.currency_english_name));
        region->currency_native_name = vm::String::create_string_from_utf8cstr(idx2string(e.currency_native_name));

        r->i32 = 1;
        RET_VOID_OK();
    }
    r->i32 = 0;
    RET_VOID_OK();
}

static vm::InternalCallEntry s_internal_call_entries_system_globalization_cultureinfo[] = {
    {"System.Globalization.RegionInfo::construct_internal_region_from_name(System.String)", nullptr, region_invoker},
    {"System.Globalization.CultureInfo::construct_internal_locale_from_lcid(System.Int32)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::construct_internal_locale_from_lcid, construct_internal_locale_from_lcid_invoker},
    {"System.Globalization.CultureInfo::construct_internal_locale_from_name(System.String)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::construct_internal_locale_from_name, construct_internal_locale_from_name_invoker},
    {"System.Globalization.CultureInfo::get_current_locale_name", (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::get_current_locale_name,
     get_current_locale_name_invoker},
    {"System.Globalization.CultureInfo::internal_get_cultures(System.Boolean,System.Boolean,System.Boolean)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::internal_get_cultures, internal_get_cultures_invoker},
    {"System.Globalization.CultureInfo::SetUserPreferredCultureInfoInAppX(System.String)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::set_user_preferred_culture_info_in_app_x, set_user_preferred_culture_info_in_app_x_invoker},
    {"System.Globalization.CultureInfo::InitializeUserPreferredCultureInfoInAppX(System.Globalization.CultureInfo/OnCultureInfoChangedDelegate)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureInfo::initialize_user_preferred_culture_info_in_app_x,
     initialize_user_preferred_culture_info_in_app_x_invoker},
};

utils::Span<vm::InternalCallEntry> SystemGlobalizationCultureInfo::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_globalization_cultureinfo,
                                              std::size(s_internal_call_entries_system_globalization_cultureinfo));
}

} // namespace icalls
} // namespace leanclr
