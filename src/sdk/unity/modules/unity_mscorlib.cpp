#define AOI_UNITY_INCLUDE_UVM
#include "unity_mscorlib.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <TlHelp32.h>
#include <bit>
#include <cwchar>

namespace Aoi::Unity
{
    extern Aoi::LogFile* g_Logger;
    extern bool g_ICallsReturnHandle;
}

// Classes
namespace System
{
    Type Boolean::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Boolean", true);
        return s_Type;
    }

    Type Byte::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Byte", true);
        return s_Type;
    }

    Type Int32::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Int32", true);
        return s_Type;
    }

    Type UInt32::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "UInt32", true);
        return s_Type;
    }

    Type Single::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Single", true);
        return s_Type;
    }

    Type Double::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Double", true);
        return s_Type;
    }

    Type Char::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Char", true);
        return s_Type;
    }

    Type IntPtr::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "IntPtr", true);
        return s_Type;
    }

    GCHandle GCHandle::Alloc(Object obj, bool pinned)
    {
        uint32_t handle = (obj == null) ? 0 : uvm_gchandle_new(std::bit_cast<UvmObject*>(obj), pinned);
        return GCHandle{handle};
    }

    void GCHandle::Free()
    {
        if (Handle != 0)
            uvm_gchandle_free(Handle);

        Handle = 0;
    }

    Type Object::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Object", true);
        return s_Type;
    }

    Type Object::GetType() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_object_get_class((UvmObject*)m_Ptr);
        UvmType* type = uvm_class_get_type(klass);
        UvmReflectionType* refType = uvm_type_get_object(type);

        return std::bit_cast<Type>(refType);
    }

    String Object::ToString() const
    {
        THROW_IF_NULL();
        static MethodInfo s_BaseMethod = typeof().GetMethod("ToString", nullptr, true);
        MethodInfo impl = s_BaseMethod.GetVirtualImpl(*this);
        if (impl == null)
            return null;

        if (Aoi::Unity::IsIl2Cpp() && uvm_class_is_valuetype(uvm_object_get_class((UvmObject*)m_Ptr)))
        {
            void* uvmMethod = impl.m_UvmReflectionMethod->m_UvmMethod;
            void* thisArg = Internal::AdjustInvokeThis(uvmMethod, m_Ptr, true);
            void* ex = nullptr;
            void* ret = Internal::Invoke(uvmMethod, thisArg, nullptr, &ex);
            if (ex != nullptr)
                throw std::bit_cast<Exception>(ex);
            return std::bit_cast<String>(ret);
        }
        return impl.Wrap().Call<String, Object>(*this);
    }

    bool Object::Equals(Object obj) const
    {
        THROW_IF_NULL();
        static MethodInfo s_BaseMethod = typeof().GetMethod("Equals", "System.Boolean(System.Object)", true);
        MethodInfo impl = s_BaseMethod.GetVirtualImpl(*this);
        if (impl == null)
            return false;

        if (Aoi::Unity::IsIl2Cpp() && uvm_class_is_valuetype(uvm_object_get_class((UvmObject*)m_Ptr)))
        {
            void* uvmMethod = impl.m_UvmReflectionMethod->m_UvmMethod;
            void* thisArg = Internal::AdjustInvokeThis(uvmMethod, m_Ptr, true);
            void* args[] = { obj.GetPtr() };
            void* ex = nullptr;
            UvmObject* boxed = uvm_runtime_invoke((UvmMethod*)uvmMethod, thisArg, args, &ex);
            if (ex != nullptr)
                throw std::bit_cast<Exception>(ex);
            return boxed != nullptr && *(bool*)((char*)boxed + sizeof(void*) * 2);
        }
        return impl.Wrap().Call<bool, Object, Object>(*this, obj);
    }

    Type Assembly::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System.Reflection", "RuntimeAssembly", true);
        return s_Type;
    }

    Assembly Assembly::Load(const char* assemblyString)
    {
        if (assemblyString == nullptr || assemblyString[0] == '\0')
            return null;

        struct CacheEntry
        {
            char Name[128];
            UvmReflectionAssembly* Assembly;
        };

        static SRWLOCK s_Lock = SRWLOCK_INIT;
        static Aoi::HashMap<size_t, CacheEntry> s_Cache;

        const size_t keyHash = Aoi::Hash(assemblyString);
        ::AcquireSRWLockShared(&s_Lock);
        if (CacheEntry* existing = s_Cache.Get(keyHash); existing != nullptr && existing->Assembly != nullptr && strcmp(existing->Name, assemblyString) == 0)
        {
            Assembly res = std::bit_cast<Assembly>(existing->Assembly);
            ::ReleaseSRWLockShared(&s_Lock);
            return res;
        }
        ::ReleaseSRWLockShared(&s_Lock);

        UvmReflectionAssembly* loaded = nullptr;

        if (UvmAssembly* found = uvm_assembly_find(assemblyString))
            loaded = uvm_assembly_get_object(found);

        if (loaded == nullptr)
        {
            if (Aoi::Unity::IsMono())
            {
                using Func = void*(*)(void*, void*, MonoError*);
                UvmMethod* loadMethod = uvm_class_get_method_from_name(uvm_assembly_get_class(), "load_with_partial_name", {});
                Func s_ICall = loadMethod != nullptr ? (Func)uvm_lookup_internal_call(loadMethod) : nullptr;
                if (s_ICall != nullptr)
                {
                    UvmString* str = uvm_string_new_len(assemblyString, (uint32_t)strlen(assemblyString));
                    void* evidence = nullptr;
                    MonoError err{};
                    void* result = Aoi::Unity::g_ICallsReturnHandle
                        ? s_ICall(&str, &evidence, &err)
                        : s_ICall(str, evidence, &err);
                    if (err.ErrorCode != 0)
                    {
                        static void(*s_ErrorCleanup)(MonoError*) =
                            (decltype(s_ErrorCleanup))::GetProcAddress((HMODULE)Aoi::Unity::GetUvmHandle(), "mono_error_cleanup");
                        if (s_ErrorCleanup != nullptr)
                            s_ErrorCleanup(&err);
                    }
                    if (result != nullptr)
                        loaded = Aoi::Unity::g_ICallsReturnHandle ? *(UvmReflectionAssembly**)result : (UvmReflectionAssembly*)result;
                }
            }
            else
            {
                static MethodInfo s_LoadMethod = Type::GetType("mscorlib", "System.Reflection", "Assembly", true)
                    .GetMethod("Load", "System.Reflection.Assembly(System.String)");
                if (s_LoadMethod != null)
                {
                    Assembly asmObj = s_LoadMethod.Wrap().Call<Assembly>(String::New(assemblyString));
                    loaded = std::bit_cast<UvmReflectionAssembly*>(asmObj);
                }
            }
        }

        if (loaded != nullptr)
        {
            const size_t nameLen = strlen(assemblyString);
            if (nameLen < sizeof(CacheEntry::Name))
            {
                ::AcquireSRWLockExclusive(&s_Lock);
                if (CacheEntry* existing = s_Cache.Get(keyHash); existing != nullptr && existing->Assembly != nullptr && strcmp(existing->Name, assemblyString) == 0)
                {
                    loaded = existing->Assembly;
                }
                else
                {
                    // Pinned: cached raw pointers must survive a moving GC (Mono SGen).
                    (void)uvm_gchandle_new(reinterpret_cast<UvmObject*>(loaded), true);
                    CacheEntry entry{};
                    memcpy(entry.Name, assemblyString, nameLen + 1);
                    entry.Assembly = loaded;
                    s_Cache.Insert(keyHash, entry);
                }
                ::ReleaseSRWLockExclusive(&s_Lock);
            }
        }

        return std::bit_cast<Assembly>(loaded);
    }

    Type Assembly::GetType(const char* namespaze, const char* name, bool assertOnError) const
    {
        THROW_IF_NULL();

        UvmAssembly* uvmAssembly = (UvmAssembly*)m_UvmReflectionAssembly->m_UvmAssembly;
        UvmImage* uvmImage = uvm_assembly_get_image(uvmAssembly);
        UvmClass* klass = uvm_class_from_name(uvmImage, namespaze, name);
        if (klass == nullptr)
        {
            AOI_PANIC(!assertOnError, Aoi::Unity::g_Logger, L"Class %hs.%hs not found", namespaze, name);
            return null;
        }

        UvmType* type = uvm_class_get_type(klass);
        return std::bit_cast<Type>(uvm_type_get_object(type));
    }

    Type Type::typeof()
    {
        static Type s_Type = GetType("mscorlib", "System", "RuntimeType", true);
        return s_Type;
    }

    Type Type::GetType(const char* assembly, const char* namespaze, const char* name, bool assertOnError)
    {
        UvmImage* img = nullptr;
        if (UvmAssembly* uvmAssembly = uvm_assembly_find(assembly))
        {
            img = uvm_assembly_get_image(uvmAssembly);
        }
        else if (Aoi::Unity::IsMono())
        {
            UvmReflectionAssembly* refAssembly = std::bit_cast<UvmReflectionAssembly*>(Assembly::Load(assembly));
            if (refAssembly != nullptr)
                img = uvm_assembly_get_image(refAssembly->UvmAssembly);
        }

        if (img == nullptr)
        {
            AOI_PANIC(!assertOnError, Aoi::Unity::g_Logger, L"Assembly %hs not found", assembly);
            return null;
        }

        UvmClass* klass = uvm_class_from_name(img, namespaze, name);
        if (klass == nullptr)
        {
            AOI_PANIC(!assertOnError, Aoi::Unity::g_Logger, L"Class %hs.%hs not found", namespaze, name);
            return null;
        }

        UvmType* type = uvm_class_get_type(klass);
        return std::bit_cast<Type>(uvm_type_get_object(type));
    }

    Assembly Type::Assembly() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        if (klass != nullptr)
        {
            if (UvmAssembly* asmPtr = uvm_image_get_assembly(uvm_class_get_image(klass)))
            {
                if (UvmReflectionAssembly* refAsm = uvm_assembly_get_object(asmPtr))
                    return std::bit_cast<System::Assembly>(refAsm);
            }
        }

        static MethodInfo s_GetAsm = typeof().GetMethod("get_Assembly", nullptr, true);
        return s_GetAsm.GetVirtualImpl(*this).Wrap().Call<System::Assembly>(*this);
    }

    const char* Type::Name() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        return uvm_class_get_name(klass);
    }

    const char* Type::Namespace() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        return uvm_class_get_namespace(klass);
    }

    bool Type::IsInstanceOfType(Object o) const
    {
        THROW_IF_NULL();
        if (o == null)
            return false;

        UvmClass* to = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        UvmClass* from = uvm_object_get_class(std::bit_cast<UvmObject*>(o));
        return to != nullptr && from != nullptr && uvm_class_is_assignable_from(to, from);
    }

    bool Type::IsSubclassOf(Type type) const
    {
        THROW_IF_NULL();
        if (type == null)
            return false;

        UvmClass* klass1 = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        UvmClass* klass2 = uvm_class_from_system_type(std::bit_cast<UvmReflectionType*>(type));
        return klass1 != nullptr && klass2 != nullptr && uvm_class_is_subclass_of(klass1, klass2, false);
    }

    bool Type::IsValueType() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        return uvm_class_is_valuetype(klass);
    }

    FieldInfo Type::GetField(const char* name, bool assertOnError) const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        UvmField* field = (klass != nullptr && name != nullptr) ? uvm_class_get_field_from_name(klass, name) : nullptr;
        UvmReflectionField* refField = uvm_field_get_object(field);

        AOI_PANIC(!assertOnError || refField != nullptr, Aoi::Unity::g_Logger, L"Field %hs.%hs not found",
            klass != nullptr ? uvm_class_get_name(klass) : "<null>", name != nullptr ? name : "<null>");

        return std::bit_cast<FieldInfo>(refField);
    }

    MethodInfo Type::GetMethod(const char* name, const char* sig, bool assertOnError) const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        UvmMethod* method = (klass != nullptr && name != nullptr) ? uvm_class_get_method_from_name(klass, name, sig) : nullptr;
        UvmReflectionMethod* refMethod = uvm_method_get_object(method);

        AOI_PANIC(!assertOnError || refMethod != nullptr, Aoi::Unity::g_Logger, L"Method %hs.%hs not found",
            klass != nullptr ? uvm_class_get_name(klass) : "<null>", name != nullptr ? name : "<null>");

        return std::bit_cast<MethodInfo>(refMethod);
    }

    Type Type::MakeArrayType() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        if (klass == nullptr)
            return null;
        UvmClass* arrClass = uvm_array_class_get(klass, 1);
        if (arrClass == nullptr)
            return null;
        UvmType* type = uvm_class_get_type(arrClass);

        return type != nullptr ? std::bit_cast<Type>(uvm_type_get_object(type)) : null;
    }

    Type Type::MakeGenericType(Array<Type> types) const
    {
        THROW_IF_NULL();
        static auto s_Method = typeof().GetMethod("MakeGenericType", "System.Type(System.Type[])", true).Wrap();
        return s_Method.Call<Type>(*this, types);
    }

    Object Type::CreateInstance() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        return std::bit_cast<Object>(uvm_object_new(klass));
    }

    Object Type::CreateInstanceDefaultCtor() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_class_from_system_type((UvmReflectionType*)m_Ptr);
        UvmObject* obj = uvm_object_new(klass);
        uvm_runtime_object_init(obj);

        return std::bit_cast<Object>(obj);
    }

    void ThrowHelper::ThrowNullRefException()
    {
        throw NullReferenceException::New();
    }

    void ThrowHelper::ThrowArgumentOutOfRangeException()
    {
        throw ArgumentOutOfRangeException::New();
    }

    String String::New(Aoi::StringView str)
    {
        return std::bit_cast<String>(uvm_string_new_len(str.begin(), (uint32_t)str.Length()));
    }

    String String::New(Aoi::WStringView str)
    {
        return std::bit_cast<String>(uvm_string_new_utf16(str.begin(), (uint32_t)str.Length()));
    }

    Type String::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "String", true);
        return s_Type;
    }

    bool String::operator==(const String& o) const
    {
        if (m_UvmString == o.m_UvmString)
            return true;
        if (m_UvmString == nullptr || o.m_UvmString == nullptr || m_UvmString->Length != o.m_UvmString->Length)
            return false;
        const size_t len = (size_t)m_UvmString->Length;
        return len == 0 || wmemcmp(m_UvmString->Chars, o.m_UvmString->Chars, len) == 0;
    }

    bool String::operator==(Aoi::WStringView o) const
    {
        if (m_UvmString == nullptr || m_UvmString->Length != (int)o.Length())
            return false;
        const size_t len = o.Length();
        return len == 0 || (o.Data() != nullptr && wmemcmp(m_UvmString->Chars, o.Data(), len) == 0);
    }

    String String::Concat(String s1, String s2)
    {
        static auto s_Method = String::typeof().GetMethod("Concat", "System.String(System.String,System.String)", true).Wrap();
        return s_Method.Call<String, String, String>(s1, s2);
    }

    String String::Empty()
    {
        static String s_Empty = []
        {
            String val = null;
            String::typeof().GetField("Empty", true).GetStaticValue(&val);
            return val;
        }();
        return s_Empty;
    }

    bool String::StartsWith(Aoi::WStringView prefix) const
    {
        return ToView().StartsWith(prefix);
    }

    bool String::EndsWith(Aoi::WStringView postfix) const
    {
        return ToView().EndsWith(postfix);
    }

    bool String::Contains(const wchar_t* s) const
    {
        THROW_IF_NULL();
        if (s == nullptr)
            return false;

        return wcsstr(m_UvmString->Chars, s) != nullptr;
    }

    String String::Replace(String s1, String s2) const
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("Replace", "System.String(System.String,System.String)", true).Wrap();
        return s_Method.Call<String, String, String, String>(*this, s1, s2);
    }

    String String::ToUpper() const
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("ToUpper", "System.String()").Wrap();
        return s_Method.Call<String, String>(*this);
    }

    Type Exception::typeof()
    {
        static Type s_Type = std::bit_cast<Type>(uvm_type_get_object(uvm_class_get_type(uvm_exception_get_class())));
        return s_Type;
    }

    Exception Exception::New()
    {
        return Activator::CreateInstanceDefaultCtor<Exception>();
    }

    Exception Exception::New(String message)
    {
        static auto s_Ctor = typeof().GetMethod(".ctor", "System.Void(System.String)", true).Wrap();

        Exception ex = Activator::CreateInstance<Exception>();
        s_Ctor.Call<void, Exception, String>(ex, message);

        return ex;
    }

    String Exception::Message() const
    {
        THROW_IF_NULL();
        static MethodInfo s_Method = typeof().GetMethod("get_Message", nullptr, true);
        return s_Method.GetVirtualImpl(*this).Wrap().Call<String, Exception>(*this);
    }
    
    Type NullReferenceException::typeof()
    {
        static Type s_Type = std::bit_cast<Type>(uvm_type_get_object(uvm_class_get_type(uvm_null_reference_exception_get_class())));
        return s_Type;
    }

    NullReferenceException NullReferenceException::New()
    {
        return Activator::CreateInstanceDefaultCtor<NullReferenceException>();
    }

    NullReferenceException NullReferenceException::New(String message)
    {
        static auto s_Ctor = typeof().GetMethod(".ctor", "System.Void(System.String)", true).Wrap();

        NullReferenceException ex = Activator::CreateInstance<NullReferenceException>();
        s_Ctor.Call<void, NullReferenceException, String>(ex, message);

        return ex;
    }

    Type ArgumentOutOfRangeException::typeof()
    {
        static Type s_Type = std::bit_cast<Type>(uvm_type_get_object(uvm_class_get_type(uvm_argument_out_of_range_exception_get_class())));
        return s_Type;
    }

    ArgumentOutOfRangeException ArgumentOutOfRangeException::New()
    {
        return Activator::CreateInstanceDefaultCtor<ArgumentOutOfRangeException>();
    }

    Type Array<void>::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Array", true);
        return s_Type;
    }

    Array<void> Array<void>::CreateInstance(Type elementType, size_t len)
    {
        if (elementType == null)
            ThrowHelper::ThrowNullRefException();
        UvmClass* klass = uvm_class_from_system_type(std::bit_cast<UvmReflectionType*>(elementType));
        if (klass == nullptr)
            ThrowHelper::ThrowNullRefException();
        return std::bit_cast<Array>(uvm_array_new(klass, len));
    }

    Type Enum::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System", "Enum", true); 
        return s_Type;
    }

    Array<void> Enum::GetValues(Type enumType)
    {
        static auto s_Method = typeof().GetMethod("GetValues", "System.Array(System.Type)", true).Wrap();
        return s_Method.Call<Array<void>>(enumType);
    }

    Array<String> Enum::GetNames(Type enumType)
    {
        static auto s_Method = typeof().GetMethod("GetNames", "System.String[](System.Type)", true).Wrap();
        return s_Method.Call<Array<String>>(enumType);
    }

    Type MethodInfo::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System.Reflection", "RuntimeMethodInfo", true);
        return s_Type;
    }

    MethodInfo MethodInfo::MakeGenericMethod(Array<Type> arr) const
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("MakeGenericMethod", "System.Reflection.MethodInfo(System.Type[])", true).Wrap();
        return s_Method.Call<MethodInfo>(*this, arr);
    }

    MethodInfo MethodInfo::GetVirtualImpl(Object obj) const
    {
        THROW_IF_NULL();

        AOI_ASSERT(IsVirtual());

        if (obj == null)
            return null;

        UvmMethod* impl = uvm_object_get_virtual_method(std::bit_cast<UvmObject*>(obj), (UvmMethod*)m_UvmReflectionMethod->m_UvmMethod);
        return std::bit_cast<MethodInfo>(uvm_method_get_object(impl));
    }

    Type MethodInfo::DeclaringType() const
    {
        THROW_IF_NULL();

        UvmClass* klass = uvm_method_get_class((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod);
        UvmType* type = uvm_class_get_type(klass);

        return std::bit_cast<Type>(uvm_type_get_object(type));
    }

    uint32_t MethodInfo::Attributes() const
    {
        THROW_IF_NULL();

        return uvm_method_get_flags((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod, nullptr);
    }

    uint32_t MethodInfo::MethodImplementationFlags() const
    {
        THROW_IF_NULL();

        uint32_t iflags = 0;
        uvm_method_get_flags((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod, &iflags);
        return iflags;
    }

    void* MethodInfo::GetAddress() const
    {
        THROW_IF_NULL();

        return uvm_method_get_pointer((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod);
    }

    void* MethodInfo::GetThunk() const
    {
        THROW_IF_NULL();

        return uvm_method_get_unmanaged_thunk((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod);
    }

    void* MethodInfo::GetICall() const
    {
        THROW_IF_NULL();

        return uvm_lookup_internal_call((UvmMethod*)m_UvmReflectionMethod->m_UvmMethod);
    }

    MethodInfoWrapper MethodInfo::Wrap(int flags) const
    {
        MethodInfoWrapper wrap;
        wrap.Method = *this;
        wrap.Flags = Attributes();
        wrap.ImplFlags = MethodImplementationFlags();

        UvmMethod* uvmMethod = (UvmMethod*)m_UvmReflectionMethod->m_UvmMethod;
        UvmClass* klass = uvm_method_get_class(uvmMethod);
        wrap.IsCorlib = (klass != nullptr && uvm_class_get_image(klass) == uvm_get_corlib());

        if ((flags & MethodInfoWrapperFlags::Address) != 0) wrap.Address = GetAddress();
        if ((flags & MethodInfoWrapperFlags::Thunk) != 0)   wrap.Thunk = GetThunk();
        if ((flags & MethodInfoWrapperFlags::ICall) != 0)
        {
            wrap.ICall = GetICall();
            if (Aoi::Unity::IsMono() && wrap.IsCorlib && wrap.Thunk == nullptr)
                wrap.Thunk = GetThunk();
        }

        return wrap;
    }

    Type FieldInfo::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System.Reflection", "RuntimeFieldInfo", true);
        return s_Type;
    }

    Type FieldInfo::FieldType() const
    {
        THROW_IF_NULL();

        UvmType* type = uvm_field_get_type((UvmField*)m_UvmReflectionField->m_UvmField);

        return std::bit_cast<Type>(uvm_type_get_object(type));
    }

    const char* FieldInfo::Name() const
    {
        THROW_IF_NULL();

        return uvm_field_get_name((UvmField*)m_UvmReflectionField->m_UvmField);
    }

    uint32_t FieldInfo::Attributes() const
    {
        THROW_IF_NULL();

        return uvm_field_get_flags((UvmField*)m_UvmReflectionField->m_UvmField);
    }

    uint32_t FieldInfo::GetFieldOffset() const
    {
        THROW_IF_NULL();

        return uvm_field_get_offset((UvmField*)m_UvmReflectionField->m_UvmField);
    }

    void* FieldInfo::GetStaticAddress() const
    {
        THROW_IF_NULL();

        UvmField* uvmField = (UvmField*)m_UvmReflectionField->m_UvmField;
        if (!IsStatic() || IsLiteral())
            return nullptr;

        uint32_t offset = uvm_field_get_offset(uvmField);
        if (offset == (uint32_t)-1)
            return nullptr;

        UvmClass* klass = uvm_field_get_parent(uvmField);
        void* base = uvm_class_get_static_field_data(klass);
        if (base == nullptr)
            return nullptr;

        return (char*)base + offset;
    }

    void FieldInfo::GetStaticValue(void* out) const
    {
        THROW_IF_NULL();

        AOI_ASSERT(IsStatic());

        uvm_field_static_get_value((UvmField*)m_UvmReflectionField->m_UvmField, out);
    }

    Type List<void>::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System.Collections.Generic", "List`1", true);
        return s_Type;
    }

    Type Dictionary<void>::typeof()
    {
        static Type s_Type = Type::GetType("mscorlib", "System.Collections.Generic", "Dictionary`2", true);
        return s_Type;
    }
}

// Requests
namespace System
{
    struct TypeRequest 
    { 
        const char *Assembly;
        const char *Namespace;
        const char *Name; 
        Type* Out; 
    };

    struct MethodRequest 
    { 
        Type* Type; 
        const char *Name;
        const char *Sig; 
        MethodInfo* Out; 
    };

    struct MethodWrapperRequest 
    { 
        Type* Type; 
        const char *Name;
        const char *Sig; 
        int Flags; 
        MethodInfoWrapper* Out; 
    };

    struct FieldOffsetRequest 
    { 
        Type* Type; 
        const char* Name; 
        Int32* Out; 
    };

    struct StaticFieldRequest 
    { 
        Type* Type; 
        const char* Name; 
        IntPtr* Out; 
    };

    struct EnumRequest 
    { 
        Type* Type; 
        const char* Name; 
        UInt32* Out; 
    };

    static Aoi::Vector<System::TypeRequest>& GetTypeRequests()
    {
        static Aoi::Vector<System::TypeRequest> s_Vector;
        return s_Vector;
    }

    static Aoi::Vector<System::MethodRequest>& GetMethodRequests()
    {
        static Aoi::Vector<System::MethodRequest> s_Vector;
        return s_Vector;
    }

    static Aoi::Vector<System::MethodWrapperRequest>& GetMethodWrapperRequests()
    {
        static Aoi::Vector<System::MethodWrapperRequest> s_Vector;
        return s_Vector;
    }

    static Aoi::Vector<System::FieldOffsetRequest>& GetFieldOffsetRequests()
    {
        static Aoi::Vector<System::FieldOffsetRequest> s_Vector;
        return s_Vector;
    }

    static Aoi::Vector<System::StaticFieldRequest>& GetStaticFieldRequests()
    {
        static Aoi::Vector<System::StaticFieldRequest> s_Vector;
        return s_Vector;
    }

    static Aoi::Vector<System::EnumRequest>& GetEnumRequests()
    {
        static Aoi::Vector<System::EnumRequest> s_Vector;
        return s_Vector;
    }

    static std::atomic<bool> s_MetadataResolved{ false };

    void HandleMetadataRequests()
    {
        for (TypeRequest& request : GetTypeRequests())
            *request.Out = System::Type::GetType(request.Assembly, request.Namespace, request.Name, true);
        for (MethodRequest& request : GetMethodRequests())
            *request.Out = request.Type->GetMethod(request.Name, request.Sig, true);
        for (MethodWrapperRequest& request : GetMethodWrapperRequests())
            *request.Out = request.Type->GetMethod(request.Name, request.Sig, true).Wrap(request.Flags);
        for (FieldOffsetRequest& request : GetFieldOffsetRequests())
            *request.Out = request.Type->GetField(request.Name, true).GetFieldOffset();
        for (StaticFieldRequest& request : GetStaticFieldRequests())
            *request.Out = request.Type->GetField(request.Name, true).GetStaticAddress();
        for (EnumRequest& request : GetEnumRequests())
        {
            System::FieldInfo field = request.Type->GetField(request.Name, true);
            AOI_ASSERT(field.IsLiteral());
            uint64_t rawVal = 0;
            field.GetStaticValue(&rawVal);
            request.Out->Value = static_cast<uint32_t>(rawVal);
        }

        s_MetadataResolved.store(true, std::memory_order_release);
        GetTypeRequests().ClearFree();
        GetMethodRequests().ClearFree();
        GetMethodWrapperRequests().ClearFree();
        GetFieldOffsetRequests().ClearFree();
        GetStaticFieldRequests().ClearFree();
        GetEnumRequests().ClearFree();
    }

    TypeRequest& RequestType(const char* assembly, const char* namespaze, const char* name)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local TypeRequest t_Immediate{};
            t_Immediate = TypeRequest{ .Assembly = assembly, .Namespace = namespaze, .Name = name, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetTypeRequests();
        requests.PushBack(TypeRequest{.Assembly = assembly,
            .Namespace = namespaze, 
            .Name = name});
        return requests.Last();
    }

    MethodRequest& RequestMethod(System::Type& type, const char* name, const char* sig)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local MethodRequest t_Immediate{};
            t_Immediate = MethodRequest{ .Type = &type, .Name = name, .Sig = sig, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetMethodRequests();
        requests.PushBack(MethodRequest{.Type = &type,
            .Name = name,
            .Sig = sig});
        return requests.Last();
    }

    MethodWrapperRequest& RequestMethodWrapper(System::Type& type, const char* name, const char* sig, int flags)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local MethodWrapperRequest t_Immediate{};
            t_Immediate = MethodWrapperRequest{ .Type = &type, .Name = name, .Sig = sig, .Flags = flags, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetMethodWrapperRequests();
        requests.PushBack(MethodWrapperRequest{.Type = &type,
            .Name = name,
            .Sig = sig,
            .Flags = flags});
        return requests.Last();
    }

    FieldOffsetRequest& RequestFieldOffset(System::Type& type, const char* name)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local FieldOffsetRequest t_Immediate{};
            t_Immediate = FieldOffsetRequest{ .Type = &type, .Name = name, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetFieldOffsetRequests();
        requests.PushBack(FieldOffsetRequest{.Type = &type,
            .Name = name});
        return requests.Last();
    }

    StaticFieldRequest& RequestStaticField(System::Type& type, const char* name)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local StaticFieldRequest t_Immediate{};
            t_Immediate = StaticFieldRequest{ .Type = &type, .Name = name, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetStaticFieldRequests();
        requests.PushBack(StaticFieldRequest{.Type = &type,
            .Name = name});
        return requests.Last();
    }

    EnumRequest& RequestEnum(System::Type& type, const char* name)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            thread_local EnumRequest t_Immediate{};
            t_Immediate = EnumRequest{ .Type = &type, .Name = name, .Out = nullptr };
            return t_Immediate;
        }
        auto& requests = GetEnumRequests();
        requests.PushBack(EnumRequest{.Type = &type,
            .Name = name});
        return requests.Last();
    }


    Int32::Int32(FieldOffsetRequest& req)
    {
        if (s_MetadataResolved.load(std::memory_order_acquire))
            Value = static_cast<int32_t>(req.Type->GetField(req.Name, true).GetFieldOffset());
        else
            req.Out = this;
    }

    UInt32::UInt32(EnumRequest& req) 
    { 
        if (s_MetadataResolved.load(std::memory_order_acquire))
        {
            System::FieldInfo field = req.Type->GetField(req.Name, true);
            AOI_ASSERT(field.IsLiteral());
            uint64_t rawVal = 0;
            field.GetStaticValue(&rawVal);
            Value = static_cast<uint32_t>(rawVal);
        }
        else
            req.Out = this;
    }

    IntPtr::IntPtr(StaticFieldRequest& req) 
    { 
        if (s_MetadataResolved.load(std::memory_order_acquire))
            Value = req.Type->GetField(req.Name, true).GetStaticAddress();
        else
            req.Out = this;
    }

    Type::Type(System::TypeRequest& req) : Object(null) 
    { 
        if (s_MetadataResolved.load(std::memory_order_acquire))
            *this = System::Type::GetType(req.Assembly, req.Namespace, req.Name, true);
        else
            req.Out = this;
    }

    MethodInfo::MethodInfo(MethodRequest& req) : Object(null) 
    { 
        if (s_MetadataResolved.load(std::memory_order_acquire))
            *this = req.Type->GetMethod(req.Name, req.Sig, true);
        else
            req.Out = this;
    }

    MethodInfoWrapper::MethodInfoWrapper(MethodWrapperRequest& req) 
    { 
        if (s_MetadataResolved.load(std::memory_order_acquire))
            *this = req.Type->GetMethod(req.Name, req.Sig, true).Wrap(req.Flags);
        else
            req.Out = this;
    }
}

