#include <iterator>
#include "bcl/mono/managed_layouts.h"
#include "system_globalization_culturedata.h"
#include "icall_base.h"

#include "vm/class.h"
#include "vm/rt_array.h"
#include "vm/rt_string.h"

#include "culture_locale_strings.inc"

namespace leanclr
{
namespace icalls
{
using namespace locales;

static RtResult<vm::RtArray*> create_string_array(const char* const* items, int32_t count) noexcept
{
    auto cls_string = vm::Class::get_corlib_types().cls_string;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtArray*, arr, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(cls_string, count, "fill_culture_data"));
    for (int32_t i = 0; i < count; ++i)
    {
        vm::Array::set_array_data_at<vm::RtString*>(arr, i, vm::String::create_string_from_utf8cstr(items[i]));
    }
    RET_OK(arr);
}

namespace
{

struct DateTimeCultureFillData
{
    const char* am_designator;
    const char* pm_designator;
    const char* time_separator;
    const char* const* long_times;
    int32_t long_times_count;
    const char* const* short_times;
    int32_t short_times_count;
    int32_t first_day_of_week;
    int32_t first_week_of_year;
};

struct NumberFormatEntryManaged
{
    int32_t currency_decimal_digits;
    int32_t currency_decimal_separator;
    int32_t currency_group_separator;
    int32_t currency_group_sizes0;
    int32_t currency_group_sizes1;
    int32_t currency_negative_pattern;
    int32_t currency_positive_pattern;
    int32_t currency_symbol;
    int32_t nan_symbol;
    int32_t negative_infinity_symbol;
    int32_t negative_sign;
    int32_t number_decimal_digits;
    int32_t number_decimal_separator;
    int32_t number_group_separator;
    int32_t number_group_sizes0;
    int32_t number_group_sizes1;
    int32_t number_negative_pattern;
    int32_t per_mille_symbol;
    int32_t percent_negative_pattern;
    int32_t percent_positive_pattern;
    int32_t percent_symbol;
    int32_t positive_infinity_symbol;
    int32_t positive_sign;
};

// Layout aligned with mono/metadata/culture-info-tables.h (NumberFormatEntry).
using NumberFormatEntryNative = NumberFormatEntry;

static const NumberFormatEntry* find_number_format_entry(int index)
{
    return unsigned(index) < std::size(number_format_entries) ? &number_format_entries[index] : nullptr;
}

static void assign_number_format_entry(NumberFormatEntryManaged* managed, const NumberFormatEntryNative& native)
{
    managed->currency_decimal_digits = native.currency_decimal_digits;
    managed->currency_decimal_separator = native.currency_decimal_separator;
    managed->currency_group_separator = native.currency_group_separator;
    managed->currency_group_sizes0 = native.currency_group_sizes[0];
    managed->currency_group_sizes1 = native.currency_group_sizes[1];
    managed->currency_negative_pattern = native.currency_negative_pattern;
    managed->currency_positive_pattern = native.currency_positive_pattern;
    managed->currency_symbol = native.currency_symbol;
    managed->nan_symbol = native.nan_symbol;
    managed->negative_infinity_symbol = native.negative_infinity_symbol;
    managed->negative_sign = native.negative_sign;
    managed->number_decimal_digits = native.number_decimal_digits;
    managed->number_decimal_separator = native.number_decimal_separator;
    managed->number_group_separator = native.number_group_separator;
    managed->number_group_sizes0 = native.number_group_sizes[0];
    managed->number_group_sizes1 = native.number_group_sizes[1];
    managed->number_negative_pattern = native.number_negative_pattern;
    managed->per_mille_symbol = native.per_mille_symbol;
    managed->percent_negative_pattern = native.percent_negative_pattern;
    managed->percent_positive_pattern = native.percent_positive_pattern;
    managed->percent_symbol = native.percent_symbol;
    managed->positive_infinity_symbol = native.positive_infinity_symbol;
    managed->positive_sign = native.positive_sign;
}

static void assign_datetime_culture_data(vm::RtCultureData* culture_data, const DateTimeCultureFillData& data)
{
    culture_data->sm1159 = vm::String::create_string_from_utf8cstr(data.am_designator);
    culture_data->pm2359 = vm::String::create_string_from_utf8cstr(data.pm_designator);
    culture_data->time_separator = vm::String::create_string_from_utf8cstr(data.time_separator);
    culture_data->first_day_of_week = data.first_day_of_week;
    culture_data->first_week_of_year = data.first_week_of_year;

    auto long_times = create_string_array(data.long_times, data.long_times_count);
    if (long_times.is_ok())
    {
        culture_data->long_times = long_times.unwrap();
    }
    auto short_times = create_string_array(data.short_times, data.short_times_count);
    if (short_times.is_ok())
    {
        culture_data->short_times = short_times.unwrap();
    }
}

} // namespace

RtResult<const uint8_t*> SystemGlobalizationCultureData::fill_number_data(int32_t number_index, void* managed) noexcept
{
    auto* managed_entry = reinterpret_cast<NumberFormatEntryManaged*>(managed);
    if (managed_entry == nullptr)
    {
        RET_OK(reinterpret_cast<const uint8_t*>(locale_strings));
    }

    const NumberFormatEntryNative* native = find_number_format_entry(number_index);
    if (native == nullptr)
    {
        RET_ERR(RtErr::Argument);
    }

    assign_number_format_entry(managed_entry, *native);
    RET_OK(reinterpret_cast<const uint8_t*>(locale_strings));
}

RtResultVoid SystemGlobalizationCultureData::fill_culture_data(vm::RtCultureData* _this, int32_t datetime_index) noexcept
{
    if (_this == nullptr)
    {
        RET_VOID_OK();
    }

    if (unsigned(datetime_index) >= std::size(datetime_format_entries))
        RET_ERR(RtErr::Argument);
    const auto& e = datetime_format_entries[datetime_index];
    const char *longs[NUM_LONG_TIME_PATTERNS], *shorts[NUM_SHORT_TIME_PATTERNS];
    int l = 0, k = 0;
    for (auto x : e.long_time_patterns)
        if (x)
            longs[l++] = pattern2string(x);
    for (auto x : e.short_time_patterns)
        if (x)
            shorts[k++] = pattern2string(x);
    assign_datetime_culture_data(_this, {idx2string(e.am_designator), idx2string(e.pm_designator), idx2string(e.time_separator), longs, l, shorts, k,
                                         e.first_day_of_week, e.calendar_week_rule});
    RET_VOID_OK();
}

/// @icall: System.Globalization.CultureData::fill_culture_data(System.Int32)
static RtResultVoid fill_culture_data_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                              const interp::RtStackObject* params, interp::RtStackObject* /*ret*/) noexcept
{
    auto _this = EvalStackOp::get_param<vm::RtCultureData*>(params, 0);
    auto datetime_index = EvalStackOp::get_param<int32_t>(params, 1);
    return SystemGlobalizationCultureData::fill_culture_data(_this, datetime_index);
}

