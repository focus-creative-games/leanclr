#include "mono_btls.h"

#include "interp/eval_stack_op.h"
#include "vm/internal_calls.h"
#include "vm/pinvoke.h"

#if defined(LEANCLR_ENABLE_MONO_BTLS)
#include <array>
#include <cstdio>
#include <cstring>
#include <ffi.h>
#include "bcl/mono/managed_layouts.h"
#include "gc/gc_roots.h"
#include "metadata/metadata_name.h"
#include "metadata/module_def.h"
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/method.h"
#include "vm/object.h"
#include "vm/rt_array.h"
#include "vm/runtime.h"
#include "vm/rt_exception.h"
#include "vmutils/safehandle.h"
#include "host/services.h"
#include "utils/scope_guard.h"
#include "utils/string_builder.h"
#if LEANCLR_PLATFORM_WIN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef interface
#undef min
#undef max
#else
#include <dlfcn.h>
#endif
#endif

namespace leanclr::mono
{
namespace
{
#if defined(LEANCLR_ENABLE_MONO_BTLS)
using interp::RtStackObject;
enum class Arg
{
    Void,
    I16,
    U16,
    I32,
    U32,
    I64,
    U64,
    Pointer,
    Bytes,
    Password
};

static ffi_type* native_type(Arg type)
{
    switch (type)
    {
    case Arg::Void:
        return &ffi_type_void;
    case Arg::I16:
        return &ffi_type_sint16;
    case Arg::U16:
        return &ffi_type_uint16;
    case Arg::I32:
        return &ffi_type_sint32;
    case Arg::U32:
        return &ffi_type_uint32;
    case Arg::I64:
        return &ffi_type_sint64;
    case Arg::U64:
        return &ffi_type_uint64;
    default:
        return &ffi_type_pointer;
    }
}

constexpr size_t max_args = 8;

struct Import
{
    const char* symbol;
    const char* signature;
    Arg return_kind;
    size_t argument_count;
    Arg argument_kinds[max_args];
    ffi_cif cif{};
    ffi_type* argument_types[max_args]{};
    ffi_type* result_type = nullptr;
    vm::PInvokeFunction function = nullptr;
};

Import imports[] = {
#include "mono_btls_imports.inc"
};

static bool available;

#if LEANCLR_PLATFORM_WIN
using Library = HMODULE;

static Library open_library(const char* path)
{
    // An explicit absolute path prevents searching the app directory for
    // the primary library. Dependencies are resolved beside it or in System32.
    if (!path || !path[0] || path[1] != ':' || (path[2] != '/' && path[2] != '\\'))
        return nullptr;
    wchar_t wide[32768];
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide, static_cast<int>(std::size(wide))))
        return nullptr;
    return LoadLibraryExW(wide, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}

static vm::PInvokeFunction find_symbol(Library library, const char* name)
{
    return reinterpret_cast<vm::PInvokeFunction>(GetProcAddress(library, name));
}

static void close_library(Library library)
{
    FreeLibrary(library);
}
#else
using Library = void*;

static Library open_library(const char* path)
{
    return path && path[0] == '/' ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : nullptr;
}

static vm::PInvokeFunction find_symbol(Library library, const char* name)
{
    return reinterpret_cast<vm::PInvokeFunction>(dlsym(library, name));
}

static void close_library(Library library)
{
    dlclose(library);
}
#endif

static const Import* lookup(const char* symbol)
{
    size_t low = 0;
    size_t high = std::size(imports);
    while (low < high)
    {
        size_t middle = low + (high - low) / 2;
        const int order = std::strcmp(symbol, imports[middle].symbol);
        if (order == 0)
            return &imports[middle];
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return nullptr;
}

static RtResultVoid invoke_btls(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const RtStackObject* args, RtStackObject* ret) noexcept
{
    const auto* entry = lookup(method->name);
    if (!entry || method->parameter_count != entry->argument_count)
        RET_ERR(RtErr::NotSupported);
    std::array<RtStackObject, max_args> abi_args{};
    std::array<void*, max_args> arg_values{};
    vm::RtObject* password = nullptr;
    bool borrowed = false;
    const metadata::RtMethodInfo* release = nullptr;
    auto release_handle = utils::make_scope_exit(
        [&]
        {
            if (borrowed)
            {
                RtStackObject object_argument{};
                object_argument.obj = password;
                auto result = vm::Runtime::invoke_stackobject_arguments_without_run_cctor(release, &object_argument, nullptr);
                if (result.is_err())
                    host::Services::log(host::LogLevel::Error, "Mono BTLS SafePasswordHandle release failed");
            }
        });
    for (size_t i = 0; i < entry->argument_count; ++i)
    {
        auto& slot = abi_args[i];
        arg_values[i] = &slot;
        switch (entry->argument_kinds[i])
        {
        case Arg::I16:
            slot.i16 = static_cast<int16_t>(args[i].i32);
            break;
        case Arg::U16:
            slot.u16 = static_cast<uint16_t>(args[i].u32);
            break;
        case Arg::I32:
            slot.i32 = args[i].i32;
            break;
        case Arg::U32:
            slot.u32 = args[i].u32;
            break;
        case Arg::I64:
            slot.i64 = args[i].i64;
            break;
        case Arg::U64:
            slot.u64 = args[i].u64;
            break;
        case Arg::Pointer:
            slot.ptr = args[i].ptr;
            break;
        case Arg::Bytes:
        {
            auto* array = static_cast<vm::RtArray*>(args[i].obj);
            const int32_t length = args[i + 1].i32;
            if (length < 0 || (array ? length > array->length : length != 0))
                RET_ERR(RtErr::Argument);
            slot.ptr = array ? vm::Array::get_array_data_start_as_ptr_void(array) : nullptr;
            break;
        }
        case Arg::Password:
        {
            password = args[i].obj;
            if (!password)
                break;
            const auto* addref = vm::Class::get_method_for_name(password->klass, "DangerousAddRef", 1, true);
            release = vm::Class::get_method_for_name(password->klass, "DangerousRelease", 0, true);
            if (!addref || !release)
                RET_ERR(RtErr::NotSupported);
            RtStackObject input[2]{};
            input[0].obj = password;
            input[1].ptr = &borrowed;
            RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_without_run_cctor(addref, input, nullptr));
            slot.ptr = reinterpret_cast<void*>(vmutils::SafeHandle::get_handle(password));
            break;
        }
        case Arg::Void:
            RET_ERR(RtErr::ExecutionEngine);
        }
    }

    // Keep the VM attached through managed BIO and verification callbacks.
    // Their stream I/O leaves execution where the underlying sockets wait.
    union ReturnStorage
    {
        ffi_arg word;
        ffi_sarg signed_word;
        int64_t wide;
        uint64_t unsigned_wide;
        void* pointer;
    } result{};

    ffi_call(const_cast<ffi_cif*>(&entry->cif), entry->function, &result, arg_values.data());
    switch (entry->return_kind)
    {
    case Arg::I16:
        ret->i32 = static_cast<int16_t>(result.signed_word);
        break;
    case Arg::U16:
        ret->u32 = static_cast<uint16_t>(result.word);
        break;
    case Arg::I32:
        ret->i32 = static_cast<int32_t>(result.signed_word);
        break;
    case Arg::U32:
        ret->u32 = static_cast<uint32_t>(result.word);
        break;
    case Arg::I64:
        ret->i64 = result.wide;
        break;
    case Arg::U64:
        ret->u64 = result.unsigned_wide;
        break;
    case Arg::Pointer:
        ret->ptr = result.pointer;
        break;
    default:
        break;
    }
    RET_VOID_OK();
}

static RtResultVoid add_trust_collection(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const RtStackObject* args,
                                         RtStackObject*) noexcept
{
    if (!args[0].obj)
        RET_ERR(RtErr::NullReference);

    const auto* add_lookup = vm::Class::get_method_for_name(method->parent, "AddLookup", 1, false);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, collection_class,
                                            method->parent->image->get_class_by_name("Mono.Btls.MonoBtlsX509LookupMonoCollection", false, true));
    RET_ERR_ON_FAIL(vm::Class::initialize_all(collection_class));
    const auto* constructor = vm::Class::get_method_for_name(collection_class, ".ctor", 2, false);
    const auto* dispose = vm::Class::get_method_for_name(collection_class, "Dispose", 0, true);
    if (!args[1].obj)
        RET_ERR(RtErr::ArgumentNull);
    if (!add_lookup || !constructor || !dispose)
        RET_ERR(RtErr::NotSupported);

