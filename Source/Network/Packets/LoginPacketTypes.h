#ifndef RAGNAROK_SOURCE_NETWORK_PACKETS_LOGINPACKETTYPES_H
#define RAGNAROK_SOURCE_NETWORK_PACKETS_LOGINPACKETTYPES_H

#include <cstddef>
#include <cstdint>

struct ServerAddress {
  /* 0000 */ std::uint32_t ip;
  /* 0004 */ std::int16_t port;
  /* 0006 */ char name[20];
  /* 001A */ std::uint16_t userCount;
  /* 001C */ std::int16_t state;
  /* 001E */ std::int16_t property;
};

struct ServerAddress2 {
  /* 0000 */ ServerAddress address;
  /* 0020 */ char domain[128];
};

#pragma pack(push, 1)
struct AcceptLoginPacket {
  /* 0000 */ std::int16_t id;
  /* 0002 */ std::uint16_t length;
  /* 0004 */ int authCode;
  /* 0008 */ std::uint32_t aid;
  /* 000C */ int userLevel;
  /* 0010 */ std::uint32_t lastLoginIp;
  /* 0014 */ char lastLoginTime[26];
  /* 002E */ unsigned char sex;
  /* 002F */ unsigned char body[1];
};

struct RefuseLoginPacket {
  /* 0000 */ std::int16_t id;
  /* 0002 */ unsigned char result;
  /* 0003 */ char blockDate[20];
};

struct CharServerEnterPacket {
  /* 0000 */ std::int16_t id;
  /* 0002 */ std::uint32_t aid;
  /* 0006 */ int authCode;
  /* 000A */ int userLevel;
  /* 000E */ std::uint16_t clientType;
  /* 0010 */ unsigned char sex;
};

struct SelectCharacterPacket {
  /* 0000 */ std::int16_t id;
  /* 0002 */ unsigned char slot;
};
#pragma pack(pop)

static_assert(sizeof(ServerAddress) == 0x20);
static_assert(sizeof(ServerAddress2) == 0xA0);
static_assert(sizeof(CharServerEnterPacket) == 0x11);
static_assert(sizeof(SelectCharacterPacket) == 3);

#ifdef KOERO_LEGACY
#include "Network/Packets/PacketId.h"

#include <charconv>
#include <cstring>
#include <span>
#include <string_view>

enum class KoeROReplyStatus { Pending, Ready, Invalid, Unsupported };

struct KoeROReplyFrame {
  KoeROReplyStatus status;
  std::uint16_t id = 0;
  std::uint16_t length = 0;
};

inline KoeROReplyFrame InspectKoeROVariableList(std::span<const char> input, std::uint16_t id, std::size_t headerSize,
                                               std::size_t recordSize, std::size_t capacity) {
  std::uint16_t length;
  if (input.size() < sizeof(id) + sizeof(length)) {
    return {KoeROReplyStatus::Pending, id};
  }
  std::memcpy(&length, input.data() + sizeof(id), sizeof(length));
  if (length < headerSize || (length - headerSize) % recordSize != 0 || (length - headerSize) / recordSize > capacity) {
    return {KoeROReplyStatus::Invalid, id, length};
  }
  return {input.size() >= length ? KoeROReplyStatus::Ready : KoeROReplyStatus::Pending, id, length};
}

inline KoeROReplyFrame InspectKoeROAccountReply(std::span<const char> input, std::size_t capacity) {
  static_assert(offsetof(AcceptLoginPacket, body) == 0x2F);
  static_assert(sizeof(RefuseLoginPacket) == 0x17);
  if (input.size() < sizeof(std::uint16_t)) {
    return {KoeROReplyStatus::Pending};
  }
  std::uint16_t id;
  std::memcpy(&id, input.data(), sizeof(id));
  if (id == ID_AC_ACCEPT_LOGIN) {
    return InspectKoeROVariableList(input, id, offsetof(AcceptLoginPacket, body), sizeof(ServerAddress), capacity);
  } else if (id != ID_AC_REFUSE_LOGIN) {
    return {KoeROReplyStatus::Unsupported, id};
  }
  constexpr std::uint16_t length = sizeof(RefuseLoginPacket);
  return {input.size() >= length ? KoeROReplyStatus::Ready : KoeROReplyStatus::Pending, id, length};
}

