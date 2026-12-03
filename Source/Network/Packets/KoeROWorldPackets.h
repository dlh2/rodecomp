#ifndef RAGNAROK_SOURCE_NETWORK_PACKETS_KOEROWORLDPACKETS_H
#define RAGNAROK_SOURCE_NETWORK_PACKETS_KOEROWORLDPACKETS_H

#include "Network/Packets/LoginPacketTypes.h"
#include "Network/Packets/NoticeEnums.h"

#include <algorithm>
#include <array>

inline constexpr std::uint16_t kKoeROWorldReady = ID_CZ_NOTIFY_ACTORINIT;
inline constexpr std::uint16_t kKoeROClassicStatLength = 14;
inline constexpr std::size_t kKoeROStandEntryLength = 54;
inline constexpr std::size_t kKoeROMapMoveLength = 22;

struct KoeROMapMove {
  std::string_view map;
  std::int16_t x;
  std::int16_t y;
};

inline KoeROMapMove DecodeKoeROMapMove(std::span<const char, kKoeROMapMoveLength> packet) {
  KoeROMapMove move{};
  move.map = KoeROMapBaseName(std::string_view(packet.data() + 2, 16));
  std::memcpy(&move.x, packet.data() + 18, sizeof(move.x));
  std::memcpy(&move.y, packet.data() + 20, sizeof(move.y));
  return move;
}

inline std::array<unsigned char, 55> MakeKoeROTypedStandEntry(
    std::span<const char, kKoeROStandEntryLength> packet) {
  // The classic layout omits objectType between the ID and the actor ID.
  std::array<unsigned char, 55> typed{};
  std::memcpy(typed.data(), packet.data(), 2);
  std::memcpy(typed.data() + 3, packet.data() + 2, packet.size() - 2);
  return typed;
}

inline constexpr std::uint16_t kKoeROMoveRequest = 0x00a7;
inline constexpr std::uint16_t kKoeROAttackRequest = 0x0190;

inline std::array<unsigned char, 18> MakeKoeROAttackRequest(std::uint32_t actor, std::uint64_t padding) {
  std::array<unsigned char, 18> packet{};
  std::memcpy(packet.data(), &kKoeROAttackRequest, sizeof(kKoeROAttackRequest));
  std::memcpy(packet.data() + 7, &actor, sizeof(actor));
  constexpr char hex[] = "0123456789abcdef";
  for (auto field : {std::span(packet).subspan(2, 4), std::span(packet).subspan(11, 5)}) {
    for (auto& byte : field) {
      byte = hex[padding & 15];
      padding >>= 4;
    }
  }
  // The final byte is the single-attack action (0).
  return packet;
}

inline std::array<unsigned char, 6> MakeKoeRONpcDialogResponse(std::uint16_t id, std::uint32_t actor) {
  std::array<unsigned char, 6> packet{};
  std::memcpy(packet.data(), &id, sizeof(id));
  std::memcpy(packet.data() + sizeof(id), &actor, sizeof(actor));
  return packet;
}

inline std::array<unsigned char, 7> MakeKoeRONpcAction(std::uint16_t id, std::uint32_t actor, std::uint8_t action) {
  const auto header = MakeKoeRONpcDialogResponse(id, actor);
  std::array<unsigned char, 7> packet{};
  std::copy(header.begin(), header.end(), packet.begin());
  packet.back() = action;
  return packet;
}

inline std::array<unsigned char, 15> MakeKoeROMoveRequest(int column, int row, std::uint64_t padding) {
  // KoeRO2.exe places the packed cell after the ten-byte padding field.
  std::array<unsigned char, 15> packet{};
  packet[0] = static_cast<unsigned char>(kKoeROMoveRequest);
  constexpr char hex[] = "0123456789abcdef";
  for (int offset = 2; offset < 11; ++offset) {
    packet[offset] = hex[padding & 15];
    padding >>= 4;
  }
  packet[12] = static_cast<unsigned char>(column >> 2);
  packet[13] = static_cast<unsigned char>(((column & 3) << 6) | (row >> 4));
  packet[14] = static_cast<unsigned char>((row & 15) << 4);
  return packet;
}

inline bool IsKoeROClassicStatPacket(std::span<const char> packet) {
  if (packet.size() != kKoeROClassicStatLength) {
    return false;
  }
  std::uint16_t id;
  std::int32_t stat;
  std::memcpy(&id, packet.data(), sizeof(id));
  std::memcpy(&stat, packet.data() + sizeof(id), sizeof(stat));
  return id == ID_ZC_COUPLESTATUS && stat >= SP_STR && stat <= SP_LUK;
}

