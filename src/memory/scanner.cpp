#include "scanner.hpp"
#include <psapi.h>
#include "../logger.hpp"
#include "pattern.hpp"
#include "util.hpp"

bool memory::Scanner::findPattern(const Range&                range,
                                  const std::vector<uint8_t>& data,
                                  const std::vector<uint8_t>& mask,
                                  Handle&                     result)
{
    LOG_DBG("Looking for pattern in range [{}, {}]", range.start().formatted(), range.end().formatted());

    const size_t patternSize = data.size();
    const size_t rangeSize   = range.size();

    if (patternSize == 0)
    {
        LOG_DBG("Empty pattern");
        return false;
    }

    if (rangeSize < patternSize)
    {
        LOG_DBG("Pattern exceeds memory range");
        return false;
    }

    if (mask.size() != patternSize)
    {
        LOG_DBG("Mask size does not match pattern size");
        return false;
    }

    const uint8_t* start  = range.start().to_ptr<uint8_t*>();
    const size_t   stopAt = rangeSize - patternSize;

    // Find the longest contiguous run of fixed bytes and use it as an anchor.
    // memchr is vectorized in the CRT, so this avoids touching every byte of the
    // range in the common case where the anchor's first byte is uncommon.
    size_t anchorOffset = 0;
    size_t anchorLength = 0;
    for (size_t i = 0; i < patternSize;)
    {
        if (!mask[i])
        {
            ++i;
            continue;
        }

        const size_t runStart = i;
        while (i < patternSize && mask[i])
        {
            ++i;
        }

        const size_t runLength = i - runStart;
        if (runLength > anchorLength)
        {
            anchorOffset = runStart;
            anchorLength = runLength;
        }
    }

    if (anchorLength == 0)
    {
        // Pattern consists entirely of wildcards.
        result = range.start();
        LOG_DBG("Found pattern at {}", result.formatted());
        return true;
    }

    const auto* searchBegin = start + anchorOffset;
    const auto* searchEnd   = start + stopAt + anchorOffset + 1;

    while (searchBegin < searchEnd)
    {
        const auto* hit = static_cast<const uint8_t*>(
            std::memchr(searchBegin, data[anchorOffset], static_cast<size_t>(searchEnd - searchBegin)));
        if (!hit)
        {
            break;
        }

        const size_t candidate = static_cast<size_t>(hit - start) - anchorOffset;

        auto match = true;
        if (anchorLength > 1 && std::memcmp(hit + 1, data.data() + anchorOffset + 1, anchorLength - 1) != 0)
        {
            match = false;
        }

        if (match)
        {
            for (size_t j = 0; j < patternSize; ++j)
            {
                if (!mask[j])
                {
                    continue;
                }

                if (start[candidate + j] != data[j])
                {
                    match = false;
                    break;
                }
            }
        }

        if (match)
        {
            result = range.start().add(static_cast<ptrdiff_t>(candidate));
            LOG_DBG("Found pattern at {}", result.formatted());
            return true;
        }

        searchBegin = hit + 1;
    }

    LOG_DBG("Could not find pattern");
    return false;
}

bool memory::Scanner::findString(const std::string& string, const Range& range, Handle& result)
{
    LOG_DBG("Looking for {}", string);
    if (string.empty())
    {
        return false;
    }

    const char*  start = range.start().to_ptr<char*>();
    const size_t n     = range.size();
    const size_t len   = string.size();

    if (len > n)
    {
        LOG_DBG("String length exceeds memory range");
        return false;
    }

    for (size_t i = 0; i <= n - len; ++i)
    {
        if (start[i] == string[0])
        {
            auto match = true;
            for (size_t j = 1; j < len; ++j)
            {
                if (start[i + j] != string[j])
                {
                    match = false;
                    break;
                }
            }
            if (match)
            {
                result = Handle(reinterpret_cast<uintptr_t>(start) + i);
                LOG_DBG("Found string at {}", result.formatted());
                return true;
            }
        }
    }

    LOG_DBG("Could not find string");
    return false;
}

bool memory::Scanner::findWstring(const std::wstring& string, const Range& range, Handle& result)
{
    LOG_DBG("Looking for {}", util::wstringToString(string));
    if (string.empty())
    {
        return false;
    }

    const auto   start = range.start().to_ptr<wchar_t*>();
    const size_t n     = range.size() / sizeof(wchar_t);
    const size_t len   = string.size();

    if (len > n)
    {
        LOG_DBG("String length exceeds memory range");
        return false;
    }

    for (size_t i = 0; i <= n - len; ++i)
    {
        if (start[i] == string[0])
        {
            auto match = true;
            for (size_t j = 1; j < len; ++j)
            {
                if (start[i + j] != string[j])
                {
                    match = false;
                    break;
                }
            }
            if (match)
            {
                result = Handle(start + i);
                LOG_DBG("Found string at {}", result.formatted());
                return true;
            }
        }
    }

    LOG_DBG("Could not find string");
    return false;
}

bool memory::Scanner::findWstringReference(const std::wstring& string, Handle& result)
{
    LOG_DBG("Looking for {}", util::wstringToString(string));

    if (string.empty())
    {
        LOG_DBG("Invalid string");
        return false;
    }

    const auto hModule = GetModuleHandleA(nullptr);
    MODULEINFO mi {};
    if (!GetModuleInformation(GetCurrentProcess(), hModule, &mi, sizeof(mi)))
    {
        LOG_DBG("Could not get module information: {:08X}", GetLastError());
        return false;
    }

    const uint8_t* base    = reinterpret_cast<uint8_t*>(hModule);
    const size_t   imgSize = mi.SizeOfImage;
    const auto*    text    = reinterpret_cast<const uint8_t*>(string.data());
    const size_t   len     = string.size() * sizeof(wchar_t);

    if (len == 0 || len > imgSize)
    {
        return false;
    }

    for (size_t i = 0; i <= imgSize - len; ++i)
    {
        if (memcmp(base + i, text, len) != 0)
        {
            continue;
        }

        const uint8_t* strAddr = base + i;

        // scan for LEA instructions referencing strAddr
        for (size_t j = 0; j + 7 < imgSize; ++j)
        {
            const uint8_t* insn = base + j;

            if (insn[0] != 0x48 || insn[1] != 0x8D) // REX.W + LEA
            {
                continue;
            }

            if (const uint8_t modrm = insn[2]; (modrm & 0xC7) != 0x05) // mod=00, rm=101
            {
                continue;
            }

            if (const int32_t disp = *reinterpret_cast<const int32_t*>(insn + 3); insn + 7 + disp == strAddr)
            {
                result = Handle(const_cast<uint8_t*>(insn));
                LOG_DBG("Found reference at {}", result.formatted());
                return true;
            }
        }
        // continue checking other occurrences if no reference found
    }

    LOG_DBG("Could not find reference");
    return false;
}
