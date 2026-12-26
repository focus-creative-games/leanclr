#pragma once

#include <stdint.h>
#include <stddef.h>
#ifndef __cplusplus
#include <stdbool.h>
#endif
#if defined(_MSC_VER)
#include <malloc.h>
#elif defined(__GNUC__)
#include <alloca.h>
#endif

#include "export.h"
#include "diagnostics.h"

typedef struct LeanclrTypeSig LeanclrTypeSig;
typedef struct LeanclrAssembly LeanclrAssembly;
typedef struct LeanclrModuleDef LeanclrModuleDef;
typedef struct LeanclrClass LeanclrClass;
typedef struct LeanclrMethodInfo LeanclrMethodInfo;
typedef struct LeanclrFieldInfo LeanclrFieldInfo;
typedef struct LeanclrPropertyInfo LeanclrPropertyInfo;
typedef struct LeanclrEventInfo LeanclrEventInfo;
typedef struct LeanclrException LeanclrException;
typedef struct LeanclrStackObject LeanclrStackObject;

#define LEANCLR_STACK_OBJECT_SIZE 8

#define leanclr_get_stack_object_size_of_byte_size(byte_size) (((byte_size) + LEANCLR_STACK_OBJECT_SIZE - 1) / LEANCLR_STACK_OBJECT_SIZE)

