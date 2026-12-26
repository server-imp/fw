#include <chrono>
#include <thread>
#include <utility>

#include <MinHook.h>
#include <tlhelp32.h>
#include "hook.hpp"

#include "../logger.hpp"
#include "handle.hpp"
#include "util.hpp"

namespace
{
    // Totals over all hooks. The entry count lets waitForQuiescence() detect a thread that
    // entered a HookScope while the other threads were being inspected.
    std::atomic_uint32_t activeScopes {};
    std::atomic_uint64_t scopeEntries {};

    bool getModuleRange(const void* address, uintptr_t& begin, uintptr_t& end)
    {
        HMODULE hModule {};
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                static_cast<LPCSTR>(address),
                                &hModule))
        {
            return false;
        }

        begin           = reinterpret_cast<uintptr_t>(hModule);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(begin);
        const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(begin + dos->e_lfanew);
        end             = begin + nt->OptionalHeader.SizeOfImage;
        return true;
    }

    // Returns true if the thread is, or might be, executing inside [begin, end).
    bool isThreadInRange(const DWORD threadId, const uintptr_t begin, const uintptr_t end)
    {
        const auto hThread = OpenThread(
            THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION | SYNCHRONIZE, FALSE, threadId);
        if (!hThread)
        {
            // Usually the thread exited after the snapshot. MinHook skips these as well.
            return false;
        }

        bool inRange = false;
        if (SuspendThread(hThread) != static_cast<DWORD>(-1))
        {
            // Nothing in here may allocate, log or lock: the suspended thread could own the lock.
            CONTEXT context {};
            context.ContextFlags  = CONTEXT_CONTROL;
            const bool hasContext = GetThreadContext(hThread, &context);
            ResumeThread(hThread);

            inRange = hasContext ? context.Rip >= begin && context.Rip < end
                                 : WaitForSingleObject(hThread, 0) != WAIT_OBJECT_0;
        }
        else
        {
            inRange = WaitForSingleObject(hThread, 0) != WAIT_OBJECT_0;
        }

        CloseHandle(hThread);
        return inRange;
    }

    bool isAnyThreadInRange(const uintptr_t begin, const uintptr_t end)
    {
        const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
        {
            return true;
        }

        THREADENTRY32 entry {};
        entry.dwSize = sizeof(entry);

        bool found = false;
        bool valid = Thread32First(snapshot, &entry);
        if (!valid)
        {
            found = true;
        }

        while (valid && !found)
        {
            if (entry.th32OwnerProcessID == GetCurrentProcessId() && entry.th32ThreadID != GetCurrentThreadId())
            {
                found = isThreadInRange(entry.th32ThreadID, begin, end);
            }
            valid = Thread32Next(snapshot, &entry);
        }

        CloseHandle(snapshot);
        return found;
    }
} // namespace

bool memory::waitForQuiescence(const void* moduleAddress, const std::chrono::milliseconds timeout)
{
    uintptr_t begin {};
    uintptr_t end {};
    if (!getModuleRange(moduleAddress, begin, end))
    {
        LOG_ERR("Unable to determine module range");
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true)
    {
        // A thread is safe if it was neither in a scope nor in our code. Requiring an unchanged
        // entry count excludes one that moved from the uncounted prologue into a scope, and was
        // outside of the module when it was inspected.
        const auto entries = scopeEntries.load();
        if (activeScopes.load() == 0 && !isAnyThreadInRange(begin, end) && activeScopes.load() == 0
            && scopeEntries.load() == entries)
        {
            return true;
        }

        if (std::chrono::steady_clock::now() >= deadline)
        {
            LOG_WARN("Timed out waiting for threads to leave the module");
            return false;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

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
    activeScopes.fetch_add(1);
    scopeEntries.fetch_add(1);
    hook._inFlight.fetch_add(1);
}

memory::HookScope::~HookScope()
{
    hook._inFlight.fetch_sub(1);
    activeScopes.fetch_sub(1);
}
