#define AOI_UNITY_INCLUDE_UVM
#include "unity.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include "modules/unity_mscorlib.h"

namespace System
{
    extern void HandleMetadataRequests(); // unity_mscorlib.cpp
}

namespace Aoi::Unity
{
    bool g_ICallsReturnHandle = false;
    Aoi::LogFile* g_Logger = nullptr;

    static std::atomic<Handle>  s_UvmHandle{ 0 };
    static std::atomic<Backend> s_Backend{ Backend::Unknown };

    bool IsUnityProcess()
    {
        if (::GetModuleHandleW(L"UnityPlayer.dll") != nullptr)
            return true;
        return GetUvmHandle() != 0;
    }

    Handle GetUvmHandle()
    {
        Handle handle = s_UvmHandle.load(std::memory_order_acquire);
        if (handle != 0)
            return handle;

        // Fast-path standard Unity VM module names before taking a Toolhelp32 snapshot.
        static constexpr const wchar_t* kIl2CppModules[] =
        {
            L"GameAssembly.dll",
        };
        for (const wchar_t* modName : kIl2CppModules)
        {
            if (HMODULE mod = ::GetModuleHandleW(modName))
            {
                if (::GetProcAddress(mod, "il2cpp_init") != nullptr)
                {
                    s_Backend.store(Backend::Il2Cpp, std::memory_order_release);
                    handle = reinterpret_cast<Handle>(mod);
                    s_UvmHandle.store(handle, std::memory_order_release);
                    return handle;
                }
            }
        }

        static constexpr const wchar_t* kMonoModules[] =
        {
            L"mono-2.0-bdwgc.dll",
            L"mono-2.0-sgen.dll",
            L"mono.dll",
        };
        for (const wchar_t* modName : kMonoModules)
        {
            if (HMODULE mod = ::GetModuleHandleW(modName))
            {
                if (::GetProcAddress(mod, "mono_init") != nullptr)
                {
                    s_Backend.store(Backend::Mono, std::memory_order_release);
                    handle = reinterpret_cast<Handle>(mod);
                    s_UvmHandle.store(handle, std::memory_order_release);
                    return handle;
                }
            }
        }

        HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, ::GetCurrentProcessId());
        if (hSnapshot == INVALID_HANDLE_VALUE)
            return 0;

        MODULEENTRY32W me = { .dwSize = sizeof(MODULEENTRY32W) };
        if (::Module32FirstW(hSnapshot, &me))
        {
            do
            {
                if (me.hModule == nullptr)
                    continue;

                if (::GetProcAddress(me.hModule, "mono_init") != nullptr)
                {
                    s_Backend.store(Backend::Mono, std::memory_order_release);
                    handle = reinterpret_cast<Handle>(me.hModule);
                    s_UvmHandle.store(handle, std::memory_order_release);
                    break;
                }
                if (::GetProcAddress(me.hModule, "il2cpp_init") != nullptr)
                {
                    s_Backend.store(Backend::Il2Cpp, std::memory_order_release);
                    handle = reinterpret_cast<Handle>(me.hModule);
                    s_UvmHandle.store(handle, std::memory_order_release);
                    break;
                }
            } while (::Module32NextW(hSnapshot, &me));
        }
        ::CloseHandle(hSnapshot);

        return handle;
    }

    Backend GetBackend()
    {
        Backend backend = s_Backend.load(std::memory_order_acquire);
        if (backend == Backend::Unknown)
        {
            (void)GetUvmHandle();
            backend = s_Backend.load(std::memory_order_acquire);
        }
        return backend;
    }

    bool IsMono()
    {
        return GetBackend() == Backend::Mono;
    }

    bool IsIl2Cpp()
    {
        return GetBackend() == Backend::Il2Cpp;
    }

    Handle AttachThread()
    {
        if (uvm_thread_current() != nullptr)
            return 0;
        return reinterpret_cast<Handle>(uvm_thread_attach(uvm_get_root_domain()));
    }

    void DetachThread(Handle hThread)
    {
        if (hThread != 0)
            uvm_thread_detach(reinterpret_cast<UvmThread*>(hThread));
    }
}

#pragma region UVM

namespace
{
    struct UvmApiTable
    {
        bool IsMono = false;

        // Shared identical-ABI exports
        const char* (*image_get_name)(UvmImage*) = nullptr;
        UvmImage* (*assembly_get_image)(UvmAssembly*) = nullptr;
        UvmImage* (*get_corlib)() = nullptr;
        UvmDomain* (*get_root_domain)() = nullptr;
        UvmDomain* (*domain_get)() = nullptr;
        UvmThread* (*thread_current)() = nullptr;
        void (*free_mem)(void*) = nullptr;
        UvmThread* (*thread_attach)(UvmDomain*) = nullptr;
        void (*thread_detach)(UvmThread*) = nullptr;
        const char* (*method_get_name)(UvmMethod*) = nullptr;
        UvmClass* (*class_from_name)(UvmImage*, const char*, const char*) = nullptr;
        UvmType* (*class_get_type)(UvmClass*) = nullptr;
        UvmClass* (*object_get_class)(UvmObject*) = nullptr;
        UvmClass* (*type_get_class)(UvmType*) = nullptr;
        UvmImage* (*class_get_image)(UvmClass*) = nullptr;
        char* (*type_get_name)(UvmType*) = nullptr;
        const char* (*class_get_name)(UvmClass*) = nullptr;
        const char* (*class_get_namespace)(UvmClass*) = nullptr;
        UvmField* (*class_get_field_from_name)(UvmClass*, const char*) = nullptr;
        uint32_t (*field_get_flags)(UvmField*) = nullptr;
        const char* (*field_get_name)(UvmField*) = nullptr;
        UvmClass* (*field_get_parent)(UvmField*) = nullptr;
        UvmType* (*field_get_type)(UvmField*) = nullptr;
        UvmMethod* (*class_get_methods)(UvmClass*, void**) = nullptr;
        UvmClass* (*class_get_parent)(UvmClass*) = nullptr;
        UvmMethod* (*object_get_virtual_method)(UvmObject*, UvmMethod*) = nullptr;
        uint32_t (*method_get_flags)(UvmMethod*, uint32_t*) = nullptr;
        UvmClass* (*array_class_get)(UvmClass*, uint32_t) = nullptr;
        UvmObject* (*runtime_invoke)(UvmMethod*, void*, void**, void**) = nullptr;
        UvmClass* (*method_get_class)(UvmMethod*) = nullptr;
        void (*gc_wbarrier_set_field)(const UvmObject*, UvmObject**, UvmObject*) = nullptr;
        void (*gchandle_free)(uint32_t) = nullptr;