#ifdef __cplusplus
extern "C"
{
#endif

    LEANCLR_API int32_t leanclr_initialize_runtime(void);
    LEANCLR_API void leanclr_shutdown_runtime(void);
    // Initialization attaches the owner. Other hosts attach before VM calls.
    // Pair leave/enter around native waits. Keep objects in GC handles and
    // do not access managed memory outside execution. Detach before OS exit.
    LEANCLR_API bool leanclr_attach_thread(void);
    LEANCLR_API bool leanclr_detach_thread(void);
    LEANCLR_API bool leanclr_leave_execution(void);
    LEANCLR_API bool leanclr_enter_execution(void);
    // Opaque strong roots. Use only while attached and owning execution.
    // Free each handle exactly once before shutdown.
    // All calls require an attached thread holding exclusive VM execution.
    // begin returns false if disabled, unsupported or already running. Zero
    // limit selects 16 MiB of journal/frontier pages (excludes mark bitmap).
    LEANCLR_API bool leanclr_gc_begin(size_t scratch_limit_bytes);
    // Soft time/work budgets. Zero disables one budget. Both zero select
    // 1024 work units. Status -1 invalid, 0 idle/done, 1 marking, 2 sweeping,
    // 3 synchronous full fallback. Explicit or automatic GC between steps
    // can end a cycle and increment the cumulative fallback counter.
    LEANCLR_API int32_t leanclr_gc_step(uint64_t time_budget_ns, uint32_t work_budget);
    LEANCLR_API bool leanclr_gc_stats(uint64_t* fallback_count, uint64_t* peak_scratch_bytes);

    LEANCLR_API void* leanclr_retain_object(void* object);
    LEANCLR_API void* leanclr_handle_target(void* handle);
    LEANCLR_API void leanclr_release_handle(void* handle);

    LEANCLR_API size_t leanclr_get_assembly_count(void);
    LEANCLR_API size_t leanclr_get_assemblies(LeanclrAssembly** out_assemblies, size_t out_assemblies_capacity, LeanclrException** out_exception);
    LEANCLR_API LeanclrAssembly* leanclr_get_assembly(const char* assembly_name);
    LEANCLR_API LeanclrAssembly* leanclr_load_assembly(const char* assembly_name, LeanclrException** out_exception);
    LEANCLR_API LeanclrAssembly* leanclr_get_assembly_by_module(LeanclrModuleDef* mod);
    LEANCLR_API LeanclrModuleDef* leanclr_get_module_by_assembly(LeanclrAssembly* ass);
    LEANCLR_API bool leanclr_is_corlib(LeanclrModuleDef* mod);
    LEANCLR_API const char* leanclr_get_module_name_noext(LeanclrModuleDef* mod);

    LEANCLR_API size_t leanclr_get_class_count(LeanclrModuleDef* mod);
    LEANCLR_API void leanclr_get_classes(LeanclrModuleDef* mod, bool export_only, LeanclrClass*** out_class_buf, size_t* out_class_buf_capacity,
                                         LeanclrException** out_exception);
    LEANCLR_API LeanclrClass* leanclr_get_class_by_name(LeanclrModuleDef* mod, const char* full_name, bool ignore_case, LeanclrException** out_exception);

    LEANCLR_API LeanclrModuleDef* leanclr_get_class_module(LeanclrClass* klass);
    LEANCLR_API const char* leanclr_get_class_namespace(LeanclrClass* klass);
    LEANCLR_API const char* leanclr_get_class_name(LeanclrClass* klass);
    LEANCLR_API const LeanclrTypeSig* leanclr_get_class_byval_typesig(LeanclrClass* klass);
    LEANCLR_API const LeanclrTypeSig* leanclr_get_class_byref_typesig(LeanclrClass* klass);
    LEANCLR_API LeanclrClass* leanclr_get_class_parent(LeanclrClass* klass);
    LEANCLR_API void leanclr_get_class_interfaces(LeanclrClass* klass, const LeanclrClass*** out_interfaces, size_t* out_count,
                                                  LeanclrException** out_exception);

    LEANCLR_API LeanclrClass* leanclr_get_class_enclosing_class(LeanclrClass* klass);
    LEANCLR_API void leanclr_get_class_nested_classes(LeanclrClass* klass, const LeanclrClass*** out_nested_classes, size_t* out_count,
                                                      LeanclrException** out_exception);

    LEANCLR_API void leanclr_get_class_methods(LeanclrClass* klass, const LeanclrMethodInfo*** out_methods, size_t* out_count,
                                               LeanclrException** out_exception);
    LEANCLR_API const LeanclrMethodInfo* leanclr_get_class_method_by_name(LeanclrClass* klass, const char* method_name, LeanclrException** out_exception);

    LEANCLR_API void leanclr_get_class_field(LeanclrClass* klass, const LeanclrFieldInfo** out_fields, size_t* out_count, LeanclrException** out_exception);
    LEANCLR_API const LeanclrFieldInfo* leanclr_get_class_field_by_name(LeanclrClass* klass, const char* field_name, LeanclrException** out_exception);
    LEANCLR_API void leanclr_get_class_properties(LeanclrClass* klass, const LeanclrPropertyInfo** out_properties, size_t* out_count,
                                                  LeanclrException** out_exception);
    LEANCLR_API const LeanclrPropertyInfo* leanclr_get_class_property_by_name(LeanclrClass* klass, const char* property_name, LeanclrException** out_exception);

    LEANCLR_API void leanclr_get_class_events(LeanclrClass* klass, const LeanclrEventInfo** out_events, size_t* out_count, LeanclrException** out_exception);

    LEANCLR_API const LeanclrEventInfo* leanclr_get_class_event_by_name(LeanclrClass* klass, const char* event_name, LeanclrException** out_exception);

    LEANCLR_API void leanclr_get_argument(const LeanclrStackObject* eval_stack, size_t* offset, void* data, size_t data_size);
    LEANCLR_API void leanclr_push_argument(LeanclrStackObject* eval_stack, size_t* offset, const void* data, size_t data_size);

    LEANCLR_API void leanclr_get_return_value(const LeanclrStackObject* ret_buff, void* data, size_t data_size);
    LEANCLR_API void leanclr_set_return_value(LeanclrStackObject* eval_stack, const void* data, size_t data_size);

    LEANCLR_API size_t leanclr_get_total_arg_stack_object_size(const LeanclrMethodInfo* method);
    LEANCLR_API size_t leanclr_get_return_value_stack_object_size(const LeanclrMethodInfo* method);

    typedef void (*LeanclrMethodPointer)(void);
    // Five-argument C callback ABI. The runtime supplies a non-null exception
    // output initialized to NULL. Set it to a managed exception to fail; otherwise
    // write the return buffer. Never throw a C++ exception across this boundary.
    typedef void (*LeanclrMethodInvoker)(LeanclrMethodPointer method_ptr, const LeanclrMethodInfo* method, const LeanclrStackObject* args,
                                         LeanclrStackObject* ret, LeanclrException** exception);

    // Register on the runtime owner thread before the target is first resolved.
    // Registration copies the name; callback code must outlive the runtime.
    LEANCLR_API void leanclr_register_pinvoke_func(const char* name, LeanclrMethodPointer func, LeanclrMethodInvoker invoker);
    LEANCLR_API void leanclr_register_internal_call_func(const char* name, LeanclrMethodPointer func, LeanclrMethodInvoker invoker);
    LEANCLR_API void leanclr_register_newobj_internal_call_func(const char* name, LeanclrMethodInvoker invoker);
    LEANCLR_API void leanclr_register_intrinsic_func(const char* name, LeanclrMethodPointer func, LeanclrMethodInvoker invoker);
    LEANCLR_API void leanclr_register_newobj_intrinsic_func(const char* name, LeanclrMethodInvoker invoker);

    LEANCLR_API void leanclr_invoke_with_buffer(const LeanclrMethodInfo* method, const LeanclrStackObject* arg_buff, LeanclrStackObject* ret_buff,
                                                LeanclrException** out_exception);

#define LEANCLR_DECLARING_ALLOC_METHOD_ARGUMENT_BUFFER(arg_buff_name, offset, method)                                                             \
    LeanclrStackObject* arg_buff_name = (LeanclrStackObject*)alloca(leanclr_get_total_arg_stack_object_size(method) * LEANCLR_STACK_OBJECT_SIZE); \
    size_t offset = 0;

#define LEANCLR_DECLARING_ALLOC_METHOD_RETURN_BUFFER(ret_buff_name, method) \
    LeanclrStackObject* ret_buff_name = (LeanclrStackObject*)alloca(leanclr_get_return_value_stack_object_size(method) * LEANCLR_STACK_OBJECT_SIZE);

#ifdef __cplusplus
}
#endif
#ifdef __cplusplus
// Source-compatible reference overloads; the exported ABI uses C pointers.
inline void leanclr_get_classes(LeanclrModuleDef* mod, bool export_only, LeanclrClass**& class_buf, size_t& class_buf_capacity,
                                LeanclrException** out_exception)
{
    leanclr_get_classes(mod, export_only, &class_buf, &class_buf_capacity, out_exception);
}

inline void leanclr_get_class_interfaces(LeanclrClass* klass, const LeanclrClass**& interfaces, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_interfaces(klass, &interfaces, &count, out_exception);
}

inline void leanclr_get_class_nested_classes(LeanclrClass* klass, const LeanclrClass**& nested_classes, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_nested_classes(klass, &nested_classes, &count, out_exception);
}

inline void leanclr_get_class_methods(LeanclrClass* klass, const LeanclrMethodInfo**& methods, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_methods(klass, &methods, &count, out_exception);
}

inline void leanclr_get_class_field(LeanclrClass* klass, const LeanclrFieldInfo*& fields, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_field(klass, &fields, &count, out_exception);
}

inline void leanclr_get_class_properties(LeanclrClass* klass, const LeanclrPropertyInfo*& properties, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_properties(klass, &properties, &count, out_exception);
}

inline void leanclr_get_class_events(LeanclrClass* klass, const LeanclrEventInfo*& events, size_t& count, LeanclrException** out_exception)
{
    leanclr_get_class_events(klass, &events, &count, out_exception);
}
#endif
