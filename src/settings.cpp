#include "settings.hpp"

#include <nlohmann/json.hpp>

#include "logger.hpp"
#include "util.hpp"

nlohmann::ordered_json fw::Settings::serialize() const
{
    nlohmann::ordered_json json;

    if (const auto ownName = name(); !ownName.empty())
    {
        json["name"] = ownName;
    }

    for (const auto& setting : _settings)
    {
        std::visit(
            [&json](auto&& value)
            {
                json[value->name()] = value->get();
            },
            setting);
    }

    const auto children = childPointers();
    if (children.empty())
    {
        return json;
    }

    json["children"] = nlohmann::json::array();
    for (const auto* child : children)
    {
        auto j = child->serialize();
        json["children"].push_back(j);
    }

    return json;
}

void fw::Settings::deserialize(const nlohmann::ordered_json& json)
{
    auto setKey = [&](const std::string& key, const nlohmann::json& value)
    {
        for (auto& setting : _settings)
        {
            auto stop = false;
            std::visit(
                [&](auto&& s)
                {
                    if (util::equalsIgnoreCase(s->name(), key))
                    {
                        s->set(value, false);
                        stop = true;
                    }
                },
                setting);

            if (stop)
            {
                return;
            }
        }
    };

    auto updateExistingChild = [&](const std::string& name, const nlohmann::ordered_json& json)
    {
        for (auto* child : childPointers())
        {
            const auto childName = child->name();
            if (childName.empty())
            {
                continue;
            }

            if (util::equalsIgnoreCase(childName, name))
            {
                child->deserialize(json);
                return true;
            }
        }

        return false;
    };

    if (json.contains("children") && json["children"].is_array())
    {
        for (auto& childJson : json["children"])
        {
            auto name = childJson.value("name", "");
            if (name.empty())
            {
                continue;
            }

            if (!updateExistingChild(name, childJson))
            {
                auto child = createChild(childJson.value("name", ""));
                child->deserialize(childJson);
                appendChild(std::move(child));
            }
        }
    }

    for (auto it = json.begin(); it != json.end(); ++it)
    {
        if (it.key() == "children" || it.key() == "name")
        {
            continue;
        }
        setKey(it.key(), it.value());
    }
}

fw::Settings::Settings(Settings* owner, std::string name, std::filesystem::path filePath)
{
    _owner    = owner;
    _name     = std::move(name);
    _filePath = std::move(filePath);
}

void fw::Settings::needSave()
{
    std::lock_guard lock(_mutex);

    if (_owner && _owner != this)
    {
        _owner->needSave();
        return;
    }

    _needSave = true;
}

void fw::Settings::save(const bool force)
{
    std::lock_guard lock(_mutex);

    if (!_needSave && !force)
    {
        return;
    }

    _needSave = false;

    if (_owner && _owner != this)
    {
        _owner->save(force);
        return;
    }

    // Replace invalid UTF-8 (e.g. in a profile name) instead of throwing.
    util::writeFileAtomic(_filePath, serialize().dump(2, ' ', false, nlohmann::json::error_handler_t::replace));
}

void fw::Settings::load()
{
    std::unique_lock lock(_mutex);

    _loaded = false;
    if (_owner && _owner != this)
    {
        lock.unlock();
        _owner->load();
        lock.lock();
        _loaded = _owner->loaded();
        return;
    }

    std::ifstream ifs(_filePath);
    if (!ifs.is_open())
    {
        LOG_WARN("Failed to open settings file, re-saving current state");
        util::backupFile(_filePath);
        lock.unlock();
        save(true);
        _loaded = true;
        return;
    }

    const auto json = nlohmann::ordered_json::parse(ifs, nullptr, false);
    if (json.is_discarded() || !json.is_object() || json.empty() || json.is_null())
    {
        LOG_WARN("Failed to parse settings file, re-saving current state");
        ifs.close();
        util::backupFile(_filePath);
        lock.unlock();
        save(true);
        _loaded = true;
        return;
    }

    try
    {
        deserialize(json);
        LOG_INFO("Loaded settings");
        _loaded = true;
    }
    catch (const std::exception&)
    {
        LOG_WARN("Failed to deserialize settings, re-saving current state");
        ifs.close();
        util::backupFile(_filePath);
        lock.unlock();
        save(true);
        _loaded = true;
    }
}

void fw::Settings::copyValuesFrom(const Settings& other)
{
    for (auto& setting : _settings)
    {
        std::visit(
            [&other](auto& target)
            {
                for (const auto& candidate : other._settings)
                {
                    const auto* source = std::get_if<std::decay_t<decltype(target)>>(&candidate);
                    if (source && (*source)->name() == target->name())
                    {
                        target->copyValueFrom(**source);
                        return;
                    }
                }
            },
            setting);
    }
}

bool fw::Settings::loaded() const
{
    return _loaded;
}

std::string fw::Settings::name() const
{
    std::lock_guard lock(_nameMutex);
    return _name;
}

void fw::Settings::setName(const std::string& name)
{
    {
        std::lock_guard lock(_nameMutex);
        _name = name;
    }
    needSave();
}

std::vector<fw::SettingVariant>& fw::Settings::settings()
{
    return _settings;
}

void fw::Settings::appendChild(std::unique_ptr<Settings> child)
{
    std::lock_guard lock(_childrenMutex);
    _children.push_back(std::move(child));
}

bool fw::Settings::retireChild(const std::string& name)
{
    for (const auto* child : childPointers())
    {
        if (child->name() != name)
        {
            continue;
        }

        std::lock_guard lock(_childrenMutex);
        const auto      it = std::ranges::find(_children, child, &std::unique_ptr<Settings>::get);
        if (it == _children.end())
        {
            return false;
        }
        _retiredChildren.push_back(std::move(*it));
        _children.erase(it);
        return true;
    }
    return false;
}

std::vector<fw::Settings*> fw::Settings::childPointers() const
{
    std::lock_guard        lock(_childrenMutex);
    std::vector<Settings*> result;
    result.reserve(_children.size());
    for (const auto& child : _children)
    {
        result.push_back(child.get());
    }
    return result;
}

size_t fw::Settings::childCount() const
{
    std::lock_guard lock(_childrenMutex);
    return _children.size();
}

std::string fw::Settings::childName(const size_t index) const
{
    const auto children = childPointers();
    return index < children.size() ? children[index]->name() : std::string {};
}

std::vector<std::string> fw::Settings::childNames() const
{
    std::vector<std::string> result;
    for (const auto* child : childPointers())
    {
        result.push_back(child->name());
    }
    return result;
}