/// @icall: System.Globalization.CultureData::fill_number_data(System.Int32,System.Globalization.CultureData/NumberFormatEntryManaged&)
static RtResultVoid fill_number_data_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method,
                                             const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto number_index = EvalStackOp::get_param<int32_t>(params, 0);
    auto managed = EvalStackOp::get_param<void*>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const uint8_t*, locale_strings, SystemGlobalizationCultureData::fill_number_data(number_index, managed));
    EvalStackOp::set_return(ret, locale_strings);
    RET_VOID_OK();
}

static vm::InternalCallEntry s_internal_call_entries_system_globalization_culturedata[] = {
    {"System.Globalization.CultureData::fill_culture_data(System.Int32)", (vm::InternalCallFunction)&SystemGlobalizationCultureData::fill_culture_data,
     fill_culture_data_invoker},
    {"System.Globalization.CultureData::fill_number_data(System.Int32,System.Globalization.CultureData/NumberFormatEntryManaged&)",
     (vm::InternalCallFunction)&SystemGlobalizationCultureData::fill_number_data, fill_number_data_invoker},
};

utils::Span<vm::InternalCallEntry> SystemGlobalizationCultureData::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_globalization_culturedata,
                                              std::size(s_internal_call_entries_system_globalization_culturedata));
}

} // namespace icalls
} // namespace leanclr