        // Mono-specific exports
        void (*mono_assembly_foreach)(void(*)(void*, void*), void*) = nullptr;
        UvmAssembly* (*mono_image_get_assembly)(UvmImage*) = nullptr;
        UvmReflectionAssembly* (*mono_assembly_get_object)(UvmDomain*, UvmAssembly*) = nullptr;
        UvmReflectionType* (*mono_type_get_object)(UvmDomain*, UvmType*) = nullptr;
        UvmType* (*mono_reflection_type_get_type)(UvmReflectionType*) = nullptr;
        uint32_t (*mono_field_get_offset)(UvmField*) = nullptr;
        UvmVTable* (*mono_class_vtable)(UvmDomain*, UvmClass*) = nullptr;
        void* (*mono_vtable_get_static_field_data)(UvmVTable*) = nullptr;
        bool (*mono_runtime_class_init_full)(UvmVTable*, MonoError*) = nullptr;
        void (*mono_runtime_class_init)(UvmVTable*) = nullptr;
        void (*mono_error_cleanup)(MonoError*) = nullptr;
        UvmException* (*mono_error_convert_to_exception)(MonoError*) = nullptr;
        void (*mono_field_static_get_value)(UvmVTable*, UvmField*, void*) = nullptr;
        int (*mono_class_is_assignable_from)(UvmClass*, UvmClass*) = nullptr;
        UvmMethodSignature* (*mono_method_signature)(UvmMethod*) = nullptr;
        UvmType* (*mono_signature_get_return_type)(UvmMethodSignature*) = nullptr;
        uint32_t (*mono_signature_get_param_count)(UvmMethodSignature*) = nullptr;
        UvmType* (*mono_signature_get_params)(UvmMethodSignature*, void**) = nullptr;
        void* (*mono_compile_method)(UvmMethod*) = nullptr;
        void* (*mono_method_get_unmanaged_thunk)(UvmMethod*) = nullptr;
        UvmString* (*mono_string_new_len)(UvmDomain*, const char*, uint32_t) = nullptr;
        UvmString* (*mono_string_new_utf16)(UvmDomain*, const wchar_t*, uint32_t) = nullptr;
        UvmObject* (*mono_object_new)(UvmDomain*, UvmClass*) = nullptr;
        UvmObject* (*mono_value_box)(UvmDomain*, UvmClass*, void*) = nullptr;
        uint32_t (*mono_gchandle_new)(UvmObject*, int32_t) = nullptr;
        void (*mono_runtime_object_init_checked)(UvmObject*, MonoError*) = nullptr;
        void (*mono_runtime_object_init)(UvmObject*) = nullptr;
        void* (*mono_array_new)(UvmDomain*, UvmClass*, size_t) = nullptr;
        int32_t (*mono_class_is_subclass_of)(UvmClass*, UvmClass*, int32_t) = nullptr;
        int32_t (*mono_class_is_valuetype)(UvmClass*) = nullptr;
        void* (*mono_lookup_internal_call)(UvmMethod*) = nullptr;
        UvmReflectionMethod* (*mono_method_get_object)(UvmDomain*, UvmMethod*, UvmClass*) = nullptr;
        UvmReflectionField* (*mono_field_get_object)(UvmDomain*, UvmClass*, UvmField*) = nullptr;

        // IL2CPP-specific exports
        UvmReflectionAssembly* (*il2cpp_assembly_get_object)(UvmAssembly*) = nullptr;
        UvmAssembly** (*il2cpp_domain_get_assemblies)(UvmDomain*, size_t*) = nullptr;
        UvmClass* (*il2cpp_class_get_nested_types)(UvmClass*, void**) = nullptr;
        UvmReflectionType* (*il2cpp_type_get_object)(UvmType*) = nullptr;
        UvmClass* (*il2cpp_class_from_system_type)(UvmReflectionType*) = nullptr;
        size_t (*il2cpp_field_get_offset)(UvmField*) = nullptr;
        void (*il2cpp_runtime_class_init)(UvmClass*) = nullptr;
        void* (*il2cpp_class_get_static_field_data)(UvmClass*) = nullptr;
        void (*il2cpp_field_static_get_value)(UvmField*, void*) = nullptr;
        bool (*il2cpp_class_is_assignable_from)(UvmClass*, UvmClass*) = nullptr;
        UvmType* (*il2cpp_method_get_return_type)(UvmMethod*) = nullptr;
        uint32_t (*il2cpp_method_get_param_count)(UvmMethod*) = nullptr;
        UvmType* (*il2cpp_method_get_param)(UvmMethod*, uint32_t) = nullptr;
        UvmString* (*il2cpp_string_new_len)(const char*, uint32_t) = nullptr;
        UvmString* (*il2cpp_string_new_utf16)(const wchar_t*, uint32_t) = nullptr;
        UvmObject* (*il2cpp_object_new)(UvmClass*) = nullptr;
        UvmObject* (*il2cpp_value_box)(UvmClass*, void*) = nullptr;
        uint32_t (*il2cpp_gchandle_new)(UvmObject*, bool) = nullptr;
        void (*il2cpp_runtime_object_init_exception)(UvmObject*, UvmException**) = nullptr;
        void (*il2cpp_runtime_object_init)(UvmObject*) = nullptr;
        void* (*il2cpp_array_new)(UvmClass*, size_t) = nullptr;
        bool (*il2cpp_class_is_subclass_of)(UvmClass*, UvmClass*, bool) = nullptr;
        bool (*il2cpp_class_is_valuetype)(UvmClass*) = nullptr;
        UvmReflectionMethod* (*il2cpp_method_get_object)(UvmMethod*, UvmClass*) = nullptr;
        UvmReflectionField* (*il2cpp_field_get_object)(UvmField*, UvmClass*) = nullptr;
    };

    INIT_ONCE   g_UvmApiOnce = INIT_ONCE_STATIC_INIT;
    UvmApiTable g_UvmApi{};

    template <typename Fn>
    void ResolveProc(HMODULE mod, const char* name, Fn& out)
    {
        out = reinterpret_cast<Fn>(::GetProcAddress(mod, name));
    }

    template <typename Fn>
    Fn RequireProc(Fn fn, const char* name)
    {
        AOI_ASSERT(fn != nullptr);
        AOI_PANIC(fn != nullptr, Aoi::Unity::g_Logger, L"Missing required Unity runtime export: %hs", name);
        return fn;
    }