    // AddLookup records the result in the store's owning dictionary. The
    // stock AddCollection leaves the lookup and its GCHandle callback cycle
    // outside this dictionary, so disposing the store cannot release them.
    constexpr int32_t managed_lookup = 3;
    RtStackObject lookup_args[2]{}, lookup{};
    lookup_args[0] = args[0];
    lookup_args[1].i32 = managed_lookup;
    RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_without_run_cctor(add_lookup, lookup_args, &lookup));
    if (!lookup.obj)
        RET_ERR(RtErr::InvalidOperation);
    const auto* add_mono = vm::Class::get_method_for_name(lookup.obj->klass, "AddMono", 1, false);
    if (!add_mono)
        RET_ERR(RtErr::NotSupported);

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtObject*, collection, LEANCLR_NEWOBJ_INTERNAL(collection_class, "MonoBtlsX509Store.AddCollection"));
    RtStackObject init_args[] = {RtStackObject{}, args[1], args[2]};
    init_args[0].obj = collection;
    RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_without_run_cctor(constructor, init_args, nullptr));
    RtStackObject add_args[] = {lookup, init_args[0]};
    auto result = vm::Runtime::invoke_stackobject_arguments_without_run_cctor(add_mono, add_args, nullptr);
    if (result.is_err())
    {
        vm::RtObject* original = vm::Exception::get_current_exception();
        gc::GcRoots::register_slot(&original);
        (void)vm::Runtime::invoke_stackobject_arguments_without_run_cctor(dispose, init_args, nullptr);
        vm::Exception::set_current_exception(static_cast<vm::RtException*>(original));
        gc::GcRoots::unregister_slot(&original);
    }
    return result;
}