inline int DecodeKoeROAcceptLogin(std::span<const char> input, AcceptLoginPacket& header, std::span<ServerAddress2> servers) {
  const auto reply = InspectKoeROAccountReply(input, servers.size());
  if (reply.status != KoeROReplyStatus::Ready || reply.id != ID_AC_ACCEPT_LOGIN) {
    return -1;
  }
  constexpr auto headerSize = offsetof(AcceptLoginPacket, body);
  std::memcpy(&header, input.data(), headerSize);
  const auto count = (reply.length - headerSize) / sizeof(ServerAddress);
  for (std::size_t index = 0; index < count; ++index) {
    servers[index] = {};
    std::memcpy(&servers[index].address, input.data() + headerSize + index * sizeof(ServerAddress), sizeof(ServerAddress));
  }
  return static_cast<int>(count);
}

inline CharServerEnterPacket MakeKoeROCharacterEnter(std::uint32_t aid, int authCode, int userLevel, unsigned char sex) {
  return {ID_CH_ENTER, aid, authCode, userLevel, 0, static_cast<unsigned char>(sex & 1)};
}

#pragma pack(push, 1)
struct KoeROCharacterRecord {
  /* 0000 */ std::uint32_t gid;
  /* 0004 */ unsigned char unused_0004[46];
  /* 0032 */ std::int16_t speed;
  /* 0034 */ std::int16_t job;
  /* 0036 */ std::int16_t head;
  /* 0038 */ unsigned char unused_0038[2];
  /* 003A */ std::uint16_t level;
  /* 003C */ unsigned char unused_003C[10];
  /* 0046 */ std::int16_t headPalette;
  /* 0048 */ unsigned char unused_0048[2];
  /* 004A */ char name[24];
  /* 0062 */ unsigned char stats[6];
  /* 0068 */ std::uint16_t slot;
};

struct KoeROZoneNoticePacket {
  /* 0000 */ std::uint16_t id;
  /* 0002 */ std::uint32_t gid;
  /* 0006 */ char mapName[16];
  /* 0016 */ std::uint32_t ip;
  /* 001A */ std::uint16_t port;
};

struct KoeROMapEnterPacket {
  /* 0000 */ std::uint16_t id;
  /* 0002 */ char padding_0002[7];
  /* 0009 */ std::uint32_t aid;
  /* 000D */ char padding_000D[8];
  /* 0015 */ std::uint32_t gid;
  /* 0019 */ char padding_0019[3];
  /* 001C */ int authCode;
  /* 0020 */ std::uint32_t clientTime;
  /* 0024 */ unsigned char sex;
};

struct KoeROMapAcceptPacket {
  /* 0000 */ std::uint16_t id;
  /* 0002 */ std::uint32_t serverTime;
  /* 0006 */ unsigned char position[3];
  /* 0009 */ unsigned char unused_0009[2];
};
#pragma pack(pop)

static_assert(sizeof(KoeROCharacterRecord) == 106);
static_assert(sizeof(KoeROZoneNoticePacket) == 28);
static_assert(sizeof(KoeROMapEnterPacket) == 37);
static_assert(sizeof(KoeROMapAcceptPacket) == 11);
constexpr std::uint16_t kKoeROMapEnterId = 0x009b;
constexpr std::size_t kKoeROCharacterListHeaderSize = 24;
constexpr std::size_t kKoeROBlockedCharacterHeaderSize = 4;
constexpr std::size_t kKoeROBlockedCharacterRecordSize = 24;

inline KoeROReplyFrame InspectKoeROCharacterReply(std::span<const char> input, std::size_t capacity) {
  std::uint16_t id;
  if (input.size() < sizeof(id)) {
    return {KoeROReplyStatus::Pending};
  }
  std::memcpy(&id, input.data(), sizeof(id));
  std::uint16_t length;
  switch (id) {
  case ID_HC_ACCEPT_ENTER:
    return InspectKoeROVariableList(input, id, kKoeROCharacterListHeaderSize, sizeof(KoeROCharacterRecord), capacity);
  case ID_HC_BLOCK_CHARACTER:
    return InspectKoeROVariableList(input, id, kKoeROBlockedCharacterHeaderSize, kKoeROBlockedCharacterRecordSize, capacity);
  case ID_HC_REFUSE_ENTER:
    length = 3;
    break;
  case ID_HC_NOTIFY_ZONESVR:
    length = sizeof(KoeROZoneNoticePacket);
    break;
  default:
    return {KoeROReplyStatus::Unsupported, id};
  }
  return {input.size() >= length ? KoeROReplyStatus::Ready : KoeROReplyStatus::Pending, id, length};
}

