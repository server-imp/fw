#ifndef FW_HOOK_HPP
#define FW_HOOK_HPP
#pragma once

#include <chrono>
#include "pch.hpp"
#include "toggleable.hpp"

namespace memory
{
    class Hook : public Toggleable
    {
    protected:
        void*                _target {};
        void*                _original {};
        void*                _ownFunction {};
        std::atomic_uint32_t _inFlight {};
        std::atomic_bool     _stopping {};

        Hook(std::string name, void* target, void* original, void* ownFunction);

        bool waitForInFlight(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000));

        friend struct HookScope;

    public:
        [[nodiscard]] void* target() const;

        [[nodiscard]] uint32_t inFlight() const;

        // True once teardown has started; callers that invoke the trampoline directly
        // should check this before entering a HookScope and again after doing so.
        [[nodiscard]] bool stopping() const;

        template<typename T>
        T original() const;
    };

    using PHook = std::shared_ptr<Hook>;

    template<typename T>
    T Hook::original() const
    {
        return reinterpret_cast<T>(_original);
    }

    class Detour final : public Hook
    {
    public:
        Detour(std::string name, void* target, void* ownFunction);

        ~Detour() override;

        // Creates MinHook's trampoline without enabling the detour, so callers can
        // publish/validate the original function pointer before the target is patched.
        bool prepare();

    private:
        bool _prepared {};
        bool _created {};

    protected:
        bool internalEnable() override;
        bool internalDisable() override;
    };

    // Call after every hook that must be gone has been disabled. Waits until no HookScope is
    // active and no other thread is executing code of the module containing moduleAddress.
    // This covers the instructions of a detour before its HookScope is entered and after it is
    // left, which in-flight counters alone cannot see. Returns false on timeout, in which case
    // neither the trampolines nor the module may be freed.
    bool waitForQuiescence(const void*               moduleAddress,
                           std::chrono::milliseconds timeout = std::chrono::milliseconds(5000));

    struct HookScope
    {
        Hook& hook;

        explicit HookScope(Hook& hook);
        ~HookScope();

        HookScope(const HookScope&)            = delete;
        HookScope& operator=(const HookScope&) = delete;
    };
} // namespace memory

#endif // FW_HOOK_HPP
