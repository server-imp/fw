#include "toggleable.hpp"
#include "logger.hpp"

Toggleable::Toggleable(std::string name) : _name(std::move(name)) {}

const std::string& Toggleable::name() const
{
    return _name;
}

bool Toggleable::enabled() const
{
    return _enabled.load(std::memory_order_acquire);
}

bool Toggleable::enable()
{
    std::lock_guard lock(_mutex);
    return enableLocked();
}

bool Toggleable::disable()
{
    std::lock_guard lock(_mutex);
    return disableLocked();
}

bool Toggleable::toggle()
{
    std::lock_guard lock(_mutex);
    return _enabled.load(std::memory_order_acquire) ? disableLocked() : enableLocked();
}

bool Toggleable::enableLocked()
{
    LOG_INFO("Enabling \"{}\"", _name);

    if (_enabled.load(std::memory_order_acquire))
    {
        LOG_WARN("Already enabled");
        return true;
    }

    if (!internalEnable())
    {
        LOG_ERR("Failed to enable \"{}\"", _name);
        return false;
    }

    _enabled.store(true, std::memory_order_release);
    LOG_INFO("Enabled \"{}\"", _name);
    return true;
}

bool Toggleable::disableLocked()
{
    LOG_INFO("Disabling \"{}\"", _name);

    if (!_enabled.load(std::memory_order_acquire))
    {
        LOG_WARN("Already disabled");
        return true;
    }

    if (!internalDisable())
    {
        LOG_ERR("Failed to disable \"{}\"", _name);
        return false;
    }

    _enabled.store(false, std::memory_order_release);
    LOG_INFO("Disabled \"{}\"", _name);
    return true;
}
