// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2025 Electronic Arts Inc.; 2026 OpenTS contributors
// From OpenTS TibSun code/crc.h. EA's GPL Section 7 terms apply (COPYING.md).
#pragma once

#include <cstdlib>
#define CRC32(c, crc)                                                                              \
    (CRC::_Table[((unsigned int)(crc) ^ (c)) & 0xFFL] ^ (((crc) >> 8) & 0x00FFFFFFL))
class CRC
{
    static unsigned int _Table[256];

  public:
    static unsigned int Memory(unsigned char *data, unsigned int length, unsigned int crc = 0);
    static unsigned int String(const char *string, unsigned int crc = 0);
};
class CRCEngine
{
  public:
    CRCEngine(int initial = 0) : CRC(initial), Index(0) { StagingBuffer.Composite = 0; };
    int operator()(void) const { return (Value()); };
    void operator()(char datum);
    void operator()(bool datum);
    void operator()(short datum);
    void operator()(int datum);
    void operator()(float datum);
    void operator()(double datum);
    void operator()(const char *buffer);
    int operator()(void const *buffer, int length);
    operator int(void) const { return (Value()); };

  protected:
    bool Buffer_Needs_Data(void) const { return (Index != 0); };
    int Value(void) const
    {
        if (Buffer_Needs_Data()) {
            ((CRCEngine *)this)->Add_Padding();
            int composite = StagingBuffer.Composite;
            return (CRC::Memory((unsigned char *)&composite, sizeof(StagingBuffer.Composite), CRC));
        }
        return (CRC);
    };
    void Submit(char datum)
    {
        if (!Buffer_Needs_Data()) {
            StagingBuffer.Composite = 0;
        }
        StagingBuffer.Buffer[Index++] = datum;
        if (Index == sizeof(int)) {
            // A full block has no padding byte to write.
            int composite = StagingBuffer.Composite;
            CRC = CRC::Memory((unsigned char *)&composite, sizeof(StagingBuffer.Composite), CRC);
            Index = 0;
        }
    }
    void Add_Padding(void)
    {
        StagingBuffer.Buffer[Index] = Index;
        for (unsigned int i = Index + 1; i < sizeof(int); i++) {
            StagingBuffer.Buffer[i] = StagingBuffer.Buffer[0];
        }
    }
    int CRC;
    int Index;
    union {
        int Composite;
        char Buffer[sizeof(int)];
    } StagingBuffer;
};
