// Reading and writing the game's own data in guest RAM (see guest_ram.h).
#include "guest_ram.h"

#include "ps2_runtime.h"

#include <cstring>

namespace reunite::guest
{
    namespace
    {
        bool inRam(uint32_t &address, uint32_t size = sizeof(uint32_t))
        {
            address &= 0x1FFFFFFFu;
            return address <= PS2_RAM_SIZE - size;
        }

        // A bound for a sane stack: the games' deepest seen is a handful (a level, a pause state, a dialog).
        constexpr uint32_t kMaxStateDepth = 16u;
    }

    uint32_t readWord(const uint8_t *rdram, uint32_t address)
    {
        if (!inRam(address))
            return 0u;
        uint32_t value;
        std::memcpy(&value, rdram + address, sizeof(value));
        return value;
    }

    uint16_t readHalf(const uint8_t *rdram, uint32_t address)
    {
        if (!inRam(address, sizeof(uint16_t)))
            return 0u;
        uint16_t value;
        std::memcpy(&value, rdram + address, sizeof(value));
        return value;
    }

    uint8_t readByte(const uint8_t *rdram, uint32_t address)
    {
        return inRam(address, 1u) ? rdram[address] : 0u;
    }

    float readFloat(const uint8_t *rdram, uint32_t address)
    {
        const uint32_t bits = readWord(rdram, address);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    void writeWord(uint8_t *rdram, uint32_t address, uint32_t value)
    {
        if (inRam(address))
            std::memcpy(rdram + address, &value, sizeof(value));
    }

    void writeHalf(uint8_t *rdram, uint32_t address, uint16_t value)
    {
        if (inRam(address, sizeof(uint16_t)))
            std::memcpy(rdram + address, &value, sizeof(value));
    }

    void writeByte(uint8_t *rdram, uint32_t address, uint8_t value)
    {
        if (inRam(address, 1u))
            rdram[address] = value;
    }

    void writeFloat(uint8_t *rdram, uint32_t address, float value)
    {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        writeWord(rdram, address, bits);
    }

    bool inRamRange(uint32_t address, uint32_t size)
    {
        return size <= PS2_RAM_SIZE && inRam(address, size);
    }

    uint32_t topState(const uint8_t *rdram, uint32_t managerPointer)
    {
        const uint32_t manager = readWord(rdram, managerPointer);
        if (manager == 0u)
            return 0u;
        const uint32_t depth = readWord(rdram, manager + 4u);
        if (depth == 0u || depth > kMaxStateDepth)
            return 0u;
        return readWord(rdram, manager + 4u + 4u * depth);
    }

    uint32_t topStateVtable(const uint8_t *rdram, uint32_t managerPointer)
    {
        const uint32_t state = topState(rdram, managerPointer);
        return state == 0u ? 0u : readWord(rdram, state);
    }
}
