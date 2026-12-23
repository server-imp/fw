#include "logger.hpp"

const char* logging::logLevelToString(const LogLevel level)
{
    switch (level)
    {
    case LogLevel::Debug:
        return " DBG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warning:
        return "WARN";
    case LogLevel::Error:
        return " ERR";
    default:
        return " UNK";
    }
}

logging::Logger* logging::Logger::_instance = nullptr;

logging::Logger* logging::Logger::instance()
{
    return _instance;
}

logging::Logger::Logger(const std::string&           name,
                        const std::filesystem::path& path,
                        const LogLevel               level,
                        const bool                   console)
{
    _name = name;
    _path = path;

    if (!std::filesystem::exists(path.parent_path()))
    {
        std::filesystem::create_directories(path.parent_path());
    }

    _file.open(_path, std::ios::trunc);
    _level    = level;
    _instance = this;

    _flushThread = std::thread(
        [this]()
        {
            std::unique_lock lock(_mutex);
            while (!_flushStopping)
            {
                if (_flushCondition.wait_for(lock,
                                             std::chrono::milliseconds(250),
                                             [this]()
                                             {
                                                 return _flushStopping;
                                             }))
                {
                    break;
                }

                if (_dirty)
                {
                    _file.flush();
                    _dirty = false;
                }
            }
        });

    if (console)
    {
        setConsole(true);
    }

    if (instance())
    {
        instance()->log(LogLevel::Debug,
                        "[{}:{}\t{}()]\t"
                        "Initialized",
                        util::getFileName(__FILE__),
                        __LINE__,
                        __func__);
    }
}

logging::Logger::~Logger()
{
    if (_instance == this)
    {
        _instance = nullptr;
    }

    {
        std::lock_guard lock(_mutex);
        _flushStopping = true;
    }
    _flushCondition.notify_all();
    if (_flushThread.joinable())
    {
        _flushThread.join();
    }

    setConsole(false);

    _file.flush();
    _file.close();
}

void logging::Logger::setLevel(const LogLevel level)
{
    this->_level = level;
}

logging::LogLevel logging::Logger::level() const
{
    return this->_level;
}

void logging::Logger::registerCallback(const LogCallback& callback)
{
    std::lock_guard lock(_mutex);

    _callbacks.push_back(callback);

    // post all recent entries to the new callback
    for (const auto& entry : _recentEntries)
    {
        callback(entry);
    }
}

void logging::Logger::unregisterCallback(const LogCallback& callback)
{
    std::lock_guard lock(_mutex);

    std::erase_if(_callbacks,
                  [&](const LogCallback& cb)
                  {
                      return cb.target<void(const LogEntry&)>() == callback.target<void(const LogEntry&)>();
                  });
}

bool logging::Logger::setConsole(const bool value)
{
    if (value && _hConsole)
    {
        return true;
    }
    if (!value && !_hConsole)
    {
        return true;
    }

    if (value)
    {
        if (!_consoleCreated)
        {
            _consoleCreated = AllocConsole();
            if (_consoleCreated)
            {
                SetConsoleOutputCP(CP_UTF8);
                SetConsoleTitleA(_name.c_str());
            }
        }

        _hConsole = GetStdHandle(STD_OUTPUT_HANDLE);
        if (_hConsole)
        {
            for (const auto& entry : _recentEntries)
            {
                printLogEntry(entry, false);
            }
        }

        return _hConsole;
    }

    if (_consoleCreated)
    {
        _consoleCreated = !FreeConsole();
    }

    _hConsole = nullptr;
    return true;
}

void logging::Logger::runCallbacks(const LogEntry& entry) const
{
    for (const auto& callback : _callbacks)
    {
        callback(entry);
    }
}

void logging::Logger::printLogEntry(const LogEntry& entry, const bool toFile)
{
    const auto formatted = std::format("{} [{}] {}\n", entry.timestamp, logLevelToString(entry.level), entry.message);

    if (toFile)
    {
        _file << formatted.c_str();
        _dirty = true;

        // Flush errors immediately so they survive a crash, but let normal logs
        // buffer and be written periodically by the flush thread.
        if (entry.level >= LogLevel::Error)
        {
            _file.flush();
            _dirty = false;
        }
    }

    WriteConsole(_hConsole, formatted.c_str(), formatted.size(), nullptr, nullptr);
}
