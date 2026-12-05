#include <iterator>
#include "bcl/mono/managed_layouts.h"
#include "system_globalization_calendardata.h"
#include "icall_base.h"

#include "utils/string_builder.h"
#include "utils/string_util.h"
#include "vm/class.h"
#include "vm/rt_array.h"
#include "vm/rt_string.h"

#include "culture_locale_strings.inc"

namespace leanclr
{
namespace icalls
{
using namespace locales;

static bool is_gregorian_calendar_id(int32_t calendar_id)
{
    return calendar_id == 1 || calendar_id == 2 || calendar_id == 257;
}

static RtResult<vm::RtArray*> create_string_array(const char* const* items, int32_t count) noexcept
{
    auto cls_string = vm::Class::get_corlib_types().cls_string;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtArray*, arr, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(cls_string, count, "fill_calendar_data"));
    for (int32_t i = 0; i < count; ++i)
    {
        vm::Array::set_array_data_at<vm::RtString*>(arr, i, vm::String::create_string_from_utf8cstr(items[i]));
    }
    RET_OK(arr);
}

namespace
{

static void assign_optional_string_array(vm::RtArray** dest, const char* const* items, int32_t count)
{
    auto arr = create_string_array(items, count);
    if (arr.is_ok())
    {
        *dest = arr.unwrap();
    }
}

template <size_t N>
static void fill_names(vm::RtArray** target, const stridx_t (&indices)[N], bool pattern = false)
{
    const char* names[N];
    int count = 0;
    for (auto idx : indices)
    {
        if (pattern && !idx)
            break;
        names[count++] = pattern ? pattern2string(idx) : dtidx2string(idx);
    }
    assign_optional_string_array(target, names, count);
}

} // namespace

RtResult<bool> SystemGlobalizationCalendarData::fill_calendar_data(vm::RtCalendarData* _this, vm::RtString* locale_name, int32_t calendar_id) noexcept
{
    if (_this == nullptr)
    {
        RET_ERR(RtErr::NullReference);
    }
    assert(locale_name != nullptr);

    if (!is_gregorian_calendar_id(calendar_id))
    {
        RET_OK(false);
    }

    utils::Utf8StringBuilder locale_utf8(vm::String::get_chars_ptr(locale_name), static_cast<size_t>(vm::String::get_length(locale_name)));
    for (const auto& culture : culture_entries)
    {
        if (!utils::StringUtil::equals_ignorecase(locale_utf8.get_const_chars(), idx2string(culture.name)))
            continue;
        const auto& e = datetime_format_entries[culture.datetime_format_index];
        _this->month_day = vm::String::create_string_from_utf8cstr(pattern2string(e.month_day_pattern));
        _this->native_calendar_name = vm::String::create_string_from_utf8cstr(dtidx2string(culture.native_calendar_names[0]));
        _this->two_digit_year_max = 2029;
        fill_names(&_this->short_date_patterns, e.short_date_patterns, true);
        fill_names(&_this->long_date_patterns, e.long_date_patterns, true);
        fill_names(&_this->year_month_patterns, e.year_month_patterns, true);
        fill_names(&_this->day_names, e.day_names);
        fill_names(&_this->abbreviated_day_names, e.abbreviated_day_names);
        fill_names(&_this->super_short_day_names, e.shortest_day_names);
        fill_names(&_this->month_names, e.month_names);
        fill_names(&_this->abbreviated_month_names, e.abbreviated_month_names);
        fill_names(&_this->month_genitive_names, e.month_genitive_names);
        fill_names(&_this->abbreviated_month_genitive_names, e.abbreviated_month_genitive_names);
        _this->leap_year_month_names = _this->month_names;
        RET_OK(true);
    }
    RET_OK(false);
}

/// @icall: System.Globalization.CalendarData::fill_calendar_data(System.String,System.Int32)
static RtResultVoid fill_calendar_data_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                               const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto _this = EvalStackOp::get_param<vm::RtCalendarData*>(params, 0);
    auto locale_name = EvalStackOp::get_param<vm::RtString*>(params, 1);
    auto calendar_id = EvalStackOp::get_param<int32_t>(params, 2);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemGlobalizationCalendarData::fill_calendar_data(_this, locale_name, calendar_id));
    EvalStackOp::set_return(ret, static_cast<int32_t>(result));
    RET_VOID_OK();
}

static vm::InternalCallEntry s_internal_call_entries_system_globalization_calendardata[] = {
    {"System.Globalization.CalendarData::fill_calendar_data(System.String,System.Int32)",
     (vm::InternalCallFunction)&SystemGlobalizationCalendarData::fill_calendar_data, fill_calendar_data_invoker},
};

utils::Span<vm::InternalCallEntry> SystemGlobalizationCalendarData::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_globalization_calendardata,
                                              std::size(s_internal_call_entries_system_globalization_calendardata));
}

} // namespace icalls
} // namespace leanclr