    BOOL CALLBACK InitUvmApiOnce(PINIT_ONCE, PVOID, PVOID*)
    {
        HMODULE mod = reinterpret_cast<HMODULE>(Aoi::Unity::GetUvmHandle());
        if (mod == nullptr)
            return FALSE;

        const bool isMono = Aoi::Unity::IsMono();
        g_UvmApi.IsMono = isMono;

        if (isMono)
        {
            ResolveProc(mod, "mono_image_get_name", g_UvmApi.image_get_name);
            ResolveProc(mod, "mono_assembly_get_image", g_UvmApi.assembly_get_image);
            ResolveProc(mod, "mono_get_corlib", g_UvmApi.get_corlib);
            ResolveProc(mod, "mono_get_root_domain", g_UvmApi.get_root_domain);
            ResolveProc(mod, "mono_domain_get", g_UvmApi.domain_get);
            ResolveProc(mod, "mono_thread_current", g_UvmApi.thread_current);
            ResolveProc(mod, "mono_free", g_UvmApi.free_mem);
            if (g_UvmApi.free_mem == nullptr)
                ResolveProc(mod, "g_free", g_UvmApi.free_mem);
            ResolveProc(mod, "mono_thread_attach", g_UvmApi.thread_attach);
            ResolveProc(mod, "mono_thread_detach", g_UvmApi.thread_detach);
            ResolveProc(mod, "mono_method_get_name", g_UvmApi.method_get_name);
            ResolveProc(mod, "mono_class_from_name", g_UvmApi.class_from_name);
            ResolveProc(mod, "mono_class_get_type", g_UvmApi.class_get_type);
            ResolveProc(mod, "mono_object_get_class", g_UvmApi.object_get_class);
            ResolveProc(mod, "mono_class_from_mono_type", g_UvmApi.type_get_class);
            ResolveProc(mod, "mono_class_get_image", g_UvmApi.class_get_image);
            ResolveProc(mod, "mono_type_get_name", g_UvmApi.type_get_name);
            ResolveProc(mod, "mono_class_get_name", g_UvmApi.class_get_name);
            ResolveProc(mod, "mono_class_get_namespace", g_UvmApi.class_get_namespace);
            ResolveProc(mod, "mono_class_get_field_from_name", g_UvmApi.class_get_field_from_name);
            ResolveProc(mod, "mono_field_get_flags", g_UvmApi.field_get_flags);
            ResolveProc(mod, "mono_field_get_name", g_UvmApi.field_get_name);
            ResolveProc(mod, "mono_field_get_parent", g_UvmApi.field_get_parent);
            ResolveProc(mod, "mono_field_get_type", g_UvmApi.field_get_type);
            ResolveProc(mod, "mono_class_get_methods", g_UvmApi.class_get_methods);
            ResolveProc(mod, "mono_class_get_parent", g_UvmApi.class_get_parent);
            ResolveProc(mod, "mono_object_get_virtual_method", g_UvmApi.object_get_virtual_method);
            ResolveProc(mod, "mono_method_get_flags", g_UvmApi.method_get_flags);
            ResolveProc(mod, "mono_array_class_get", g_UvmApi.array_class_get);
            ResolveProc(mod, "mono_runtime_invoke", g_UvmApi.runtime_invoke);
            ResolveProc(mod, "mono_method_get_class", g_UvmApi.method_get_class);
            ResolveProc(mod, "mono_gc_wbarrier_set_field", g_UvmApi.gc_wbarrier_set_field);
            ResolveProc(mod, "mono_gchandle_free", g_UvmApi.gchandle_free);

            ResolveProc(mod, "mono_assembly_foreach", g_UvmApi.mono_assembly_foreach);
            ResolveProc(mod, "mono_image_get_assembly", g_UvmApi.mono_image_get_assembly);
            ResolveProc(mod, "mono_assembly_get_object", g_UvmApi.mono_assembly_get_object);
            ResolveProc(mod, "mono_type_get_object", g_UvmApi.mono_type_get_object);
            ResolveProc(mod, "mono_reflection_type_get_type", g_UvmApi.mono_reflection_type_get_type);
            ResolveProc(mod, "mono_field_get_offset", g_UvmApi.mono_field_get_offset);
            ResolveProc(mod, "mono_class_vtable", g_UvmApi.mono_class_vtable);
            ResolveProc(mod, "mono_vtable_get_static_field_data", g_UvmApi.mono_vtable_get_static_field_data);
            ResolveProc(mod, "mono_runtime_class_init_full", g_UvmApi.mono_runtime_class_init_full);
            ResolveProc(mod, "mono_runtime_class_init", g_UvmApi.mono_runtime_class_init);
            ResolveProc(mod, "mono_error_cleanup", g_UvmApi.mono_error_cleanup);
            ResolveProc(mod, "mono_error_convert_to_exception", g_UvmApi.mono_error_convert_to_exception);
            ResolveProc(mod, "mono_field_static_get_value", g_UvmApi.mono_field_static_get_value);
            ResolveProc(mod, "mono_class_is_assignable_from", g_UvmApi.mono_class_is_assignable_from);
            ResolveProc(mod, "mono_method_signature", g_UvmApi.mono_method_signature);
            ResolveProc(mod, "mono_signature_get_return_type", g_UvmApi.mono_signature_get_return_type);
            ResolveProc(mod, "mono_signature_get_param_count", g_UvmApi.mono_signature_get_param_count);
            ResolveProc(mod, "mono_signature_get_params", g_UvmApi.mono_signature_get_params);
            ResolveProc(mod, "mono_compile_method", g_UvmApi.mono_compile_method);
            ResolveProc(mod, "mono_method_get_unmanaged_thunk", g_UvmApi.mono_method_get_unmanaged_thunk);
            ResolveProc(mod, "mono_string_new_len", g_UvmApi.mono_string_new_len);
            ResolveProc(mod, "mono_string_new_utf16", g_UvmApi.mono_string_new_utf16);
            ResolveProc(mod, "mono_object_new", g_UvmApi.mono_object_new);
            ResolveProc(mod, "mono_value_box", g_UvmApi.mono_value_box);
            ResolveProc(mod, "mono_gchandle_new", g_UvmApi.mono_gchandle_new);
            ResolveProc(mod, "mono_runtime_object_init_checked", g_UvmApi.mono_runtime_object_init_checked);
            ResolveProc(mod, "mono_runtime_object_init", g_UvmApi.mono_runtime_object_init);
            ResolveProc(mod, "mono_array_new", g_UvmApi.mono_array_new);
            ResolveProc(mod, "mono_class_is_subclass_of", g_UvmApi.mono_class_is_subclass_of);
            ResolveProc(mod, "mono_class_is_valuetype", g_UvmApi.mono_class_is_valuetype);
            ResolveProc(mod, "mono_lookup_internal_call", g_UvmApi.mono_lookup_internal_call);
            ResolveProc(mod, "mono_method_get_object", g_UvmApi.mono_method_get_object);
            ResolveProc(mod, "mono_field_get_object", g_UvmApi.mono_field_get_object);
        }
        else
        {
            ResolveProc(mod, "il2cpp_image_get_name", g_UvmApi.image_get_name);
            ResolveProc(mod, "il2cpp_assembly_get_image", g_UvmApi.assembly_get_image);
            ResolveProc(mod, "il2cpp_get_corlib", g_UvmApi.get_corlib);
            ResolveProc(mod, "il2cpp_domain_get", g_UvmApi.get_root_domain);
            g_UvmApi.domain_get = g_UvmApi.get_root_domain;
            ResolveProc(mod, "il2cpp_thread_current", g_UvmApi.thread_current);
            ResolveProc(mod, "il2cpp_free", g_UvmApi.free_mem);
            ResolveProc(mod, "il2cpp_thread_attach", g_UvmApi.thread_attach);
            ResolveProc(mod, "il2cpp_thread_detach", g_UvmApi.thread_detach);
            ResolveProc(mod, "il2cpp_method_get_name", g_UvmApi.method_get_name);
            ResolveProc(mod, "il2cpp_class_from_name", g_UvmApi.class_from_name);
            ResolveProc(mod, "il2cpp_class_get_type", g_UvmApi.class_get_type);
            ResolveProc(mod, "il2cpp_object_get_class", g_UvmApi.object_get_class);
            ResolveProc(mod, "il2cpp_class_from_il2cpp_type", g_UvmApi.type_get_class);
            if (g_UvmApi.type_get_class == nullptr)
                ResolveProc(mod, "il2cpp_type_get_class_or_element_class", g_UvmApi.type_get_class);
            ResolveProc(mod, "il2cpp_class_get_image", g_UvmApi.class_get_image);
            ResolveProc(mod, "il2cpp_type_get_name", g_UvmApi.type_get_name);
            ResolveProc(mod, "il2cpp_class_get_name", g_UvmApi.class_get_name);
            ResolveProc(mod, "il2cpp_class_get_namespace", g_UvmApi.class_get_namespace);
            ResolveProc(mod, "il2cpp_class_get_field_from_name", g_UvmApi.class_get_field_from_name);
            ResolveProc(mod, "il2cpp_field_get_flags", g_UvmApi.field_get_flags);
            ResolveProc(mod, "il2cpp_field_get_name", g_UvmApi.field_get_name);
            ResolveProc(mod, "il2cpp_field_get_parent", g_UvmApi.field_get_parent);
            ResolveProc(mod, "il2cpp_field_get_type", g_UvmApi.field_get_type);
            ResolveProc(mod, "il2cpp_class_get_methods", g_UvmApi.class_get_methods);
            ResolveProc(mod, "il2cpp_class_get_parent", g_UvmApi.class_get_parent);
            ResolveProc(mod, "il2cpp_object_get_virtual_method", g_UvmApi.object_get_virtual_method);
            ResolveProc(mod, "il2cpp_method_get_flags", g_UvmApi.method_get_flags);
            ResolveProc(mod, "il2cpp_array_class_get", g_UvmApi.array_class_get);
            ResolveProc(mod, "il2cpp_runtime_invoke", g_UvmApi.runtime_invoke);
            ResolveProc(mod, "il2cpp_method_get_declaring_type", g_UvmApi.method_get_class);
            ResolveProc(mod, "il2cpp_gc_wbarrier_set_field", g_UvmApi.gc_wbarrier_set_field);
            ResolveProc(mod, "il2cpp_gchandle_free", g_UvmApi.gchandle_free);

            ResolveProc(mod, "il2cpp_assembly_get_object", g_UvmApi.il2cpp_assembly_get_object);
            ResolveProc(mod, "il2cpp_domain_get_assemblies", g_UvmApi.il2cpp_domain_get_assemblies);
            ResolveProc(mod, "il2cpp_class_get_nested_types", g_UvmApi.il2cpp_class_get_nested_types);
            ResolveProc(mod, "il2cpp_type_get_object", g_UvmApi.il2cpp_type_get_object);
            ResolveProc(mod, "il2cpp_class_from_system_type", g_UvmApi.il2cpp_class_from_system_type);
            ResolveProc(mod, "il2cpp_field_get_offset", g_UvmApi.il2cpp_field_get_offset);
            ResolveProc(mod, "il2cpp_runtime_class_init", g_UvmApi.il2cpp_runtime_class_init);
            ResolveProc(mod, "il2cpp_class_get_static_field_data", g_UvmApi.il2cpp_class_get_static_field_data);
            ResolveProc(mod, "il2cpp_field_static_get_value", g_UvmApi.il2cpp_field_static_get_value);
            ResolveProc(mod, "il2cpp_class_is_assignable_from", g_UvmApi.il2cpp_class_is_assignable_from);
            ResolveProc(mod, "il2cpp_method_get_return_type", g_UvmApi.il2cpp_method_get_return_type);
            ResolveProc(mod, "il2cpp_method_get_param_count", g_UvmApi.il2cpp_method_get_param_count);
            ResolveProc(mod, "il2cpp_method_get_param", g_UvmApi.il2cpp_method_get_param);
            ResolveProc(mod, "il2cpp_string_new_len", g_UvmApi.il2cpp_string_new_len);
            ResolveProc(mod, "il2cpp_string_new_utf16", g_UvmApi.il2cpp_string_new_utf16);
            ResolveProc(mod, "il2cpp_object_new", g_UvmApi.il2cpp_object_new);
            ResolveProc(mod, "il2cpp_value_box", g_UvmApi.il2cpp_value_box);
            ResolveProc(mod, "il2cpp_gchandle_new", g_UvmApi.il2cpp_gchandle_new);
            ResolveProc(mod, "il2cpp_runtime_object_init_exception", g_UvmApi.il2cpp_runtime_object_init_exception);
            ResolveProc(mod, "il2cpp_runtime_object_init", g_UvmApi.il2cpp_runtime_object_init);
            ResolveProc(mod, "il2cpp_array_new", g_UvmApi.il2cpp_array_new);
            ResolveProc(mod, "il2cpp_class_is_subclass_of", g_UvmApi.il2cpp_class_is_subclass_of);
            ResolveProc(mod, "il2cpp_class_is_valuetype", g_UvmApi.il2cpp_class_is_valuetype);
            ResolveProc(mod, "il2cpp_method_get_object", g_UvmApi.il2cpp_method_get_object);
            ResolveProc(mod, "il2cpp_field_get_object", g_UvmApi.il2cpp_field_get_object);
        }

        return TRUE;
    }

