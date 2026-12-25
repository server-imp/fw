#include <chrono>
#include <thread>
#include <utility>

#include <MinHook.h>
#include "hook.hpp"

#include "../logger.hpp"
#include "handle.hpp"
#include "util.hpp"

memory::Hook::Hook(std::string name, void* target, void* original, void* ownFunction)
    : Toggleable(std::move(name)), _target(target), _original(original), _ownFunction(ownFunction)
{
    const auto from = Handle(_target);
    const auto to   = Handle(_ownFunction);

    LOG_DBG("Created hook \"{}\" {} -> {}", this->name(), from.formatted(), to.formatted());
}

void* memory::Hook::target() const
{
    return _target;
}

uint32_t memory::Hook::inFlight() const
{
    return _inFlight.load(std::memory_order_acquire);
}

bool memory::Hook::stopping() const
{
    return _stopping.load(std::memory_order_acquire);
}

bool memory::Hook::waitForInFlight(const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    while (_inFlight.load(std::memory_order_acquire) != 0)
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            LOG_WARN("Timed out waiting for {} hook to finish", name());
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    return true;
}

memory::Detour::Detour(std::string name, void* target, void* ownFunction)
    : Hook(std::move(name), target, nullptr, ownFunction)
{
}

memory::Detour::~Detour()
{
    if (enabled())
    {
        disable();
    }

    if (_created)
    {
        const auto status = MH_RemoveHook(_target);
        if (status != MH_OK && status != MH_ERROR_NOT_CREATED && status != MH_ERROR_NOT_INITIALIZED)
        {
            LOG_DBG("MH_RemoveHook failed: {}", MH_StatusToString(status));
        }
        _created = false;
    }
}

bool memory::Detour::prepare()
{
    _prepared = false;

    auto status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
    {
        LOG_DBG("MH_Initialize failed: {}", MH_StatusToString(status));
        return false;
    }

    status = MH_CreateHook(_target, _ownFunction, &_original);
    if (status == MH_OK)
    {
        _created = true;
    }
    else if (status != MH_ERROR_ALREADY_CREATED || !_created)
    {
        LOG_DBG("MH_CreateHook failed: {}", MH_StatusToString(status));
        return false;
    }

    if (_original == nullptr)
    {
        return false;
    }

    _prepared = true;
    return true;
}

bool memory::Detour::internalEnable()
{
    if (!_prepared && !prepare())
    {
        return false;
    }

    const auto status = MH_EnableHook(_target);
    if (status != MH_OK && status != MH_ERROR_ENABLED)
    {
        LOG_DBG("MH_EnableHook failed: {}", MH_StatusToString(status));
        return false;
    }

    _stopping.store(false, std::memory_order_release);
    return true;
}

bool memory::Detour::internalDisable()
{
    _stopping.store(true, std::memory_order_release);

    auto status = MH_Initialize();
    if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED)
    {
        LOG_DBG("MH_Initialize failed: {}", MH_StatusToString(status));
        _stopping.store(false, std::memory_order_release);
        return false;
    }

    status = MH_DisableHook(_target);
    if (status != MH_OK && status != MH_ERROR_DISABLED && status != MH_ERROR_NOT_CREATED)
    {
        LOG_DBG("MH_DisableHook failed: {}", MH_StatusToString(status));
        _stopping.store(false, std::memory_order_release);
        return false;
    }

    return waitForInFlight();
}

memory::HookScope::HookScope(Hook& hook) : hook(hook)
{
    hook._inFlight.fetch_add(1, std::memory_order_acq_rel);
}

memory::HookScope::~HookScope()
{
    hook._inFlight.fetch_sub(1, std::memory_order_acq_rel);
}