// Internal
namespace System::Internal
{
    void* Invoke(void* method, void* __this, void** args, void** ex)
    {
        return uvm_runtime_invoke((UvmMethod*)method, __this, args, ex);
    }

    void* AdjustInvokeThis(void* method, void* __this, bool receiverIsRef)
    {
        if (!receiverIsRef || __this == nullptr || method == nullptr)
            return __this;
        UvmClass* declClass = uvm_method_get_class((UvmMethod*)method);
        if (declClass != nullptr && uvm_class_is_valuetype(declClass))
            return (void*)((char*)__this + sizeof(void*) * 2);
        return __this;
    }

    void GCSetField(const System::Object& __this, const System::Object* field, const System::Object& value)
    {
        uvm_gc_wbarrier_set_field(std::bit_cast<const UvmObject*>(__this), std::bit_cast<UvmObject**>(field), std::bit_cast<UvmObject*>(value));
    }

    void* BoxValue(Type type, const void* val)
    {
        if (type == null || val == nullptr)
            return nullptr;
        UvmClass* klass = uvm_class_from_system_type(std::bit_cast<UvmReflectionType*>(type));
        return uvm_value_box(klass, const_cast<void*>(val));
    }

    void* BoxDefault(Type type)
    {
        if (type == null)
            return nullptr;
        UvmClass* klass = uvm_class_from_system_type(std::bit_cast<UvmReflectionType*>(type));
        return uvm_object_new(klass);
    }
}