    const UvmApiTable& Api()
    {
        ::InitOnceExecuteOnce(&g_UvmApiOnce, InitUvmApiOnce, nullptr, nullptr);
        return g_UvmApi;
    }

    bool GetInternalCallsReturnHandles()
    {
        const auto& api = Api();
        if (!api.IsMono)
            return false;

        UvmClass* appDomainClass = uvm_appdomain_get_class();
        if (appDomainClass == nullptr)
            return false;

        UvmMethod* method = uvm_class_get_method_from_name(appDomainClass, "getRootDomain", {});
        if (method == nullptr)
            return false;

        using Func = void*(*)(MonoError*);
        Func icall = reinterpret_cast<Func>(uvm_lookup_internal_call(method));
        if (icall == nullptr)
            return false;

        MonoError err{};
        void* raw = icall(&err);
        if (err.ErrorCode != 0 && api.mono_error_cleanup != nullptr)
            api.mono_error_cleanup(&err);
        if (raw == nullptr)
            return false;

        // Safe offset-0 vtable check (avoids reading past a 1-slot Mono HandleStack entry).
        UvmVTable* expectedVtable = uvm_class_vtable(uvm_get_root_domain(), appDomainClass);
        if (*reinterpret_cast<void**>(raw) == expectedVtable)
            return false;

        void* deref = *reinterpret_cast<void**>(raw);
        return deref != nullptr && *reinterpret_cast<void**>(deref) == expectedVtable;
    }

    size_t StripDllSuffixLen(const char* name)
    {
        size_t len = strlen(name);
        if (len >= 4 && _stricmp(name + len - 4, ".dll") == 0)
            len -= 4;
        return len;
    }

    bool AssemblyNameMatches(const char* imageName, const char* target)
    {
        if (imageName == nullptr || target == nullptr)
            return false;

        const size_t imgLen = StripDllSuffixLen(imageName);
        const size_t targetLen = StripDllSuffixLen(target);
        return imgLen == targetLen && _strnicmp(imageName, target, imgLen) == 0;
    }

    void AppendAndFreeTypeName(UvmType* type, Aoi::StringBuilder<512>& sb)
    {
        if (type == nullptr)
            return;
        if (char* name = uvm_type_get_name(type))
        {
            sb.Append(name);
            uvm_free(name);
        }
    }
}

namespace Aoi::Unity
{
    void Initialize(LogFile* logFile)
    {
        g_Logger = logFile;
        AOI_PANIC(GetUvmHandle() != 0, g_Logger, L"Unity runtime module not found");

        (void)Api();

        if (logFile != nullptr)
            Aoi::LogDebug(*logFile, L"Initializing predefined data...");

        const bool alreadyAttached = (uvm_thread_current() != nullptr);
        UvmThread* thread = alreadyAttached ? nullptr : uvm_thread_attach(uvm_get_root_domain());
        struct ThreadDetachGuard
        {
            UvmThread* Thread;
            ~ThreadDetachGuard() { if (Thread != nullptr) uvm_thread_detach(Thread); }
        } detachGuard{ thread };

        g_ICallsReturnHandle = GetInternalCallsReturnHandles();
        System::HandleMetadataRequests();
    }
}

void uvm_assembly_foreach(void(*func)(void*, void*), void* data)
{
    const auto& api = Api();
    if (api.IsMono)
        RequireProc(api.mono_assembly_foreach, "mono_assembly_foreach")(func, data);
    else
        AOI_ASSERT(false);
}

const char* uvm_image_get_name(UvmImage* image)
{
    return RequireProc(Api().image_get_name, "uvm_image_get_name")(image);
}

UvmImage* uvm_assembly_get_image(UvmAssembly* assembly)
{
    return RequireProc(Api().assembly_get_image, "uvm_assembly_get_image")(assembly);
}

