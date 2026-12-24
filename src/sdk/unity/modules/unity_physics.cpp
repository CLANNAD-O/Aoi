#include "unity_physics.h"

namespace Unity
{
    System::Type Rigidbody::typeof()
    {
        static System::Type s_Type = System::Type::GetType("UnityEngine.PhysicsModule", "UnityEngine", "Rigidbody", true);
        return s_Type;
    }

    void Rigidbody::AddForce(const Vector3& force, ForceMode mode)
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("AddForce_Injected", nullptr, true).Wrap();
        Detail::CallInjected<void>(s_Method, *this, &force, mode);
    }

    Vector3 Rigidbody::GetVelocity()
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("get_velocity", nullptr, true).Wrap();
        return s_Method.Call<Vector3>(*this);
    }

    void Rigidbody::SetVelocity(const Vector3& value)
    {
        THROW_IF_NULL();

        static auto s_Method = Rigidbody::typeof().GetMethod("set_velocity", nullptr, true).Wrap();
        s_Method.Call<void>(*this, value);
    }

    System::Type RaycastHit::typeof()
    {
        static System::Type s_Type = System::Type::GetType("UnityEngine.PhysicsModule", "UnityEngine", "RaycastHit", true);
        return s_Type;
    }

    Transform RaycastHit::GetTransform()
    {
        static auto s_Method = typeof().GetMethod("get_transform", nullptr, true).Wrap();
        if (Aoi::Unity::IsMono())
            return s_Method.Call<Transform>(System::Box(*this));
        else
            return s_Method.Call<Transform>(this);
    }

    System::Type Physics::typeof()
    {
        static System::Type s_Type = System::Type::GetType("UnityEngine.PhysicsModule", "UnityEngine", "Physics", true);
        return s_Type;
    }

    System::Array<RaycastHit> Physics::SphereCastAll(const Vector3& origin, float radius, const Vector3& direction, float maxDistance, int layerMask)
    {
        static auto s_Method = typeof().GetMethod("SphereCastAll", "UnityEngine.RaycastHit[](UnityEngine.Vector3,System.Single,UnityEngine.Vector3,System.Single,System.Int32)", true).Wrap();
        return s_Method.Call<System::Array<RaycastHit>>(origin, radius, direction, maxDistance, layerMask);
    }

    System::Type Collider::typeof()
    {
        static System::Type s_Type = System::Type::GetType("UnityEngine.PhysicsModule", "UnityEngine", "Collider", true);
        return s_Type;
    }

    bool Collider::GetEnabled()
    {
        THROW_IF_NULL();
        static auto s_Method = typeof().GetMethod("get_enabled", nullptr, true).Wrap();
        return s_Method.Call<bool>(*this);
    }

    void Collider::SetEnabled(bool value)
    {
        THROW_IF_NULL();
        static auto s_Method = typeof().GetMethod("set_enabled", nullptr, true).Wrap();
        return s_Method.Call<void>(*this, value);
    }

    Bounds Collider::GetBounds()
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("get_bounds_Injected", nullptr, true).Wrap();

        Bounds ret;
        Detail::CallInjected<void>(s_Method, *this, &ret);

        return ret;
    }

    System::Type BoxCollider::typeof()
    {
        static System::Type s_Type = System::Type::GetType("UnityEngine.PhysicsModule", "UnityEngine", "BoxCollider", true);
        return s_Type;
    }

    Vector3 BoxCollider::GetCenter()
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("get_center_Injected", nullptr, true).Wrap();

        Vector3 ret;
        Detail::CallInjected<void>(s_Method, *this, &ret);

        return ret;
    }

    Vector3 BoxCollider::GetSize()
    {
        THROW_IF_NULL();

        static auto s_Method = typeof().GetMethod("get_size_Injected", nullptr, true).Wrap();

        Vector3 ret;
        Detail::CallInjected<void>(s_Method, *this, &ret);

        return ret;
    }
}