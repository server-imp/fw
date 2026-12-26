#include "wndproc.hpp"
#include "logger.hpp"

std::atomic<memory::hooks::WndProc*> memory::hooks::WndProc::_instance {};

bool memory::hooks::WndProc::internalEnable()
{
    // Publish the original first, wndProc can be called as soon as it is installed.
    _originalWndProc = reinterpret_cast<WNDPROC>(GetWindowLongPtr(_hWnd, GWLP_WNDPROC));
    if (!_originalWndProc)
    {
        return false;
    }

    _stopping.store(false);

    const auto previous =
        reinterpret_cast<WNDPROC>(SetWindowLongPtr(_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(wndProc)));
    if (!previous)
    {
        _stopping.store(true);
        return false;
    }

    _originalWndProc = previous;
    return true;
}

bool memory::hooks::WndProc::internalDisable()
{
    // From here on wndProc only forwards to the original.
    _stopping.store(true);

    if (IsWindow(_hWnd))
    {
        const auto ours = reinterpret_cast<LONG_PTR>(wndProc);

        // If someone subclassed the window after us they hold a pointer to our wndProc.
        // Restoring would remove their hook, and they may still call or reinstall ours.
        if (GetWindowLongPtr(_hWnd, GWLP_WNDPROC) != ours)
        {
            LOG_WARN("Window was subclassed after us, unable to remove the WndProc hook");
            return false;
        }

        const auto previous =
            SetWindowLongPtr(_hWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(_originalWndProc.load()));
        if (previous != ours && previous != 0)
        {
            SetWindowLongPtr(_hWnd, GWLP_WNDPROC, previous);
            LOG_WARN("Window was subclassed while removing the WndProc hook");
            return false;
        }
        if (previous == 0 && IsWindow(_hWnd))
        {
            LOG_WARN("Unable to restore the original WndProc");
            return false;
        }
    }

    return waitForInFlight();
}

memory::hooks::WndProc::WndProc(HWND hWnd) : Hook("WndProc Hook", nullptr, nullptr, nullptr), _hWnd(hWnd)
{
    _instance = this;
}

memory::hooks::WndProc::~WndProc()
{
    if (enabled() && !disable())
    {
        LOG_WARN("WndProc hook could not be drained during destruction");
    }

    auto* expected = this;
    _instance.compare_exchange_strong(expected, nullptr);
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
    auto* instance = _instance.load();
    if (!instance)
    {
        return DefWindowProc(hWnd, msg, wParam, lParam);
    }

    // Entered before anything can block or call out, so that a thread is always either counted
    // or has its instruction pointer in this module.
    HookScope scope(*instance);

    if (instance->stopping())
    {
        return CallWindowProc(instance->_originalWndProc, hWnd, msg, wParam, lParam);
    }

    return instance->internalWndProc(hWnd, msg, wParam, lParam);
}