UvmAssembly* uvm_image_get_assembly(UvmImage* image)
{
    if (image == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_image_get_assembly, "mono_image_get_assembly")(image);

    // IL2CPP has no standard il2cpp_image_get_assembly export; resolve by scanning the domain's assemblies.
    size_t count = 0;
    UvmAssembly** assemblies = uvm_domain_get_assemblies(uvm_domain_get(), &count);
    if (assemblies == nullptr)
        return nullptr;

    for (size_t i = 0; i < count; ++i)
    {
        if (assemblies[i] != nullptr && uvm_assembly_get_image(assemblies[i]) == image)
            return assemblies[i];
    }
    return nullptr;
}

UvmReflectionAssembly* uvm_assembly_get_object(UvmAssembly* assembly)
{
    if (assembly == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_assembly_get_object, "mono_assembly_get_object")(uvm_domain_get(), assembly);

    return api.il2cpp_assembly_get_object != nullptr ? api.il2cpp_assembly_get_object(assembly) : nullptr;
}

UvmAssembly** uvm_domain_get_assemblies(UvmDomain* domain, size_t* size)
{
    const auto& api = Api();
    if (api.IsMono)
    {
        AOI_ASSERT(false);
        return nullptr;
    }
    return RequireProc(api.il2cpp_domain_get_assemblies, "il2cpp_domain_get_assemblies")(domain, size);
}

const char* uvm_assembly_get_name(UvmAssembly* uvmAssembly)
{
    if (uvmAssembly == nullptr)
        return nullptr;
    UvmImage* img = uvm_assembly_get_image(uvmAssembly);
    return img != nullptr ? uvm_image_get_name(img) : nullptr;
}

UvmAssembly* uvm_assembly_find(const char* name)
{
    if (name == nullptr)
        return nullptr;

    if (Api().IsMono)
    {
        struct FindCtx
        {
            const char* Name;
            UvmAssembly* Result;
        } ctx{ name, nullptr };

        uvm_assembly_foreach([](void* assemblyPtr, void* userData)
        {
            auto* c = static_cast<FindCtx*>(userData);
            if (c->Result != nullptr)
                return;
            auto* assembly = static_cast<UvmAssembly*>(assemblyPtr);
            if (AssemblyNameMatches(uvm_assembly_get_name(assembly), c->Name))
                c->Result = assembly;
        }, &ctx);

        return ctx.Result;
    }

    size_t count = 0;
    UvmAssembly** assemblies = uvm_domain_get_assemblies(uvm_domain_get(), &count);
    if (assemblies == nullptr)
        return nullptr;

    for (size_t i = 0; i < count; ++i)
    {
        if (assemblies[i] != nullptr && AssemblyNameMatches(uvm_assembly_get_name(assemblies[i]), name))
            return assemblies[i];
    }
    return nullptr;
}

UvmImage* uvm_get_corlib()
{
    return RequireProc(Api().get_corlib, "uvm_get_corlib")();
}

UvmDomain* uvm_get_root_domain()
{
    return RequireProc(Api().get_root_domain, "uvm_get_root_domain")();
}

UvmDomain* uvm_domain_get()
{
    const auto& api = Api();
    UvmDomain* domain = RequireProc(api.domain_get, "uvm_domain_get")();
    return (domain != nullptr || !api.IsMono) ? domain : uvm_get_root_domain();
}

UvmThread* uvm_thread_current()
{
    const auto& api = Api();
    return api.thread_current != nullptr ? api.thread_current() : nullptr;
}

void uvm_free(void* ptr)
{
    if (ptr == nullptr)
        return;

    const auto& api = Api();
    if (api.free_mem != nullptr)
        api.free_mem(ptr);
}

UvmThread* uvm_thread_attach(UvmDomain* domain)
{
    return RequireProc(Api().thread_attach, "uvm_thread_attach")(domain);
}

void uvm_thread_detach(UvmThread* thread)
{
    RequireProc(Api().thread_detach, "uvm_thread_detach")(thread);
}

const char* uvm_method_get_name(UvmMethod* method)
{
    return RequireProc(Api().method_get_name, "uvm_method_get_name")(method);
}

UvmClass* uvm_class_from_name(UvmImage* image, const char* namespaze, const char* name)
{
    if (image == nullptr || name == nullptr)
        return nullptr;
    if (namespaze == nullptr)
        namespaze = "";

    const auto& api = Api();
    auto fromName = RequireProc(api.class_from_name, "uvm_class_from_name");
    if (api.IsMono)
        return fromName(image, namespaze, name);

    const char* slash = strchr(name, '/');
    if (slash == nullptr)
        return fromName(image, namespaze, name);

    Aoi::StringBuilder<256> outerName;
    outerName.Append(Aoi::StringView(name, static_cast<size_t>(slash - name)));
    UvmClass* current = fromName(image, namespaze, outerName.CStr());
    if (current == nullptr || api.il2cpp_class_get_nested_types == nullptr)
        return nullptr;

    const char* segStart = slash + 1;
    while (*segStart != '\0' && current != nullptr)
    {
        const char* nextSlash = strchr(segStart, '/');
        const size_t segLen = nextSlash != nullptr ? static_cast<size_t>(nextSlash - segStart) : strlen(segStart);
        const Aoi::StringView targetSeg(segStart, segLen);

        void* iter = nullptr;
        UvmClass* found = nullptr;
        while (UvmClass* nested = api.il2cpp_class_get_nested_types(current, &iter))
        {
            const char* nestedName = uvm_class_get_name(nested);
            if (nestedName != nullptr && targetSeg == nestedName)
            {
                found = nested;
                break;
            }
        }
        current = found;
        if (nextSlash == nullptr)
            break;
        segStart = nextSlash + 1;
    }
    return current;
}

UvmType* uvm_class_get_type(UvmClass* klass)
{
    return RequireProc(Api().class_get_type, "uvm_class_get_type")(klass);
}

UvmClass* uvm_object_get_class(UvmObject* obj)
{
    return RequireProc(Api().object_get_class, "uvm_object_get_class")(obj);
}

UvmReflectionType* uvm_type_get_object(UvmType* type)
{
    if (type == nullptr)
        return nullptr;

    static SRWLOCK s_Lock = SRWLOCK_INIT;
    static Aoi::HashMap<UvmType*, UvmReflectionType*> s_Cache;

    ::AcquireSRWLockShared(&s_Lock);
    if (UvmReflectionType** existing = s_Cache.Get(type); existing != nullptr && *existing != nullptr)
    {
        UvmReflectionType* result = *existing;
        ::ReleaseSRWLockShared(&s_Lock);
        return result;
    }
    ::ReleaseSRWLockShared(&s_Lock);

    const auto& api = Api();
    UvmReflectionType* resolved = api.IsMono
        ? RequireProc(api.mono_type_get_object, "mono_type_get_object")(uvm_domain_get(), type)
        : RequireProc(api.il2cpp_type_get_object, "il2cpp_type_get_object")(type);

    if (resolved != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        if (UvmReflectionType** existing = s_Cache.Get(type); existing != nullptr && *existing != nullptr)
        {
            resolved = *existing;
        }
        else
        {
            // Pinned: cached raw pointers must survive a moving GC (Mono SGen).
            (void)uvm_gchandle_new(reinterpret_cast<UvmObject*>(resolved), true);
            s_Cache.Insert(type, resolved);
        }
        ::ReleaseSRWLockExclusive(&s_Lock);
    }
    return resolved;
}

UvmClass* uvm_type_get_class(UvmType* type)
{
    return RequireProc(Api().type_get_class, "uvm_type_get_class")(type);
}

