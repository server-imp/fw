#include "wndproc.hpp"
#include "logger.hpp"

namespace
{
    std::mutex wndProcInstanceMutex;
}

memory::hooks::WndProc* memory::hooks::WndProc::_instance {};

bool memory::hooks::WndProc::internalEnable()
{
    std::lock_guard lock(wndProcInstanceMutex);
    _stopping.store(false, std::memory_order_release);
    _originalWndProc =
        reinterpret_cast<WNDPROC>(SetWindowLongPtr(_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wndProc)));

    if (!_originalWndProc)
    {
        _stopping.store(true, std::memory_order_release);
        return false;
    }

    return true;
}

bool memory::hooks::WndProc::internalDisable()
{
    {
        std::lock_guard lock(wndProcInstanceMutex);
        _stopping.store(true, std::memory_order_release);

        SetWindowLongPtr(_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(_originalWndProc));
    }

    return waitForInFlight();
}

memory::hooks::WndProc::WndProc(HWND hWnd) : Hook("WndProc Hook", nullptr, nullptr, nullptr)
{
    std::lock_guard lock(wndProcInstanceMutex);
    _instance = this;
    _hWnd     = hWnd;
}

memory::hooks::WndProc::~WndProc()
{
    if (enabled() && !disable())
    {
        LOG_WARN("WndProc hook could not be drained during destruction");
    }

    std::lock_guard lock(wndProcInstanceMutex);
    if (_instance == this)
    {
        _instance = nullptr;
    }
}

void memory::hooks::WndProc::addCallback(const std::function<uintptr_t(HWND, UINT, WPARAM, LPARAM)>& callback)
{
    _callbacks.push_back(callback);
}

LRESULT
memory::hooks::WndProc::internalWndProc(HWND hWnd, const UINT msg, const WPARAM wParam, const LPARAM lParam) const
{
    auto callOriginal = true;

    for (const auto& callback : _callbacks)
    {
        if (callback(hWnd, msg, wParam, lParam) == 0)
        {
            callOriginal = false;
            break;
        }
    }

    if (!callOriginal)
    {
        return 0;
    }

    return CallWindowProc(_originalWndProc, hWnd, msg, wParam, lParam);
}

LRESULT memory::hooks::WndProc::wndProc(HWND hWnd, const UINT msg, const WPARAM wParam, const LPARAM lParam)
{
    WndProc*                 instance {};
    WNDPROC                  original {};
    std::optional<HookScope> scope {};

    {
        std::lock_guard lock(wndProcInstanceMutex);
        instance = _instance;
        if (!instance)
        {
            return 0;
        }

        if (instance->stopping())
        {
            original = instance->_originalWndProc;
        }
        else
        {
            scope.emplace(*instance);
        }
    }

    if (!scope)
    {
        return original ? CallWindowProc(original, hWnd, msg, wParam, lParam) : 0;
    }

    return instance->internalWndProc(hWnd, msg, wParam, lParam);
}