static RtResultVoid get_subject_name_hash(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const RtStackObject* args,
                                          RtStackObject* ret) noexcept
{
    if (!args[0].obj)
        RET_ERR(RtErr::NullReference);
    const auto* check = vm::Class::get_method_for_name(method->parent, "CheckThrow", 0, true);
    const auto* handle_getter = vm::Class::get_method_for_name(method->parent, "get_Handle", 0, false);
    if (!check || !handle_getter)
        RET_ERR(RtErr::NotSupported);

    RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_without_run_cctor(check, args, nullptr));
    RtStackObject handle{};
    RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_without_run_cctor(handle_getter, args, &handle));
    if (!handle.obj)
        RET_ERR(RtErr::InvalidOperation);

    using CopyName = void*(LEANCLR_PINVOKE_CALL_CDECL*)(void*);
    using HashName = int64_t(LEANCLR_PINVOKE_CALL_CDECL*)(void*);
    using FreeName = void(LEANCLR_PINVOKE_CALL_CDECL*)(void*);
    const auto copy = reinterpret_cast<CopyName>(lookup("mono_btls_x509_get_subject_name")->function);
    const auto hash = reinterpret_cast<HashName>(lookup("mono_btls_x509_name_hash")->function);
    const auto free = reinterpret_cast<FreeName>(lookup("mono_btls_x509_name_free")->function);
    void* name = copy(reinterpret_cast<void*>(vmutils::SafeHandle::get_handle(handle.obj)));
    if (!name)
        RET_ERR(RtErr::OutOfMemory);
    // The native accessor returns an owned copy. Mono's managed accessor
    // wraps it in a non-owning handle on the trust-anchor lookup path.
    ret->i64 = hash(name);
    free(name);
    RET_VOID_OK();
}

#endif

static RtResultVoid btls_available(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject*,
                                   interp::RtStackObject* ret) noexcept
{
    ret->i32 = btls_is_available();
    RET_VOID_OK();
}
} // namespace

bool btls_is_available()
{
#if defined(LEANCLR_ENABLE_MONO_BTLS)
    return available;
#else
    return false;
#endif
}

void register_btls_imports()
{
    vm::InternalCalls::register_internal_call("Mono.Net.Security.MonoTlsProviderFactory::IsBtlsSupported()", nullptr, btls_available);
#if defined(LEANCLR_ENABLE_MONO_BTLS)
    const char* path = nullptr;
    if (host::Services::query_string(host::StringQuery::EnvironmentVariable, "LEANCLR_MONO_BTLS_LIBRARY", &path) || !path || !*path)
        return;
    auto library = open_library(path);
    if (!library)
    {
        host::Services::log(host::LogLevel::Error, "Failed to load configured Mono BTLS library");
        return;
    }
    for (auto& entry : imports)
    {
        entry.function = find_symbol(library, entry.symbol);
        for (size_t i = 0; i < entry.argument_count; ++i)
            entry.argument_types[i] = native_type(entry.argument_kinds[i]);
        entry.result_type = native_type(entry.return_kind);
        if (!entry.function ||
            ffi_prep_cif(&entry.cif, FFI_DEFAULT_ABI, static_cast<unsigned>(entry.argument_count), entry.result_type, entry.argument_types) != FFI_OK)
        {
            host::Services::logf(host::LogLevel::Error, "Incompatible Mono BTLS library at symbol %s", entry.symbol);
            close_library(library);
            return;
        }
    }
    // Keep the library resident for the lifetime of the VM. SafeHandle
    // finalizers and TLS callbacks may still run during shutdown.
    for (const auto& entry : imports)
        if (!vm::PInvokes::get_pinvoke(entry.signature))
            vm::PInvokes::register_pinvoke(entry.signature, entry.function, invoke_btls);
    vm::InternalCalls::register_internal_call("Mono.Btls.MonoBtlsX509::GetSubjectNameHash()", nullptr, get_subject_name_hash);
    vm::InternalCalls::register_internal_call(
        "Mono.Btls.MonoBtlsX509Store::AddCollection(System.Security.Cryptography.X509Certificates.X509CertificateCollection,Mono.Btls.MonoBtlsX509TrustKind)",
        nullptr, add_trust_collection);
    available = true;
#endif
}
} // namespace leanclr::mono