UvmClass* uvm_class_from_system_type(UvmReflectionType* type)
{
    if (type == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
    {
        UvmType* monoType = RequireProc(api.mono_reflection_type_get_type, "mono_reflection_type_get_type")(type);
        return monoType != nullptr ? uvm_type_get_class(monoType) : nullptr;
    }
    return RequireProc(api.il2cpp_class_from_system_type, "il2cpp_class_from_system_type")(type);
}

UvmImage* uvm_class_get_image(UvmClass* klass)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.class_get_image, "mono_class_get_image")(klass);
    return api.class_get_image != nullptr ? api.class_get_image(klass) : nullptr;
}

char* uvm_type_get_name(UvmType* type)
{
    return RequireProc(Api().type_get_name, "uvm_type_get_name")(type);
}

const char* uvm_class_get_name(UvmClass* klass)
{
    return RequireProc(Api().class_get_name, "uvm_class_get_name")(klass);
}

const char* uvm_class_get_namespace(UvmClass* klass)
{
    return RequireProc(Api().class_get_namespace, "uvm_class_get_namespace")(klass);
}

UvmField* uvm_class_get_field_from_name(UvmClass* klass, const char* name)
{
    return RequireProc(Api().class_get_field_from_name, "uvm_class_get_field_from_name")(klass, name);
}

uint32_t uvm_field_get_flags(UvmField* field)
{
    return RequireProc(Api().field_get_flags, "uvm_field_get_flags")(field);
}

uint32_t uvm_field_get_offset(UvmField* field)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_field_get_offset, "mono_field_get_offset")(field);
    return static_cast<uint32_t>(RequireProc(api.il2cpp_field_get_offset, "il2cpp_field_get_offset")(field));
}

UvmVTable* uvm_class_vtable(UvmDomain* domain, UvmClass* klass)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_class_vtable, "mono_class_vtable")(domain, klass);
    AOI_ASSERT(false);
    return nullptr;
}

void* uvm_vtable_get_static_field_data(UvmVTable* vt)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_vtable_get_static_field_data, "mono_vtable_get_static_field_data")(vt);
    AOI_ASSERT(false);
    return nullptr;
}

void* uvm_class_get_static_field_data(UvmClass* klass)
{
    if (klass == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
    {
        UvmVTable* vtable = uvm_class_vtable(uvm_domain_get(), klass);
        if (vtable == nullptr)
            return nullptr;

        if (api.mono_runtime_class_init_full != nullptr)
        {
            MonoError err{};
            if (!api.mono_runtime_class_init_full(vtable, &err) || err.ErrorCode != 0)
            {
                UvmException* exc = api.mono_error_convert_to_exception != nullptr ? api.mono_error_convert_to_exception(&err) : nullptr;
                if (exc != nullptr)
                    throw std::bit_cast<System::Exception>(exc);
                if (api.mono_error_cleanup != nullptr)
                    api.mono_error_cleanup(&err);
                return nullptr;
            }
        }
        else if (api.mono_runtime_class_init != nullptr)
        {
            api.mono_runtime_class_init(vtable);
        }

        return uvm_vtable_get_static_field_data(vtable);
    }

    if (api.il2cpp_runtime_class_init != nullptr)
    {
        try
        {
            api.il2cpp_runtime_class_init(klass);
        }
        catch (Il2CppExceptionWrapper ex)
        {
            throw std::bit_cast<System::Exception>(ex);
        }
    }
    return api.il2cpp_class_get_static_field_data != nullptr ? api.il2cpp_class_get_static_field_data(klass) : nullptr;
}

const char* uvm_field_get_name(UvmField* field)
{
    return RequireProc(Api().field_get_name, "uvm_field_get_name")(field);
}

UvmClass* uvm_field_get_parent(UvmField* field)
{
    return RequireProc(Api().field_get_parent, "uvm_field_get_parent")(field);
}

void uvm_field_static_get_value(UvmField* field, void* value)
{
    if (field == nullptr || value == nullptr)
        return;

    const auto& api = Api();
    if (api.IsMono)
    {
        UvmClass* parent = uvm_field_get_parent(field);
        if (parent == nullptr)
            return;

        // Run .cctor for non-literal static fields so uninitialized classes don't return zeroed defaults.
        if ((uvm_field_get_flags(field) & 0x0040) == 0)
            (void)uvm_class_get_static_field_data(parent);

        UvmVTable* vtable = uvm_class_vtable(uvm_domain_get(), parent);
        if (vtable != nullptr)
            RequireProc(api.mono_field_static_get_value, "mono_field_static_get_value")(vtable, field, value);
    }
    else
    {
        RequireProc(api.il2cpp_field_static_get_value, "il2cpp_field_static_get_value")(field, value);
    }
}

UvmType* uvm_field_get_type(UvmField* field)
{
    return RequireProc(Api().field_get_type, "uvm_field_get_type")(field);
}

bool uvm_class_is_assignable_from(UvmClass* klass, UvmClass* oklass)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_class_is_assignable_from, "mono_class_is_assignable_from")(klass, oklass) != 0;
    return RequireProc(api.il2cpp_class_is_assignable_from, "il2cpp_class_is_assignable_from")(klass, oklass);
}

UvmMethod* uvm_class_get_methods(UvmClass* klass, void** iter)
{
    return RequireProc(Api().class_get_methods, "uvm_class_get_methods")(klass, iter);
}

UvmMethodSignature* uvm_method_signature(UvmMethod* method)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_method_signature, "mono_method_signature")(method);
    AOI_ASSERT(FALSE);
    return nullptr;
}

UvmType* uvm_signature_get_return_type(UvmMethodSignature* sig)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_signature_get_return_type, "mono_signature_get_return_type")(sig);
    AOI_ASSERT(FALSE);
    return nullptr;
}

UvmType* uvm_method_get_return_type(UvmMethod* method)
{
    const auto& api = Api();
    if (api.IsMono)
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }
    return RequireProc(api.il2cpp_method_get_return_type, "il2cpp_method_get_return_type")(method);
}

uint32_t uvm_signature_get_param_count(UvmMethodSignature* sig)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_signature_get_param_count, "mono_signature_get_param_count")(sig);
    AOI_ASSERT(FALSE);
    return 0;
}

uint32_t uvm_method_get_param_count(UvmMethod* method)
{
    const auto& api = Api();
    if (api.IsMono)
    {
        AOI_ASSERT(FALSE);
        return 0;
    }
    return RequireProc(api.il2cpp_method_get_param_count, "il2cpp_method_get_param_count")(method);
}

UvmType* uvm_method_get_param(UvmMethod* method, uint32_t index)
{
    const auto& api = Api();
    if (api.IsMono)
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }
    return RequireProc(api.il2cpp_method_get_param, "il2cpp_method_get_param")(method, index);
}

UvmType* uvm_signature_get_params(UvmMethodSignature* sig, void** iter)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_signature_get_params, "mono_signature_get_params")(sig, iter);
    AOI_ASSERT(FALSE);
    return nullptr;
}

void uvm_method_signature_str(UvmMethod* method, Aoi::StringBuilder<512>& sb)
{
    if (method == nullptr)
        return;

    if (Api().IsMono)
    {
        UvmMethodSignature* monoSig = uvm_method_signature(method);
        if (monoSig == nullptr)
            return;

        AppendAndFreeTypeName(uvm_signature_get_return_type(monoSig), sb);
        sb.Append("(");

        const uint32_t nParams = uvm_signature_get_param_count(monoSig);
        if (nParams > 0)
        {
            void* iter = nullptr;
            if (UvmType* firstParam = uvm_signature_get_params(monoSig, &iter))
                AppendAndFreeTypeName(firstParam, sb);
            while (UvmType* paramType = uvm_signature_get_params(monoSig, &iter))
            {
                sb.Append(",");
                AppendAndFreeTypeName(paramType, sb);
            }
        }
        sb.Append(")");
    }
    else
    {
        AppendAndFreeTypeName(uvm_method_get_return_type(method), sb);
        sb.Append("(");

        const uint32_t nParams = uvm_method_get_param_count(method);
        if (nParams > 0)
        {
            AppendAndFreeTypeName(uvm_method_get_param(method, 0), sb);
            for (uint32_t i = 1; i < nParams; ++i)
            {
                sb.Append(",");
                AppendAndFreeTypeName(uvm_method_get_param(method, i), sb);
            }
        }
        sb.Append(")");
    }
}

