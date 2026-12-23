#include "range.hpp"
#include <psapi.h>

memory::Range::Range(const char* moduleName)
{
    const auto hModule = GetModuleHandleA(moduleName);
    MODULEINFO moduleInfo {};

    if (!GetModuleInformation(GetCurrentProcess(), hModule, &moduleInfo, sizeof(moduleInfo)))
    {
        return;
    }

    this->_start = Handle(moduleInfo.lpBaseOfDll);
    this->_end   = _start.add(moduleInfo.SizeOfImage);
    this->_size  = moduleInfo.SizeOfImage;
}

memory::Range::Range(const Handle& start, const size_t size) : _start(start), _size(size)
{
    _end = Handle(start).add(static_cast<ptrdiff_t>(size));
}

memory::Range::Range(const Handle& start, const Handle& end) : _start(start), _end(end)
{
    _size = _end.raw() - _start.raw();
}

memory::Range::Range(const uintptr_t start, const size_t size) : _start(start), _size(size)
{
    _end = Handle(start).add(static_cast<ptrdiff_t>(size));
}

const memory::Handle& memory::Range::start() const
{
    return _start;
}

const memory::Handle& memory::Range::end() const
{
    return _end;
}

const size_t& memory::Range::size() const
{
    return _size;
}

bool memory::Range::contains(const Handle& address) const
{
    return _start <= address && address < _end.raw();
}

bool memory::Range::contains(const uintptr_t address) const
{
    return _start <= address && address < _end.raw();
}

bool memory::Range::contains(const std::vector<Range>& ranges, const Handle& address)
{
    return std::ranges::any_of(ranges,
                               [&address](const Range& range)
                               {
                                   return range.contains(address);
                               });
}

bool memory::Range::contains(const std::vector<Range>& ranges, uintptr_t address)
{
    return std::ranges::any_of(ranges,
                               [&address](const Range& range)
                               {
                                   return range.contains(address);
                               });
}

bool memory::Range::operator<(const Range& other) const noexcept
{
    return _start < other._start;
}

bool memory::Range::operator==(const Range& other) const noexcept
{
    return _start == other._start && _end == other._end;
}
