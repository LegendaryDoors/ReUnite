// Reading and writing the game's own data in guest RAM, for ReUnite's enhancements (the game layers in games/<game>/src).
// Addresses may carry kseg bits (0x20000000 uncached, 0x80000000...): they are masked off.
#pragma once

#include <cstdint>

namespace reunite::guest
{
    // Guest RAM words, halfwords and bytes (0 outside RAM); the writes ignore addresses outside RAM.
    uint32_t readWord(const uint8_t *rdram, uint32_t address);
    uint16_t readHalf(const uint8_t *rdram, uint32_t address);
    uint8_t readByte(const uint8_t *rdram, uint32_t address);
    float readFloat(const uint8_t *rdram, uint32_t address);
    void writeWord(uint8_t *rdram, uint32_t address, uint32_t value);
    void writeHalf(uint8_t *rdram, uint32_t address, uint16_t value);
    void writeByte(uint8_t *rdram, uint32_t address, uint8_t value);
    void writeFloat(uint8_t *rdram, uint32_t address, float value);
    // `size` bytes from `address` (its kseg bits ignored) are in guest RAM.
    bool inRamRange(uint32_t address, uint32_t size);

    // Blue Tongue's engine keeps the application's states on a stack: the state manager (a pointer to it at
    // `managerPointer`) holds at +4 the depth, then one word per state, the top one last; a state's vtable is its +0.
    // The state on top and its vtable (0 before there is one, or when the stack reads as corrupt).
    uint32_t topState(const uint8_t *rdram, uint32_t managerPointer);
    uint32_t topStateVtable(const uint8_t *rdram, uint32_t managerPointer);
}
