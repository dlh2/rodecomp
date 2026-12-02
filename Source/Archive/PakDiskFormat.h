#ifndef RAGNAROK_SOURCE_ARCHIVE_PAKDISKFORMAT_H
#define RAGNAROK_SOURCE_ARCHIVE_PAKDISKFORMAT_H

#include <cstdint>

namespace myGPack {

  enum PakEntryFlags : std::uint8_t {
    PAK_ENTRY_FILE = 0x1,
    PAK_ENTRY_ENCRYPT_MIXED = 0x2,
    PAK_ENTRY_ENCRYPT_HEADER = 0x4,
    PAK_ENTRY_UNKNOWN_80 = 0x80,
  };

#pragma pack(push, 1)

  struct PakHeaderFile {
    /* 0000 */ char signature[16];
    /* 0010 */ std::uint8_t padding_0010[14];
    /* 001E */ std::uint32_t tableOffset;
    /* 0022 */ std::uint32_t seed;
    /* 0026 */ std::uint32_t entryCount;
    /* 002A */ std::uint32_t version;
  };

  struct PakTableFile {
    /* 0000 */ std::uint32_t compressedSize;
    /* 0004 */ std::uint32_t originalSize;
  };

  struct PakEntryFile {
    /* 0000 */ std::uint32_t compressedSize;
    /* 0004 */ std::uint32_t alignedSize;
    /* 0008 */ std::uint32_t originalSize;
    /* 000C */ std::uint8_t flags;
    /* 000D */ std::uint32_t dataOffset;
  };

#pragma pack(pop)

  static_assert(sizeof(PakHeaderFile) == 46);
  static_assert(sizeof(PakTableFile) == 8);
  static_assert(sizeof(PakEntryFile) == 17);

}

#endif
