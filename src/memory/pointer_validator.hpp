#ifndef FW_POINTER_VALIDATOR_HPP
#define FW_POINTER_VALIDATOR_HPP
#pragma once

#include "pch.hpp"

namespace memory
{
    class PointerValidator
    {
    private:
        struct CacheEntry
        {
            uint64_t expireTime {};
            bool     valid {};
        };

        // The game and render threads validate concurrently.
        std::mutex                                _mutex {};
        uint64_t                                  _currentTick {};
        uint32_t                                  _cacheDurationMs {};
        std::unordered_map<uintptr_t, CacheEntry> _cache {};
        size_t                                    _pageSize {};
        uintptr_t                                 _minimumApplicableAddress {};
        uintptr_t                                 _maximumApplicableAddress {};

        static bool probe(uintptr_t pointer);

        bool updateCacheItem(uintptr_t pointer, uint64_t expireTime, bool valid);

        PointerValidator();

    public:
        void updateTick();

        bool validate(uintptr_t pointer);

        bool validate(void* pointer);

        template<typename T>
        std::enable_if_t<std::is_pointer_v<T>, bool> dereference(T pointer, T* result);

        void clearCache();

        static PointerValidator& instance();
    };

    template<typename T>
    std::enable_if_t<std::is_pointer_v<T>, bool> PointerValidator::dereference(T pointer, T* result)
    {
        if (!validate(pointer))
        {
            return false;
        }

        *result = pointer;
        return true;
    }
} // namespace memory

#define VALIDATE(pointer)            memory::PointerValidator::instance().validate((uintptr_t)pointer)
#define DEREFERENCE(pointer, result) memory::PointerValidator::instance().dereference(pointer, result)

#endif // FW_POINTER_VALIDATOR_HPP
