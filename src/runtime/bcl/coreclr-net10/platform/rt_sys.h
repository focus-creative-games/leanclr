#pragma once

#include "core/rt_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr
{
namespace platform
{
class RtSys
{
  public:
    using EnumSystemLocalesExCallback = int32_t (*)(Utf16Char* locale_name, uint32_t flags, void* context);
    using EnumCalendarInfoExExCallback = int32_t (*)(Utf16Char* calendar_info, uint32_t calendar, intptr_t reserved, void* context);
    using EnumTimeFormatsExCallback = int32_t (*)(Utf16Char* time_format, void* context);

    static int32_t get_last_win32_error();
    static void set_last_win32_error(int32_t error);
    static uint32_t get_environment_variable(const Utf16Char* variable_name, Utf16Char* value, uint32_t value_length);
    static int32_t set_environment_variable(const Utf16Char* variable_name, const Utf16Char* value);
#if defined(LEANCLR_EXECUTION_FULL)
    static int32_t preferred_ui_languages(uint32_t flags, uint32_t* count, Utf16Char* output, uint32_t* length);
#endif
    static int32_t get_locale_info_ex(const Utf16Char* locale_name, uint32_t lc_type, Utf16Char* locale_data, int32_t locale_data_length);
    static int32_t lcid_to_locale_name(int32_t locale_id, Utf16Char* locale_name, int32_t locale_name_length, uint32_t flags);
    static int32_t locale_name_to_lcid(const Utf16Char* locale_name, uint32_t flags);
    static int32_t resolve_locale_name(const Utf16Char* locale_name, Utf16Char* locale_name_buffer, int32_t locale_name_buffer_length);
    static int32_t enum_system_locales_ex(EnumSystemLocalesExCallback callback, uint32_t flags, void* context, intptr_t reserved);
    static int32_t get_calendar_info_ex(const Utf16Char* locale_name, uint32_t calendar, intptr_t reserved, uint32_t cal_type, void* cal_data,
                                        int32_t cal_data_length, int32_t* value);
    static int32_t enum_calendar_info_ex_ex(EnumCalendarInfoExExCallback callback, const Utf16Char* locale_name, uint32_t calendar, const Utf16Char* reserved,
                                            uint32_t cal_type, void* context);
    static int32_t enum_time_formats_ex(EnumTimeFormatsExCallback callback, const Utf16Char* locale_name, uint32_t flags, void* context);
    static int32_t lc_map_string_ex(const Utf16Char* locale_name, uint32_t map_flags, const Utf16Char* source, int32_t source_length, void* destination,
                                    int32_t destination_length, void* version_information, void* reserved, intptr_t sort_handle);
    static int32_t find_nls_string_ex(const Utf16Char* locale_name, uint32_t find_flags, const Utf16Char* source, int32_t source_length, const Utf16Char* value,
                                      int32_t value_length, int32_t* found_length, void* version_information, void* reserved, intptr_t sort_handle);
    static int32_t find_string_ordinal(uint32_t find_flags, const Utf16Char* source, int32_t source_length, const Utf16Char* value, int32_t value_length,
                                       int32_t ignore_case);
    static int32_t compare_string_ordinal(const Utf16Char* left, int32_t left_length, const Utf16Char* right, int32_t right_length, int32_t ignore_case);
    static int32_t compare_string_ex(const Utf16Char* locale_name, uint32_t compare_flags, const Utf16Char* string1, int32_t string1_length,
                                     const Utf16Char* string2, int32_t string2_length, void* version_information, void* reserved, intptr_t sort_handle);
    static int32_t double_to_string(double value, const char* format, char* buffer, int32_t buffer_size);
    static int32_t ch_mod(vm::RtString* path, int32_t mode);
    static int32_t mk_dir(vm::RtString* path, int32_t mode);
    static int32_t rename(vm::RtString* old_path, vm::RtString* new_path);
    static int32_t rm_dir(vm::RtString* path);
    static int32_t unlink(vm::RtString* path);
    static intptr_t open_dir(vm::RtString* path);
    static int32_t close_dir(intptr_t dir);
    static int32_t get_read_dir_r_buffer_size();
    static int32_t read_dir_r(intptr_t dir, uint8_t* buffer, int32_t buffer_size, void* output_entry);
    static int32_t read_link(vm::RtString* path, vm::RtArray* buffer, int32_t buffer_size);
    static int32_t link(vm::RtString* source, vm::RtString* target);
    static int32_t symlink(vm::RtString* target, vm::RtString* link_path);
    static uint32_t get_e_uid();
    static uint32_t get_e_gid();
    static int32_t convert_error_pal_to_platform(int32_t error);
    static int32_t convert_error_platform_to_pal(int32_t error);
    static uint8_t* str_error_r(int32_t error, uint8_t* buffer, int32_t buffer_size);
    static bool get_non_cryptographically_secure_random_bytes(uint8_t* buffer, int32_t length);
    static int32_t copy_file(vm::RtObject* source, vm::RtObject* destination);
    static int32_t lchflags(vm::RtString* path, uint32_t flags);
    static int32_t lchflags_can_set_hidden_flag();
    static int32_t utime(vm::RtString* path, void* time_buffer);
    static int32_t utimes(vm::RtString* path, void* time_value_pair);
    static int32_t globalization_get_time_zone_display_name(vm::RtString* locale_name, vm::RtString* time_zone_id, int32_t type, vm::RtObject* result,
                                                            int32_t result_length);
    static int32_t f_stat(vm::RtObject* fd, void* output);
    static int32_t stat_string(vm::RtString* path, void* output);
    static int32_t stat_byte(uint8_t* path, void* output);
    static int32_t lstat_string(vm::RtString* path, void* output);
    static int32_t lstat_byte(uint8_t* path, void* output);
};
} // namespace platform
} // namespace leanclr
