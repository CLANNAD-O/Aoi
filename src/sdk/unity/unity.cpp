#define AOI_UNITY_INCLUDE_UVM
#include "unity.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>

#include "modules/unity_mscorlib.h"

static bool GetInternalCallsReturnHandles()
{
    if (Aoi::Unity::IsMono())
    {
        UvmClass* appDomainClass = uvm_appdomain_get_class();
        if (appDomainClass == nullptr)
            return false;

        UvmMethod* method = uvm_class_get_method_from_name(appDomainClass, "getRootDomain", {});
        if (method == nullptr)
            return false;

        using Func = void*(*)(MonoError*);
        Func icall = (Func)uvm_lookup_internal_call(method);
        if (icall == nullptr)
            return false;

        MonoError err{};
        void* raw = icall(&err);
        if (err.ErrorCode != 0)
        {
            static void(*s_ErrorCleanup)(MonoError*) =
                (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
            if (s_ErrorCleanup != nullptr)
                s_ErrorCleanup(&err);
        }
        if (raw == nullptr)
            return false;

        // Safe offset-0 vtable check (avoids reading past a 1-slot Mono HandleStack entry).
        UvmVTable* expectedVtable = uvm_class_vtable(uvm_get_root_domain(), appDomainClass);
        if (*(void**)raw == (void*)expectedVtable)
            return false;

        void* deref = *(void**)raw;
        return deref != nullptr && *(void**)deref == (void*)expectedVtable;
    }
    else
    {
        return false;
    }
}

namespace System
{
    extern void HandleMetadataRequests(); // unity_mscorlib.cpp
}

namespace Aoi::Unity
{
    bool g_ICallsReturnHandle;
    Aoi::LogFile* g_Logger;

    void Initialize(LogFile* logFile)
    {
        g_Logger = logFile;
        AOI_PANIC(GetUvmHandle() != 0, g_Logger, L"Unity runtime module not found");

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

    static std::atomic<Handle> s_UvmHandle{ 0 };
    static std::atomic<Backend> s_Backend{ Backend::Unknown };

    bool IsUnityProcess()
    {
        return ::GetModuleHandleW(L"UnityPlayer.dll") != nullptr;
    }

    Handle GetUvmHandle()
    {
        Handle handle = s_UvmHandle.load(std::memory_order_acquire);
        if (handle != 0)
            return handle;

        HANDLE hSnapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, ::GetCurrentProcessId());
        if (hSnapshot == INVALID_HANDLE_VALUE)
            return 0;

        MODULEENTRY32W me = {.dwSize = sizeof(MODULEENTRY32W)};
        if (::Module32FirstW(hSnapshot, &me))
        {
            do
            {
                if (me.hModule == nullptr)
                    continue;

                if (::GetProcAddress(me.hModule, "mono_init") != nullptr)
                {
                    s_Backend.store(Backend::Mono, std::memory_order_release);
                    handle = (Handle)me.hModule;
                    s_UvmHandle.store(handle, std::memory_order_release);
                    break;
                }
                if (::GetProcAddress(me.hModule, "il2cpp_init") != nullptr)
                {
                    s_Backend.store(Backend::Il2Cpp, std::memory_order_release);
                    handle = (Handle)me.hModule;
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
        return (Handle)uvm_thread_attach(uvm_get_root_domain());
    }

    void DetachThread(Handle hThread)
    {
        if (hThread != 0)
            uvm_thread_detach((UvmThread*)hThread);
    }
}

#pragma region UVM

namespace Aoi::Unity
{
    extern bool g_ICallsReturnHandle;
}

static FARPROC GetUvmProc(const char* procName)
{
    FARPROC ptr = ::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), procName);
    AOI_ASSERT(ptr != nullptr);
    AOI_PANIC(ptr != nullptr, Aoi::Unity::g_Logger, L"Missing required Unity runtime export: %hs", procName);
    return ptr;
}

void uvm_assembly_foreach(void(*func)(void*,void*), void* data)
{ 
    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(decltype(func), void*) = (decltype(s_ApiProc))GetUvmProc("mono_assembly_foreach");
        return s_ApiProc(func, data);
    }
    else
    {
        AOI_ASSERT(false);
    }
}

const char* uvm_image_get_name(UvmImage* image)
{
    if (Aoi::Unity::IsMono())
    {
        static const char* (*s_ApiProc)(UvmImage*) = (decltype(s_ApiProc))GetUvmProc("mono_image_get_name");
        return s_ApiProc(image);
    }
    else
    {
        static const char*(*s_ApiProc)(UvmImage*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_image_get_name");
        return s_ApiProc(image);
    }
}

UvmImage* uvm_assembly_get_image(UvmAssembly* assembly)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmImage* (*s_ApiProc)(UvmAssembly*) = (decltype(s_ApiProc))GetUvmProc("mono_assembly_get_image");
        return s_ApiProc(assembly);
    }
    else
    {
        static UvmImage*(*s_ApiProc)(UvmAssembly*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_assembly_get_image");
        return s_ApiProc(assembly);
    }
}

UvmAssembly* uvm_image_get_assembly(UvmImage* image)
{
    if (image == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        static UvmAssembly* (*s_ApiProc)(UvmImage*) = (decltype(s_ApiProc))GetUvmProc("mono_image_get_assembly");
        return s_ApiProc(image);
    }
    else
    {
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
}

UvmReflectionAssembly* uvm_assembly_get_object(UvmAssembly* assembly)
{
    if (assembly == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        static UvmReflectionAssembly* (*s_ApiProc)(UvmDomain*, UvmAssembly*) =
            (decltype(s_ApiProc))GetUvmProc("mono_assembly_get_object");
        return s_ApiProc(uvm_domain_get(), assembly);
    }
    else
    {
        static UvmReflectionAssembly* (*s_ApiProc)(UvmAssembly*) =
            (decltype(s_ApiProc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_assembly_get_object");
        return s_ApiProc != nullptr ? s_ApiProc(assembly) : nullptr;
    }
}

UvmAssembly** uvm_domain_get_assemblies(UvmDomain* domain, size_t* size)
{
    if (Aoi::Unity::IsMono())
    {
        AOI_ASSERT(false);
        return nullptr;
    }
    else
    {
        static UvmAssembly** (*s_ApiProc)(UvmDomain*, size_t*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_domain_get_assemblies");
        return s_ApiProc(domain, size);
    }
}

const char* uvm_assembly_get_name(UvmAssembly* uvmAssembly)
{
    if (uvmAssembly == nullptr)
        return nullptr;
    UvmImage* img = uvm_assembly_get_image(uvmAssembly);
    return img != nullptr ? uvm_image_get_name(img) : nullptr;
}

static size_t StripDllSuffixLen(const char* name)
{
    size_t len = strlen(name);
    if (len >= 4 && _stricmp(name + len - 4, ".dll") == 0)
        len -= 4;
    return len;
}

static bool AssemblyNameMatches(const char* imageName, const char* target)
{
    if (imageName == nullptr || target == nullptr)
        return false;

    const size_t imgLen = StripDllSuffixLen(imageName);
    const size_t targetLen = StripDllSuffixLen(target);
    return imgLen == targetLen && _strnicmp(imageName, target, imgLen) == 0;
}

UvmAssembly* uvm_assembly_find(const char* name)
{
    if (name == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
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
    else
    {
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
}

UvmImage* uvm_get_corlib()
{
    if (Aoi::Unity::IsMono())
    {
        static UvmImage* (*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("mono_get_corlib");
        return s_ApiProc();
    }
    else
    {
        static UvmImage*(*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("il2cpp_get_corlib");
        return s_ApiProc();
    }
}

UvmDomain* uvm_get_root_domain()
{
    if (Aoi::Unity::IsMono())
    {
        static UvmDomain*(*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("mono_get_root_domain");
        return s_ApiProc();
    }
    else
    {
        static UvmDomain*(*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("il2cpp_domain_get");
        return s_ApiProc();
    }
}

UvmDomain* uvm_domain_get()
{
    if (Aoi::Unity::IsMono())
    {
        static UvmDomain*(*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("mono_domain_get");
        UvmDomain* domain = s_ApiProc();
        return domain != nullptr ? domain : uvm_get_root_domain();
    }
    else
    {
        static UvmDomain*(*s_ApiProc)() = (decltype(s_ApiProc))GetUvmProc("il2cpp_domain_get");
        return s_ApiProc();
    }
}

UvmThread* uvm_thread_current()
{
    if (Aoi::Unity::IsMono())
    {
        static UvmThread*(*s_ApiProc)() = (decltype(s_ApiProc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_thread_current");
        return s_ApiProc != nullptr ? s_ApiProc() : nullptr;
    }
    else
    {
        static UvmThread*(*s_ApiProc)() = (decltype(s_ApiProc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_thread_current");
        return s_ApiProc != nullptr ? s_ApiProc() : nullptr;
    }
}

void uvm_free(void* ptr)
{
    if (ptr == nullptr)
        return;

    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(void*) = []() -> void(*)(void*)
        {
            HMODULE mod = (HMODULE)Aoi::Unity::GetUvmHandle();
            void* fn = ::GetProcAddress(mod, "mono_free");
            if (fn == nullptr)
                fn = ::GetProcAddress(mod, "g_free");
            return reinterpret_cast<void(*)(void*)>(fn);
        }();
        if (s_ApiProc != nullptr)
            s_ApiProc(ptr);
    }
    else
    {
        static void(*s_ApiProc)(void*) = (decltype(s_ApiProc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_free");
        if (s_ApiProc != nullptr)
            s_ApiProc(ptr);
    }
}

UvmThread* uvm_thread_attach(UvmDomain* domain)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmThread*(*s_ApiProc)(UvmDomain*) = (decltype(s_ApiProc))GetUvmProc("mono_thread_attach");
        return s_ApiProc(domain);
    }
    else
    {
        static UvmThread*(*s_ApiProc)(UvmDomain*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_thread_attach");
        return s_ApiProc(domain);
    }
}

void uvm_thread_detach(UvmThread* thread)
{
    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(UvmThread*) = (decltype(s_ApiProc))GetUvmProc("mono_thread_detach");
        return s_ApiProc(thread);
    }
    else
    {
        static void(*s_ApiProc)(UvmThread*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_thread_detach");
        return s_ApiProc(thread);
    }
}

const char* uvm_method_get_name(UvmMethod* method)
{
    if (Aoi::Unity::IsMono())
    {
        static const char*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_method_get_name");
        return s_ApiProc(method);
    }
    else
    {
        static const char*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_name");
        return s_ApiProc(method);
    }
}

UvmClass* uvm_class_from_name(UvmImage* image, const char* namespaze, const char* name)
{
    if (image == nullptr || name == nullptr)
        return nullptr;
    if (namespaze == nullptr)
        namespaze = "";

    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmImage*, const char*, const char*) = (decltype(s_ApiProc))GetUvmProc("mono_class_from_name");
        return s_ApiProc(image, namespaze, name);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmImage*, const char*, const char*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_from_name");
        const char* slash = strchr(name, '/');
        if (slash == nullptr)
            return s_ApiProc(image, namespaze, name);

        Aoi::StringBuilder<256> outerName;
        outerName.Append(Aoi::StringView(name, (size_t)(slash - name)));
        UvmClass* current = s_ApiProc(image, namespaze, outerName.CStr());
        if (current == nullptr)
            return nullptr;

        static UvmClass*(*s_GetNested)(UvmClass*, void**) = (decltype(s_GetNested))::GetProcAddress(
            (HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_class_get_nested_types");
        if (s_GetNested == nullptr)
            return nullptr;

        const char* segStart = slash + 1;
        while (*segStart != '\0' && current != nullptr)
        {
            const char* nextSlash = strchr(segStart, '/');
            const size_t segLen = nextSlash != nullptr ? (size_t)(nextSlash - segStart) : strlen(segStart);
            const Aoi::StringView targetSeg(segStart, segLen);

            void* iter = nullptr;
            UvmClass* found = nullptr;
            while (UvmClass* nested = s_GetNested(current, &iter))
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
}

UvmType* uvm_class_get_type(UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmType*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_type");
        return s_ApiProc(klass);
    }
    else
    {
        static UvmType*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_type");
        return s_ApiProc(klass);
    }
}

UvmClass* uvm_object_get_class(UvmObject* obj)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmObject*) = (decltype(s_ApiProc))GetUvmProc("mono_object_get_class");
        return s_ApiProc(obj);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmObject*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_object_get_class");
        return s_ApiProc(obj);
    }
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

    UvmReflectionType* resolved = nullptr;
    if (Aoi::Unity::IsMono())
    {
        static UvmReflectionType*(*s_ApiProc)(UvmDomain*, UvmType*) = (decltype(s_ApiProc))GetUvmProc("mono_type_get_object");
        resolved = s_ApiProc(uvm_domain_get(), type);
    }
    else
    {
        static UvmReflectionType*(*s_ApiProc)(UvmType*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_type_get_object");
        resolved = s_ApiProc(type);
    }

    if (resolved != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        s_Cache.Insert(type, resolved);
        ::ReleaseSRWLockExclusive(&s_Lock);
    }
    return resolved;
}

UvmClass* uvm_type_get_class(UvmType* type)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmType*) = (decltype(s_ApiProc))GetUvmProc("mono_class_from_mono_type");
        return s_ApiProc(type);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmType*) = []() -> UvmClass*(*)(UvmType*)
        {
            HMODULE mod = (HMODULE)Aoi::Unity::GetUvmHandle();
            void* fn = ::GetProcAddress(mod, "il2cpp_class_from_il2cpp_type");
            if (fn == nullptr)
                fn = ::GetProcAddress(mod, "il2cpp_type_get_class_or_element_class");
            AOI_PANIC(fn != nullptr, Aoi::Unity::g_Logger, L"Missing IL2CPP type-to-class export");
            return reinterpret_cast<UvmClass*(*)(UvmType*)>(fn);
        }();
        return s_ApiProc(type);
    }
}

UvmClass* uvm_class_from_system_type(UvmReflectionType* type)
{
    if (type == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        static UvmType*(*s_ApiProc)(UvmReflectionType*) = (decltype(s_ApiProc))GetUvmProc("mono_reflection_type_get_type");
        UvmType* monoType = s_ApiProc(type);
        return monoType != nullptr ? uvm_type_get_class(monoType) : nullptr;
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmReflectionType*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_from_system_type");
        return s_ApiProc(type);
    }
}

UvmImage* uvm_class_get_image(UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmImage*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_image");
        return s_ApiProc(klass);
    }
    else
    {
        // Optional export on older IL2CPP versions; fall back to reflection when unavailable.
        static UvmImage*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))::GetProcAddress(
            (HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_class_get_image");
        return s_ApiProc != nullptr ? s_ApiProc(klass) : nullptr;
    }
}

char* uvm_type_get_name(UvmType* type)
{
    if (Aoi::Unity::IsMono())
    {
        static char*(*s_ApiProc)(UvmType*) = (decltype(s_ApiProc))GetUvmProc("mono_type_get_name");
        return s_ApiProc(type);
    }
    else
    {
        static char*(*s_ApiProc)(UvmType*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_type_get_name");
        return s_ApiProc(type);
    }
}

const char* uvm_class_get_name(UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static const char*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_name");
        return s_ApiProc(klass);
    }
    else
    {
        static const char*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_name");
        return s_ApiProc(klass);
    }
}

const char* uvm_class_get_namespace(UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static const char*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_namespace");
        return s_ApiProc(klass);
    }
    else
    {
        static const char*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_namespace");
        return s_ApiProc(klass);
    }
}

UvmField* uvm_class_get_field_from_name(UvmClass* klass, const char* name)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmField*(*s_ApiProc)(UvmClass*,const char*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_field_from_name");
        return s_ApiProc(klass, name);
    }
    else
    {
        static UvmField*(*s_ApiProc)(UvmClass*,const char*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_field_from_name");
        return s_ApiProc(klass, name);
    }
}

uint32_t uvm_field_get_flags(UvmField* field)
{
    if (Aoi::Unity::IsMono())
    {
        static uint32_t(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("mono_field_get_flags");
        return s_ApiProc(field);
    }
    else
    {
        static uint32_t(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_get_flags");
        return s_ApiProc(field);
    }
}

uint32_t uvm_field_get_offset(UvmField* field)
{
    if (Aoi::Unity::IsMono())
    {
        static uint32_t(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("mono_field_get_offset");
        return s_ApiProc(field);
    }
    else
    {
        static size_t(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_get_offset");
        return (uint32_t)s_ApiProc(field);
    }
}

UvmVTable* uvm_class_vtable(UvmDomain* domain, UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmVTable*(*s_ApiProc)(UvmDomain*, UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_vtable");
        return s_ApiProc(domain, klass);
    }
    else
    {
        AOI_ASSERT(false);
        return nullptr;
    }
}

void* uvm_vtable_get_static_field_data(UvmVTable* vt)
{
    if (Aoi::Unity::IsMono())
    {
        static void*(*s_ApiProc)(UvmVTable*) = (decltype(s_ApiProc))GetUvmProc("mono_vtable_get_static_field_data");
        return s_ApiProc(vt);
    }
    else
    {
        AOI_ASSERT(false);
        return nullptr;
    }
}

void* uvm_class_get_static_field_data(UvmClass* klass)
{
    if (klass == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        UvmVTable* vtable = uvm_class_vtable(uvm_domain_get(), klass);
        if (vtable == nullptr)
            return nullptr;

        static bool(*s_InitClassFull)(UvmVTable*, MonoError*) =
            (decltype(s_InitClassFull))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_runtime_class_init_full");
        static void(*s_ErrorCleanup)(MonoError*) =
            (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
        static UvmException*(*s_ErrorToExc)(MonoError*) =
            (decltype(s_ErrorToExc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_convert_to_exception");

        if (s_InitClassFull != nullptr)
        {
            MonoError err{};
            if (!s_InitClassFull(vtable, &err) || err.ErrorCode != 0)
            {
                UvmException* exc = s_ErrorToExc != nullptr ? s_ErrorToExc(&err) : nullptr;
                if (exc != nullptr)
                    throw std::bit_cast<System::Exception>(exc);
                if (s_ErrorCleanup != nullptr)
                    s_ErrorCleanup(&err);
                return nullptr;
            }
        }
        else
        {
            static void(*s_InitClass)(UvmVTable*) = (decltype(s_InitClass))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_runtime_class_init");
            if (s_InitClass != nullptr)
                s_InitClass(vtable);
        }
        return uvm_vtable_get_static_field_data(vtable);
    }
    else
    {
        static void(*s_InitClass)(UvmClass*) = (decltype(s_InitClass))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_runtime_class_init");
        if (s_InitClass != nullptr)
        {
            try
            {
                s_InitClass(klass);
            }
            catch (Il2CppExceptionWrapper ex)
            {
                throw std::bit_cast<System::Exception>(ex);
            }
        }
        static void*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_class_get_static_field_data");
        return s_ApiProc != nullptr ? s_ApiProc(klass) : nullptr;
    }
}

const char* uvm_field_get_name(UvmField* field)
{
    if (Aoi::Unity::IsMono())
    {
        static const char*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("mono_field_get_name");
        return s_ApiProc(field);
    }
    else
    {
        static const char*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_get_name");
        return s_ApiProc(field);
    }

}

UvmClass* uvm_field_get_parent(UvmField* field)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("mono_field_get_parent");
        return s_ApiProc(field);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_get_parent");
        return s_ApiProc(field);
    }

}

void uvm_field_static_get_value(UvmField* field, void* value)
{
    if (field == nullptr || value == nullptr)
        return;

    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(UvmVTable*, UvmField*, void*) = (decltype(s_ApiProc))GetUvmProc("mono_field_static_get_value");

        UvmClass* parent = uvm_field_get_parent(field);
        if (parent == nullptr)
            return;

        // Run .cctor for non-literal static fields so uninitialized classes don't return zeroed defaults.
        if ((uvm_field_get_flags(field) & 0x0040) == 0)
            (void)uvm_class_get_static_field_data(parent);

        UvmVTable* vtable = uvm_class_vtable(uvm_domain_get(), parent);
        if (vtable != nullptr)
            s_ApiProc(vtable, field, value);
    }
    else
    {
        static void(*s_ApiProc)(UvmField*, void*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_static_get_value");
        if (s_ApiProc) s_ApiProc(field, value);
    }

}

UvmType* uvm_field_get_type(UvmField* field)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmType*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("mono_field_get_type");
        return s_ApiProc(field);
    }
    else
    {
        static UvmType*(*s_ApiProc)(UvmField*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_field_get_type");
        return s_ApiProc(field);
    }

}

bool uvm_class_is_assignable_from(UvmClass* klass, UvmClass* oklass)
{
    if (Aoi::Unity::IsMono())
    {
        static int(*s_ApiProc)(UvmClass*, UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_is_assignable_from");
        return s_ApiProc(klass, oklass);
    }
    else
    {
        static bool(*s_ApiProc)(UvmClass*, UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_is_assignable_from");
        return s_ApiProc(klass, oklass);
    }

}

UvmMethod* uvm_class_get_methods(UvmClass* klass, void** iter)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmMethod*(*s_ApiProc)(UvmClass*, void**) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_methods");
        return s_ApiProc(klass, iter);
    }
    else
    {
        static UvmMethod*(*s_ApiProc)(UvmClass*, void**) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_methods");
        return s_ApiProc(klass, iter);
    }

}

UvmMethodSignature* uvm_method_signature(UvmMethod* method)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmMethodSignature*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_method_signature");
        return s_ApiProc(method);
    }
    else
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }

}

UvmType* uvm_signature_get_return_type(UvmMethodSignature* sig)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmType*(*s_ApiProc)(UvmMethodSignature*) = (decltype(s_ApiProc))GetUvmProc("mono_signature_get_return_type");
        return s_ApiProc(sig);
    }
    else
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }

}

UvmType* uvm_method_get_return_type(UvmMethod* method)
{
    if (Aoi::Unity::IsMono())
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }
    else
    {
        static UvmType*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_return_type");
        return s_ApiProc(method);
    }
}

uint32_t uvm_signature_get_param_count(UvmMethodSignature* sig)
{
    if (Aoi::Unity::IsMono())
    {
        static uint32_t(*s_ApiProc)(UvmMethodSignature*) = (decltype(s_ApiProc))GetUvmProc("mono_signature_get_param_count");
        return s_ApiProc(sig);
    }
    else
    {
        AOI_ASSERT(FALSE);
        return 0;
    }
}

uint32_t uvm_method_get_param_count(UvmMethod* method)
{
    if (Aoi::Unity::IsMono())
    {
        AOI_ASSERT(FALSE);
        return 0;
    }
    else
    {
        static uint32_t(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_param_count");
        return s_ApiProc(method);
    }
}

UvmType* uvm_method_get_param(UvmMethod* method, uint32_t index)
{
    if (Aoi::Unity::IsMono())
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }
    else
    {
        static UvmType*(*s_ApiProc)(UvmMethod*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_param");
        return s_ApiProc(method, index);
    }

}

UvmType* uvm_signature_get_params(UvmMethodSignature* sig, void** iter)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmType*(*s_ApiProc)(UvmMethodSignature*, void**) = (decltype(s_ApiProc))GetUvmProc("mono_signature_get_params");
        return s_ApiProc(sig, iter);
    }
    else
    {
        AOI_ASSERT(FALSE);
        return nullptr;
    }
}

static void AppendAndFreeTypeName(UvmType* type, Aoi::StringBuilder<512>& sb)
{
    if (type == nullptr)
        return;
    if (char* name = uvm_type_get_name(type))
    {
        sb.Append(name);
        uvm_free(name);
    }
}

void uvm_method_signature_str(UvmMethod* method, Aoi::StringBuilder<512>& sb)
{
    if (method == nullptr)
        return;

    if (Aoi::Unity::IsMono())
    {
        UvmMethodSignature* monoSig = uvm_method_signature(method);
        if (monoSig == nullptr)
            return;

        AppendAndFreeTypeName(uvm_signature_get_return_type(monoSig), sb);
        sb.Append("(");

        uint32_t nParams = uvm_signature_get_param_count(monoSig);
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

        uint32_t nParams = uvm_method_get_param_count(method);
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
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_get_parent");
        return s_ApiProc(klass);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_get_parent");
        return s_ApiProc(klass);
    }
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
    if (Aoi::Unity::IsMono())
    {
        static UvmMethod*(*s_ApiProc)(UvmObject*, UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_object_get_virtual_method");
        return s_ApiProc(obj, method);
    }
    else
    {
        static UvmMethod*(*s_ApiProc)(UvmObject*, UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_object_get_virtual_method");
        return s_ApiProc(obj, method);
    }

}

void* uvm_method_get_pointer(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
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

        static void*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_compile_method");
        void* addr = s_ApiProc(method);
        if (addr != nullptr)
        {
            ::AcquireSRWLockExclusive(&s_Lock);
            s_Cache.Insert(method, addr);
            ::ReleaseSRWLockExclusive(&s_Lock);
        }
        return addr;
    }
    else
    {
        return *(void**)method;
    }
}

void* uvm_method_get_unmanaged_thunk(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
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

        static void*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_method_get_unmanaged_thunk");
        void* thunk = s_ApiProc(method);
        if (thunk != nullptr)
        {
            ::AcquireSRWLockExclusive(&s_Lock);
            s_Cache.Insert(method, thunk);
            ::ReleaseSRWLockExclusive(&s_Lock);
        }
        return thunk;
    }
    else
    {
        return *(void**)method;
    }
}

UvmString* uvm_string_new_len(const char* str, uint32_t length)
{
    if (str == nullptr)
    {
        str = "";
        length = 0;
    }

    if (Aoi::Unity::IsMono())
    {
        static UvmString*(*s_ApiProc)(UvmDomain*, const char*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("mono_string_new_len");
        return s_ApiProc(uvm_domain_get(), str, length);
    }
    else
    {
        static UvmString*(*s_ApiProc)(const char*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_string_new_len");
        return s_ApiProc(str, length);
    }

}

UvmString* uvm_string_new_utf16(const wchar_t* str, uint32_t length)
{
    if (str == nullptr)
    {
        str = L"";
        length = 0;
    }

    if (Aoi::Unity::IsMono())
    {
        static UvmString*(*s_ApiProc)(UvmDomain*, const wchar_t*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("mono_string_new_utf16");
        return s_ApiProc(uvm_domain_get(), str, length);
    }
    else
    {
        static UvmString*(*s_ApiProc)(const wchar_t*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_string_new_utf16");
        return s_ApiProc(str, length);
    }

}

uint32_t uvm_method_get_flags(UvmMethod* method, uint32_t* iflags)
{
    if (Aoi::Unity::IsMono())
    {
        static uint32_t(*s_ApiProc)(UvmMethod*, uint32_t*) = (decltype(s_ApiProc))GetUvmProc("mono_method_get_flags");
        return s_ApiProc(method, iflags);
    }
    else
    {
        static uint32_t(*s_ApiProc)(UvmMethod*, uint32_t*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_flags");
        return s_ApiProc(method, iflags);
    }

}

UvmObject* uvm_object_new(UvmClass* klass)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmObject*(*s_ApiProc)(UvmDomain*, UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_object_new");
        return s_ApiProc(uvm_domain_get(), klass);
    }
    else
    {
        static UvmObject*(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_object_new");
        return s_ApiProc(klass);
    }
}

UvmObject* uvm_value_box(UvmClass* klass, void* data)
{
    if (klass == nullptr || data == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        static UvmObject*(*s_ApiProc)(UvmDomain*, UvmClass*, void*) = (decltype(s_ApiProc))GetUvmProc("mono_value_box");
        return s_ApiProc(uvm_domain_get(), klass, data);
    }
    else
    {
        static UvmObject*(*s_ApiProc)(UvmClass*, void*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_value_box");
        return s_ApiProc(klass, data);
    }
}

uint32_t uvm_gchandle_new(UvmObject* obj, bool pinned)
{
    if (Aoi::Unity::IsMono())
    {
        static uint32_t(*s_ApiProc)(UvmObject*, int32_t) = (decltype(s_ApiProc))GetUvmProc("mono_gchandle_new");
        return s_ApiProc(obj, pinned ? 1 : 0);
    }
    else
    {
        static uint32_t(*s_ApiProc)(UvmObject*, bool) = (decltype(s_ApiProc))GetUvmProc("il2cpp_gchandle_new");
        return s_ApiProc(obj, pinned);
    }
}

void uvm_runtime_object_init(UvmObject* obj)
{
    if (obj == nullptr)
        return;

    if (Aoi::Unity::IsMono())
    {
        static void(*s_InitChecked)(UvmObject*, MonoError*) =
            (decltype(s_InitChecked))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_runtime_object_init_checked");
        static void(*s_ErrorCleanup)(MonoError*) =
            (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
        static UvmException*(*s_ErrorToExc)(MonoError*) =
            (decltype(s_ErrorToExc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_convert_to_exception");

        if (s_InitChecked != nullptr)
        {
            MonoError err{};
            s_InitChecked(obj, &err);
            if (err.ErrorCode != 0)
            {
                UvmException* exc = s_ErrorToExc != nullptr ? s_ErrorToExc(&err) : nullptr;
                if (exc != nullptr)
                    throw std::bit_cast<System::Exception>(exc);
                if (s_ErrorCleanup != nullptr)
                    s_ErrorCleanup(&err);
            }
            return;
        }

        UvmClass* klass = uvm_object_get_class(obj);
        UvmMethod* ctor = klass != nullptr ? uvm_class_get_method_from_name(klass, ".ctor", "System.Void()") : nullptr;
        if (ctor != nullptr)
        {
            void* exc = nullptr;
            void* thisArg = uvm_class_is_valuetype(uvm_method_get_class(ctor))
                ? (void*)((char*)obj + sizeof(void*) * 2)
                : (void*)obj;
            uvm_runtime_invoke(ctor, thisArg, nullptr, &exc);
            if (exc != nullptr)
                throw std::bit_cast<System::Exception>(exc);
            return;
        }

        static void(*s_ApiProc)(UvmObject*) = (decltype(s_ApiProc))GetUvmProc("mono_runtime_object_init");
        s_ApiProc(obj);
    }
    else
    {
        static void(*s_InitExc)(UvmObject*, UvmException**) =
            (decltype(s_InitExc))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_runtime_object_init_exception");
        if (s_InitExc != nullptr)
        {
            UvmException* exc = nullptr;
            s_InitExc(obj, &exc);
            if (exc != nullptr)
                throw std::bit_cast<System::Exception>(exc);
            return;
        }

        static void(*s_ApiProc)(UvmObject*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_runtime_object_init");
        try
        {
            s_ApiProc(obj);
        }
        catch (Il2CppExceptionWrapper ex)
        {
            throw std::bit_cast<System::Exception>(ex);
        }
    }
}

void* uvm_array_new(UvmClass* eklass, size_t count)
{
    if (Aoi::Unity::IsMono())
    {
        static void*(*s_ApiProc)(UvmDomain*, UvmClass*, size_t) = (decltype(s_ApiProc))GetUvmProc("mono_array_new");
        return s_ApiProc(uvm_domain_get(), eklass, count);
    }
    else
    {
        static void*(*s_ApiProc)(UvmClass*, size_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_array_new");
        return s_ApiProc(eklass, count);
    }

}

UvmClass* uvm_array_class_get(UvmClass* eklass, uint32_t rank)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmClass*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("mono_array_class_get");
        return s_ApiProc(eklass, rank);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmClass*, uint32_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_array_class_get");
        return s_ApiProc(eklass, rank);
    }

}

UvmObject* uvm_runtime_invoke(UvmMethod* method, void* obj, void** params, void** exc)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmObject*(*s_ApiProc)(UvmMethod*, void*, void**, void**) = (decltype(s_ApiProc))GetUvmProc("mono_runtime_invoke");
        return s_ApiProc(method, obj, params, exc);
    }
    else
    {
        static UvmObject*(*s_ApiProc)(UvmMethod*, void*, void**, void**) = (decltype(s_ApiProc))GetUvmProc("il2cpp_runtime_invoke");
        return s_ApiProc(method, obj, params, exc);
    }
}

bool uvm_class_is_subclass_of(UvmClass* klass, UvmClass* klassc, bool check_interfaces)
{
    if (klass == nullptr || klassc == nullptr)
        return false;

    if (Aoi::Unity::IsMono())
    {
        static int32_t(*s_ApiProc)(UvmClass*, UvmClass*, int32_t) = (decltype(s_ApiProc))GetUvmProc("mono_class_is_subclass_of");
        return s_ApiProc(klass, klassc, check_interfaces ? 1 : 0) != 0;
    }
    else
    {
        static bool(*s_ApiProc)(UvmClass*, UvmClass*, bool) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_is_subclass_of");
        return s_ApiProc(klass, klassc, check_interfaces);
    }
}

bool uvm_class_is_valuetype(UvmClass* klass)
{
    if (klass == nullptr)
        return false;

    if (Aoi::Unity::IsMono())
    {
        static int32_t(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("mono_class_is_valuetype");
        return s_ApiProc(klass) != 0;
    }
    else
    {
        static bool(*s_ApiProc)(UvmClass*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_class_is_valuetype");
        return s_ApiProc(klass);
    }
}

UvmClass* uvm_method_get_class(UvmMethod* method)
{
    if (Aoi::Unity::IsMono())
    {
        static UvmClass*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_method_get_class");
        return s_ApiProc(method);
    }
    else
    {
        static UvmClass*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_method_get_declaring_type");
        return s_ApiProc(method);
    }

}

void uvm_gc_wbarrier_set_field(const UvmObject* obj, UvmObject** field, UvmObject* value)
{
    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(const UvmObject*, UvmObject**, UvmObject*) = (decltype(s_ApiProc))GetUvmProc("mono_gc_wbarrier_set_field");
        return s_ApiProc(obj, field, value);
    }
    else
    {
        static void(*s_ApiProc)(const UvmObject*, UvmObject**, UvmObject*) = (decltype(s_ApiProc))GetUvmProc("il2cpp_gc_wbarrier_set_field");
        return s_ApiProc(obj, field, value);
    }
}

void* uvm_lookup_internal_call(UvmMethod* method)
{
    if (method == nullptr)
        return nullptr;

    if (Aoi::Unity::IsMono())
    {
        static void*(*s_ApiProc)(UvmMethod*) = (decltype(s_ApiProc))GetUvmProc("mono_lookup_internal_call");
        return s_ApiProc(method);
    }
    else
    {
        return *(void**)method;
    }
}

void uvm_gchandle_free(uint32_t handle)
{
    if (handle == 0)
        return;

    if (Aoi::Unity::IsMono())
    {
        static void(*s_ApiProc)(uint32_t) = (decltype(s_ApiProc))GetUvmProc("mono_gchandle_free");
        s_ApiProc(handle);
    }
    else
    {
        static void(*s_ApiProc)(uint32_t) = (decltype(s_ApiProc))GetUvmProc("il2cpp_gchandle_free");
        s_ApiProc(handle);
    }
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

    UvmReflectionMethod* refMethod = nullptr;
    if (Aoi::Unity::IsMono())
    {
        static UvmReflectionMethod*(*s_MonoApi)(UvmDomain*, UvmMethod*, UvmClass*) =
            (decltype(s_MonoApi))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_method_get_object");
        if (s_MonoApi != nullptr)
            refMethod = s_MonoApi(uvm_domain_get(), method, nullptr);
    }
    else
    {
        static UvmReflectionMethod*(*s_Il2CppApi)(UvmMethod*, UvmClass*) =
            (decltype(s_Il2CppApi))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_method_get_object");
        if (s_Il2CppApi != nullptr)
            refMethod = s_Il2CppApi(method, nullptr);
    }

    if (refMethod == nullptr)
    {
        static UvmMethod* s_Method = uvm_class_get_method_from_name(uvm_methodinfo_get_class(), "GetMethodFromHandleInternalType_native", {});
        using Func = void*(*)(UvmMethod*, UvmType*, int32_t, MonoError*);
        static Func s_ICall = s_Method != nullptr ? (Func)uvm_lookup_internal_call(s_Method) : nullptr;
        if (s_ICall != nullptr)
        {
            UvmType* type = uvm_class_get_type(uvm_method_get_class(method));
            void* result = nullptr;
            if (Aoi::Unity::IsMono())
            {
                MonoError err{};
                result = s_ICall(method, type, 0, &err);
                if (err.ErrorCode != 0)
                {
                    static void(*s_ErrorCleanup)(MonoError*) =
                        (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
                    if (s_ErrorCleanup != nullptr)
                        s_ErrorCleanup(&err);
                }
            }
            else
            {
                result = s_ICall(method, type, 0, nullptr);
            }
            if (result != nullptr)
                refMethod = Aoi::Unity::g_ICallsReturnHandle ? *(UvmReflectionMethod**)result : (UvmReflectionMethod*)result;
        }
    }

    if (refMethod != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        s_Cache.Insert(method, refMethod);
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

    UvmReflectionField* uvmRefField = nullptr;
    if (Aoi::Unity::IsMono())
    {
        static UvmReflectionField*(*s_MonoApi)(UvmDomain*, UvmClass*, UvmField*) =
            (decltype(s_MonoApi))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_field_get_object");
        if (s_MonoApi != nullptr)
            uvmRefField = s_MonoApi(uvm_domain_get(), uvm_field_get_parent(uvmField), uvmField);
    }
    else
    {
        static UvmReflectionField*(*s_Il2CppApi)(UvmField*, UvmClass*) =
            (decltype(s_Il2CppApi))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "il2cpp_field_get_object");
        if (s_Il2CppApi != nullptr)
            uvmRefField = s_Il2CppApi(uvmField, uvm_field_get_parent(uvmField));
    }

    if (uvmRefField == nullptr)
    {
        static UvmMethod* s_Method = uvm_class_get_method_from_name(uvm_fieldinfo_get_class(), "internal_from_handle_type", {});
        using Func = void*(*)(UvmField*, UvmType*, MonoError*);
        static Func s_ICall = s_Method != nullptr ? (Func)uvm_lookup_internal_call(s_Method) : nullptr;
        if (s_ICall != nullptr)
        {
            void* result = nullptr;
            if (Aoi::Unity::IsMono())
            {
                MonoError err{};
                result = s_ICall(uvmField, nullptr, &err);
                if (err.ErrorCode != 0)
                {
                    static void(*s_ErrorCleanup)(MonoError*) =
                        (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
                    if (s_ErrorCleanup != nullptr)
                        s_ErrorCleanup(&err);
                }
            }
            else
            {
                result = s_ICall(uvmField, nullptr, nullptr);
            }
            if (result != nullptr)
                uvmRefField = Aoi::Unity::g_ICallsReturnHandle ? *(UvmReflectionField**)result : (UvmReflectionField*)result;
        }
    }

    if (uvmRefField != nullptr)
    {
        ::AcquireSRWLockExclusive(&s_Lock);
        s_Cache.Insert(uvmField, uvmRefField);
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