UvmClass* uvm_class_get_parent(UvmClass* klass)
{
    return RequireProc(Api().class_get_parent, "uvm_class_get_parent")(klass);
}

UvmMethod* uvm_class_get_method_from_name(UvmClass* klass, Aoi::StringView name, Aoi::StringView sig)
{
    while (klass != nullptr)
    {
        void* iter = nullptr;
        while (UvmMethod* method = uvm_class_get_methods(klass, &iter))
        {
            const char* methodName = uvm_method_get_name(method);
            if (methodName != nullptr && name == methodName)
            {
                if (sig.Empty())
                    return method;

                Aoi::StringBuilder<512> sb;
                uvm_method_signature_str(method, sb);

                if (sb.View().StartsWith(sig))
                    return method;
            }
        }

        klass = uvm_class_get_parent(klass);
    }

    return nullptr;
}

UvmMethod* uvm_object_get_virtual_method(UvmObject* obj, UvmMethod* method)
{
    return RequireProc(Api().object_get_virtual_method, "uvm_object_get_virtual_method")(obj, method);
}

void* uvm_method_get_pointer(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    const auto& api = Api();
    if (!api.IsMono)
        return *reinterpret_cast<void**>(method);

    static SRWLOCK s_Lock = SRWLOCK_INIT;
    static Aoi::HashMap<UvmMethod*, void*> s_Cache;

    ::AcquireSRWLockShared(&s_Lock);
    if (void** existing = s_Cache.Get(method); existing != nullptr && *existing != nullptr)
    {
        void* result = *existing;
        ::ReleaseSRWLockShared(&s_Lock);
        return result;
    }
    ::ReleaseSRWLockShared(&s_Lock);

    void* addr = RequireProc(api.mono_compile_method, "mono_compile_method")(method);
    if (addr != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        s_Cache.Insert(method, addr);
        ::ReleaseSRWLockExclusive(&s_Lock);
    }
    return addr;
}

void* uvm_method_get_unmanaged_thunk(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    const auto& api = Api();
    if (!api.IsMono)
        return *reinterpret_cast<void**>(method);

    static SRWLOCK s_Lock = SRWLOCK_INIT;
    static Aoi::HashMap<UvmMethod*, void*> s_Cache;

    ::AcquireSRWLockShared(&s_Lock);
    if (void** existing = s_Cache.Get(method); existing != nullptr && *existing != nullptr)
    {
        void* result = *existing;
        ::ReleaseSRWLockShared(&s_Lock);
        return result;
    }
    ::ReleaseSRWLockShared(&s_Lock);

    void* thunk = RequireProc(api.mono_method_get_unmanaged_thunk, "mono_method_get_unmanaged_thunk")(method);
    if (thunk != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        s_Cache.Insert(method, thunk);
        ::ReleaseSRWLockExclusive(&s_Lock);
    }
    return thunk;
}

UvmString* uvm_string_new_len(const char* str, uint32_t length)
{
    if (str == nullptr)
    {
        str = "";
        length = 0;
    }

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_string_new_len, "mono_string_new_len")(uvm_domain_get(), str, length);
    return RequireProc(api.il2cpp_string_new_len, "il2cpp_string_new_len")(str, length);
}

UvmString* uvm_string_new_utf16(const wchar_t* str, uint32_t length)
{
    if (str == nullptr)
    {
        str = L"";
        length = 0;
    }

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_string_new_utf16, "mono_string_new_utf16")(uvm_domain_get(), str, length);
    return RequireProc(api.il2cpp_string_new_utf16, "il2cpp_string_new_utf16")(str, length);
}

uint32_t uvm_method_get_flags(UvmMethod* method, uint32_t* iflags)
{
    return RequireProc(Api().method_get_flags, "uvm_method_get_flags")(method, iflags);
}

UvmObject* uvm_object_new(UvmClass* klass)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_object_new, "mono_object_new")(uvm_domain_get(), klass);
    return RequireProc(api.il2cpp_object_new, "il2cpp_object_new")(klass);
}

UvmObject* uvm_value_box(UvmClass* klass, void* data)
{
    if (klass == nullptr || data == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_value_box, "mono_value_box")(uvm_domain_get(), klass, data);
    return RequireProc(api.il2cpp_value_box, "il2cpp_value_box")(klass, data);
}

uint32_t uvm_gchandle_new(UvmObject* obj, bool pinned)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_gchandle_new, "mono_gchandle_new")(obj, pinned ? 1 : 0);
    return RequireProc(api.il2cpp_gchandle_new, "il2cpp_gchandle_new")(obj, pinned);
}

void uvm_runtime_object_init(UvmObject* obj)
{
    if (obj == nullptr)
        return;

    const auto& api = Api();
    if (api.IsMono)
    {
        if (api.mono_runtime_object_init_checked != nullptr)
        {
            MonoError err{};
            api.mono_runtime_object_init_checked(obj, &err);
            if (err.ErrorCode != 0)
            {
                UvmException* exc = api.mono_error_convert_to_exception != nullptr ? api.mono_error_convert_to_exception(&err) : nullptr;
                if (exc != nullptr)
                    throw std::bit_cast<System::Exception>(exc);
                if (api.mono_error_cleanup != nullptr)
                    api.mono_error_cleanup(&err);
            }
            return;
        }

        RequireProc(api.mono_runtime_object_init, "mono_runtime_object_init")(obj);
        return;
    }

    if (api.il2cpp_runtime_object_init_exception != nullptr)
    {
        UvmException* exc = nullptr;
        api.il2cpp_runtime_object_init_exception(obj, &exc);
        if (exc != nullptr)
            throw std::bit_cast<System::Exception>(exc);
        return;
    }

    try
    {
        RequireProc(api.il2cpp_runtime_object_init, "il2cpp_runtime_object_init")(obj);
    }
    catch (Il2CppExceptionWrapper ex)
    {
        throw std::bit_cast<System::Exception>(ex);
    }
}

void* uvm_array_new(UvmClass* eklass, size_t count)
{
    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_array_new, "mono_array_new")(uvm_domain_get(), eklass, count);
    return RequireProc(api.il2cpp_array_new, "il2cpp_array_new")(eklass, count);
}

UvmClass* uvm_array_class_get(UvmClass* eklass, uint32_t rank)
{
    return RequireProc(Api().array_class_get, "uvm_array_class_get")(eklass, rank);
}

UvmObject* uvm_runtime_invoke(UvmMethod* method, void* obj, void** params, void** exc)
{
    return RequireProc(Api().runtime_invoke, "uvm_runtime_invoke")(method, obj, params, exc);
}

bool uvm_class_is_subclass_of(UvmClass* klass, UvmClass* klassc, bool check_interfaces)
{
    if (klass == nullptr || klassc == nullptr)
        return false;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_class_is_subclass_of, "mono_class_is_subclass_of")(klass, klassc, check_interfaces ? 1 : 0) != 0;
    return RequireProc(api.il2cpp_class_is_subclass_of, "il2cpp_class_is_subclass_of")(klass, klassc, check_interfaces);
}