inline int DecodeKoeROCharacterList(std::span<const char> input, std::span<KoeROCharacterRecord> characters) {
  const auto reply = InspectKoeROCharacterReply(input, characters.size());
  if (reply.status != KoeROReplyStatus::Ready || reply.id != ID_HC_ACCEPT_ENTER) {
    return -1;
  }
  const std::size_t recordsSize = reply.length - kKoeROCharacterListHeaderSize;
  const auto count = recordsSize / sizeof(KoeROCharacterRecord);
  bool seenSlots[256]{};
  const char* record = input.data() + kKoeROCharacterListHeaderSize;
  for (auto& character : characters.first(count)) {
    std::memcpy(&character, record, sizeof(character));
    if (character.slot >= std::size(seenSlots) || seenSlots[character.slot]) {
      return -1;
    }
    seenSlots[character.slot] = true;
    record += sizeof(character);
  }
  return static_cast<int>(count);
}

inline SelectCharacterPacket MakeKoeROCharacterSelection(std::uint16_t slot) {
  return {ID_CH_SELECT_CHAR, static_cast<unsigned char>(slot)};
}

template<typename Clock>
KoeROMapEnterPacket MakeKoeROMapEnter(std::uint32_t aid, std::uint32_t gid, int authCode, unsigned char sex, Clock ticks) {
  KoeROMapEnterPacket packet{};
  const auto fillPadding = [&ticks](auto& padding) {
    const auto length = std::size(padding);
    const std::uint32_t first = ticks();
    const std::uint32_t second = ticks();
    char hex[8];
    const auto digits = std::to_chars(hex, hex + sizeof(hex), (first >> length) ^ second, 16);
    const char* digit = digits.ptr - 1;
    for (std::size_t index = 0; index < length - 1; ++index) {
      padding[index] = *digit;
      if (digit != hex) {
        --digit;
      } else {
        digit = digits.ptr - 1; // The original repeats the last hexadecimal digit after exhausting the string.
        std::memset(padding + index + 1, *digit, length - index - 2);
        break;
      }
    }
  };
  packet.id = kKoeROMapEnterId;
  fillPadding(packet.padding_0002);
  fillPadding(packet.padding_000D);
  fillPadding(packet.padding_0019);
  packet.aid = aid;
  packet.gid = gid;
  packet.authCode = authCode;
  packet.clientTime = ticks();
  packet.sex = sex & 1;
  return packet;
}

inline KoeROReplyFrame InspectKoeROMapReply(std::span<const char> input) {
  std::uint16_t id;
  if (input.size() < sizeof(id)) {
    return {KoeROReplyStatus::Pending};
  }
  std::memcpy(&id, input.data(), sizeof(id));
  std::uint16_t length;
  switch (id) {
  case ID_ZC_ACCEPT_ENTER:
    length = sizeof(KoeROMapAcceptPacket);
    break;
  case ID_ZC_REFUSE_ENTER:
  case ID_SC_NOTIFY_BAN:
    length = 3;
    break;
  default:
    return {KoeROReplyStatus::Unsupported, id};
  }
  return {input.size() >= length ? KoeROReplyStatus::Ready : KoeROReplyStatus::Pending, id, length};
}

struct KoeROMapSpawn {
  int x;
  int y;
  int direction;
};

inline KoeROMapSpawn DecodeKoeROMapSpawn(const KoeROMapAcceptPacket& packet) {
  const auto& position = packet.position;
  return {(position[0] << 2) | (position[1] >> 6), ((position[1] & 0x3f) << 4) | (position[2] >> 4), position[2] & 0x0f};
}

inline std::string_view KoeROMapBaseName(std::string_view name) {
  name = name.substr(0, name.find('\0'));
  if (name.size() <= 4 || name.size() > 16 || !(name.ends_with(".gat") || name.ends_with(".GAT"))) {
    return {};
  }
  name.remove_suffix(4);
  if (name.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_@-") != std::string_view::npos) {
    return {};
  }
  return name;
}

inline std::string_view KoeROMapBaseName(const char (&encoded)[16]) {
  return KoeROMapBaseName(std::string_view(encoded, sizeof(encoded)));
}
#endif

#endif