inline KoeROReplyFrame InspectKoeROWorldPacket(std::span<const char> input) {
  std::uint16_t id;
  if (input.size() < sizeof(id)) {
    return {KoeROReplyStatus::Pending};
  }
  std::memcpy(&id, input.data(), sizeof(id));

  struct PacketLength {
    std::uint16_t id;
    std::uint16_t length;
  };
  // Server packet lengths written by the KoeRO2.exe registry at 0x41b3b0.
  // Keep the IDs ordered for lookup. Variable lengths follow the ID on the wire.
  constexpr std::uint16_t variable = 0;
  static constexpr PacketLength lengths[]{
    {0x0073, 11}, {0x0074, 3}, {0x0075, variable}, {0x0076, 9}, {0x0077, 5}, {0x0078, 54}, {0x0079, 53},
    {0x007a, 58}, {0x007b, 60}, {0x007c, 41}, {0x007f, 6}, {0x0080, 7}, {0x0081, 3}, {0x0083, 2}, {0x0084, 2},
    {0x0086, 16}, {0x0087, 12}, {0x0088, 10}, {0x008a, 29}, {0x008b, 23}, {0x008d, variable},
    {0x008e, variable}, {0x0091, 22}, {0x0092, 28}, {0x0093, 2}, {0x0095, 30}, {0x0097, variable}, {0x0098, 3},
    {0x009a, variable}, {0x009c, 9}, {0x009d, 17}, {0x009e, 17}, {0x00a0, 23}, {0x00a1, 6}, {0x00a3, variable},
    {0x00a4, variable}, {0x00a5, variable}, {0x00a6, variable}, {0x00a8, 7}, {0x00aa, 7}, {0x00ac, 7},
    {0x00ae, variable}, {0x00af, 6}, {0x00b0, 8}, {0x00b1, 8}, {0x00b3, 3}, {0x00b4, variable}, {0x00b5, 6},
    {0x00b6, 6}, {0x00b7, variable}, {0x00bc, 6}, {0x00bd, 44}, {0x00be, 5}, {0x00c0, 7}, {0x00c2, 6},
    {0x00c3, 8}, {0x00c4, 6}, {0x00c6, variable}, {0x00c7, variable}, {0x00ca, 3}, {0x00cb, 3}, {0x00cd, 3},
    {0x00d1, 4}, {0x00d2, 4}, {0x00d4, variable}, {0x00d6, 3}, {0x00d7, variable}, {0x00d8, 6}, {0x00da, 3},
    {0x00db, variable}, {0x00dc, 28}, {0x00dd, 29}, {0x00df, variable}, {0x00e1, 30}, {0x00e5, 26},
    {0x00e7, 3}, {0x00e9, 19}, {0x00ea, 5}, {0x00ec, 3}, {0x00ee, 2}, {0x00f0, 3}, {0x00f1, 2}, {0x00f2, 6},
    {0x00f4, 21}, {0x00f6, 8}, {0x00f8, 2}, {0x00fa, 3}, {0x00fb, variable}, {0x00fd, 27}, {0x00fe, 30},
    {0x0101, 6}, {0x0104, 79}, {0x0105, 31}, {0x0106, 10}, {0x0107, 10}, {0x0109, variable}, {0x010a, 4},
    {0x010b, 6}, {0x010c, 6}, {0x010d, 2}, {0x010e, 11}, {0x010f, variable}, {0x0110, 10}, {0x0111, 39},
    {0x0114, 31}, {0x0115, 35}, {0x0117, 18}, {0x0119, 13}, {0x011a, 15}, {0x011c, 68}, {0x011e, 3},
    {0x011f, 16}, {0x0120, 6}, {0x0121, 14}, {0x0122, variable}, {0x0123, variable}, {0x0124, 21}, {0x0125, 8},
    {0x012b, 2}, {0x012c, 3}, {0x012d, 4}, {0x0131, 86}, {0x0132, 6}, {0x0133, variable}, {0x0135, 7},
    {0x0136, variable}, {0x0137, 6}, {0x0139, 16}, {0x013a, 4}, {0x013b, 4}, {0x013c, 4}, {0x013d, 6},
    {0x013e, 24}, {0x0141, 14}, {0x0142, 6}, {0x0144, 23}, {0x0145, 19}, {0x0147, 39}, {0x0148, 8},
    {0x014a, 6}, {0x014b, 27}, {0x014c, variable}, {0x014e, 6}, {0x0150, 110}, {0x0152, variable},
    {0x0154, variable}, {0x0156, variable}, {0x0158, variable}, {0x015a, 66}, {0x015c, 90}, {0x015e, 6},
    {0x015f, 42}, {0x0160, variable}, {0x0162, variable}, {0x0163, variable}, {0x0164, variable},
    {0x0166, variable}, {0x0167, 3}, {0x0169, 3}, {0x016a, 30}, {0x016c, 43}, {0x016d, 14}, {0x016f, 182},
    {0x0171, 30}, {0x0173, 3}, {0x0174, variable}, {0x0176, 106}, {0x0177, variable}, {0x0179, 5},
    {0x017b, variable}, {0x017d, 7}, {0x017f, variable}, {0x0181, 3}, {0x0182, 106}, {0x0184, 10},
    {0x0185, 34}, {0x0188, 8}, {0x0189, 4}, {0x018b, 4}, {0x018c, 29}, {0x018d, variable}, {0x018f, 6},
    {0x0191, 86}, {0x0192, 24}, {0x0194, 30}, {0x0195, 102}, {0x0196, 9}, {0x0199, 4}, {0x019a, 14},
    {0x019b, 10}, {0x019e, 2}, {0x01a0, 3}, {0x01a2, 35}, {0x01a3, 5}, {0x01a4, 11}, {0x01a6, variable},
    {0x01aa, 10}, {0x01ab, 12}, {0x01ac, 6}, {0x01ad, variable}, {0x01b0, 11}, {0x01b3, 67}, {0x01b4, 12},
    {0x01b5, 18}, {0x01b6, 114}, {0x01b8, 3}, {0x01b9, 6}, {0x01c1, 14}, {0x01c2, 10}, {0x01c3, variable},
    {0x01c4, 22}, {0x01c5, 22}, {0x01c7, 2}, {0x01c8, 13}, {0x01c9, 97}, {0x01cc, 9}, {0x01cd, 30},
    {0x01cf, 28}, {0x01d0, 8}, {0x01d1, 14}, {0x01d2, 10}, {0x01d3, 35}, {0x01d4, 6}, {0x01d6, 4},
    {0x01d7, 11}, {0x01d8, 54}, {0x01d9, 53}, {0x01da, 60}, {0x01de, 33}, {0x01e0, 30}, {0x01e1, 8},
    {0x01e2, 34}, {0x01e4, 2}, {0x01e6, 26}, {0x01e9, 81}, {0x01ea, 6}, {0x01eb, 10}, {0x01ec, 26},
    {0x01ee, variable}, {0x01ef, variable}, {0x01f0, variable}, {0x01f3, 10}, {0x01f4, 32}, {0x01f5, 9},
    {0x01f6, 34}, {0x01f8, 2}, {0x01fc, variable}, {0x01fe, 5}, {0x01ff, 10}, {0x0201, variable}, {0x0205, 26},
    {0x0206, 11}, {0x0207, 34}, {0x0209, 36}, {0x020a, 10}, {0x020e, 32}, {0x0210, 22}, {0x0214, 42},
    {0x0215, 6}, {0x0216, 6}, {0x0219, 282}, {0x021a, 282}, {0x021b, 10}, {0x021c, 10}, {0x021e, 6},
    {0x021f, 66}, {0x0220, 10}, {0x0221, variable}, {0x0223, 8}, {0x0224, 10}, {0x0226, 282}, {0x0227, 18},
    {0x0229, 15}, {0x022a, 58}, {0x022b, 57}, {0x022c, 64}, {0x022e, 71}, {0x022f, 5}, {0x0230, 12},
    {0x0235, variable}, {0x0236, 10}, {0x0238, 282}, {0x0239, 11}, {0x023a, 4}, {0x023c, 6},
    {0x0240, variable}, {0x0242, variable}, {0x0245, 3}, {0x0249, 3}, {0x024a, 70}, {0x0250, 3},
    {0x0252, variable}, {0x0253, 3}, {0x0255, 5}, {0x0256, 5}, {0x0257, 8}, {0x025a, variable}, {0x025e, 4},
    {0x025f, 6}, {0x0260, 6}, {0x0274, 8}, {0x0278, 2}, {0x027a, variable}, {0x027b, 14}, {0x027d, 62},
    {0x027e, variable}, {0x0280, 12}, {0x0282, 284}, {0x0283, 6}, {0x0284, 14}, {0x0285, 6}, {0x028a, 18},
  };
  static_assert(std::ranges::is_sorted(lengths, {}, &PacketLength::id));
  const auto* entry = std::ranges::lower_bound(lengths, id, {}, &PacketLength::id);
  if (entry == std::end(lengths) || entry->id != id) {
    return {KoeROReplyStatus::Unsupported, id};
  }

  std::uint16_t length = entry->length;
  if (length == variable) {
    constexpr auto headerSize = sizeof(id) + sizeof(length);
    if (input.size() < headerSize) {
      return {KoeROReplyStatus::Pending, id};
    }
    std::memcpy(&length, input.data() + sizeof(id), sizeof(length));
    if (length < headerSize) {
      return {KoeROReplyStatus::Invalid, id, length};
    }
  }
  return {input.size() >= length ? KoeROReplyStatus::Ready : KoeROReplyStatus::Pending, id, length};
}

#endif