bool uvm_class_is_valuetype(UvmClass* klass)
{
    if (klass == nullptr)
        return false;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_class_is_valuetype, "mono_class_is_valuetype")(klass) != 0;
    return RequireProc(api.il2cpp_class_is_valuetype, "il2cpp_class_is_valuetype")(klass);
}

UvmClass* uvm_method_get_class(UvmMethod* method)
{
    return RequireProc(Api().method_get_class, "uvm_method_get_class")(method);
}

void uvm_gc_wbarrier_set_field(const UvmObject* obj, UvmObject** field, UvmObject* value)
{
    RequireProc(Api().gc_wbarrier_set_field, "uvm_gc_wbarrier_set_field")(obj, field, value);
}

void* uvm_lookup_internal_call(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    const auto& api = Api();
    if (api.IsMono)
        return RequireProc(api.mono_lookup_internal_call, "mono_lookup_internal_call")(method);
    return *reinterpret_cast<void**>(method);
}

void uvm_gchandle_free(uint32_t handle)
{
    if (handle == 0)
        return;

    RequireProc(Api().gchandle_free, "uvm_gchandle_free")(handle);
}

UvmClass* uvm_methodinfo_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System.Reflection", "RuntimeMethodInfo");
    return s_Class;
}

UvmReflectionMethod* uvm_method_get_object(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    static SRWLOCK s_Lock = SRWLOCK_INIT;
    static Aoi::HashMap<UvmMethod*, UvmReflectionMethod*> s_Cache;

    ::AcquireSRWLockShared(&s_Lock);
    if (UvmReflectionMethod** existing = s_Cache.Get(method); existing != nullptr && *existing != nullptr)
    {
        UvmReflectionMethod* result = *existing;
        ::ReleaseSRWLockShared(&s_Lock);
        return result;
    }
    ::ReleaseSRWLockShared(&s_Lock);

    const auto& api = Api();
    UvmReflectionMethod* refMethod = nullptr;
    if (api.IsMono)
    {
        if (api.mono_method_get_object != nullptr)
            refMethod = api.mono_method_get_object(uvm_domain_get(), method, nullptr);
    }
    else if (api.il2cpp_method_get_object != nullptr)
    {
        refMethod = api.il2cpp_method_get_object(method, nullptr);
    }

    if (refMethod == nullptr)
    {
        static UvmMethod* s_Method = uvm_class_get_method_from_name(uvm_methodinfo_get_class(), "GetMethodFromHandleInternalType_native", {});
        using Func = void*(*)(UvmMethod*, UvmType*, int32_t, MonoError*);
        static Func s_ICall = s_Method != nullptr ? reinterpret_cast<Func>(uvm_lookup_internal_call(s_Method)) : nullptr;
        if (s_ICall != nullptr)
        {
            UvmType* type = uvm_class_get_type(uvm_method_get_class(method));
            void* result = nullptr;
            if (api.IsMono)
            {
                MonoError err{};
                result = s_ICall(method, type, 0, &err);
                if (err.ErrorCode != 0 && api.mono_error_cleanup != nullptr)
                    api.mono_error_cleanup(&err);
            }
            else
            {
                result = s_ICall(method, type, 0, nullptr);
            }
            if (result != nullptr)
                refMethod = Aoi::Unity::g_ICallsReturnHandle ? *reinterpret_cast<UvmReflectionMethod**>(result) : reinterpret_cast<UvmReflectionMethod*>(result);
        }
    }

    if (refMethod != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        if (UvmReflectionMethod** existing = s_Cache.Get(method); existing != nullptr && *existing != nullptr)
        {
            refMethod = *existing;
        }
        else
        {
            // Pinned: cached raw pointers must survive a moving GC (Mono SGen).
            (void)uvm_gchandle_new(reinterpret_cast<UvmObject*>(refMethod), true);
            s_Cache.Insert(method, refMethod);
        }
        ::ReleaseSRWLockExclusive(&s_Lock);
    }

    return refMethod;
}

UvmClass* uvm_fieldinfo_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System.Reflection", "FieldInfo");
    return s_Class;
}

UvmReflectionField* uvm_field_get_object(UvmField* uvmField)
{
    if (uvmField == nullptr)
        return nullptr;

    static SRWLOCK s_Lock = SRWLOCK_INIT;
    static Aoi::HashMap<UvmField*, UvmReflectionField*> s_Cache;

    ::AcquireSRWLockShared(&s_Lock);
    if (UvmReflectionField** existing = s_Cache.Get(uvmField); existing != nullptr && *existing != nullptr)
    {
        UvmReflectionField* result = *existing;
        ::ReleaseSRWLockShared(&s_Lock);
        return result;
    }
    ::ReleaseSRWLockShared(&s_Lock);

    const auto& api = Api();
    UvmReflectionField* uvmRefField = nullptr;
    if (api.IsMono)
    {
        if (api.mono_field_get_object != nullptr)
            uvmRefField = api.mono_field_get_object(uvm_domain_get(), uvm_field_get_parent(uvmField), uvmField);
    }
    else if (api.il2cpp_field_get_object != nullptr)
    {
        uvmRefField = api.il2cpp_field_get_object(uvmField, uvm_field_get_parent(uvmField));
    }

    if (uvmRefField == nullptr)
    {
        static UvmMethod* s_Method = uvm_class_get_method_from_name(uvm_fieldinfo_get_class(), "internal_from_handle_type", {});
        using Func = void*(*)(UvmField*, UvmType*, MonoError*);
        static Func s_ICall = s_Method != nullptr ? reinterpret_cast<Func>(uvm_lookup_internal_call(s_Method)) : nullptr;
        if (s_ICall != nullptr)
        {
            void* result = nullptr;
            if (api.IsMono)
            {
                MonoError err{};
                result = s_ICall(uvmField, nullptr, &err);
                if (err.ErrorCode != 0 && api.mono_error_cleanup != nullptr)
                    api.mono_error_cleanup(&err);
            }
            else
            {
                result = s_ICall(uvmField, nullptr, nullptr);
            }
            if (result != nullptr)
                uvmRefField = Aoi::Unity::g_ICallsReturnHandle ? *reinterpret_cast<UvmReflectionField**>(result) : reinterpret_cast<UvmReflectionField*>(result);
        }
    }

    if (uvmRefField != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        if (UvmReflectionField** existing = s_Cache.Get(uvmField); existing != nullptr && *existing != nullptr)
        {
            uvmRefField = *existing;
        }
        else
        {
            // Pinned: cached raw pointers must survive a moving GC (Mono SGen).
            (void)uvm_gchandle_new(reinterpret_cast<UvmObject*>(uvmRefField), true);
            s_Cache.Insert(uvmField, uvmRefField);
        }
        ::ReleaseSRWLockExclusive(&s_Lock);
    }

    return uvmRefField;
}

UvmClass* uvm_appdomain_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System", "AppDomain");
    return s_Class;
}

UvmClass* uvm_assembly_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System.Reflection", "Assembly");
    return s_Class;
}

UvmClass* uvm_runtime_type_handle_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System", "RuntimeTypeHandle");
    return s_Class;
}

UvmClass* uvm_exception_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System", "Exception");
    return s_Class;
}

UvmClass* uvm_argument_out_of_range_exception_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System", "ArgumentOutOfRangeException");
    return s_Class;
}

UvmClass* uvm_null_reference_exception_get_class()
{
    static UvmClass* s_Class = uvm_class_from_name(uvm_get_corlib(), "System", "NullReferenceException");
    return s_Class;
}

#pragma endregion
