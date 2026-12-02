#ifndef RAGNAROK_SOURCE_CONTENTS_JOBS_KOEROJOBNAMES_H
#define RAGNAROK_SOURCE_CONTENTS_JOBS_KOEROJOBNAMES_H

#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace KoeROJobNames {

using Identities = std::map<std::string_view, int>;
using Names = std::map<int, std::string>;

// Read the data assignments from the two classic Lua 5.0 chunks.
// The modern Lua runtime cannot load this bytecode.
inline bool ReadTable(std::span<const char> bytes, Identities& identities, Names* names) {
  bool valid = true;
  const auto take = [&](std::size_t count) {
    if (count > bytes.size()) {
      valid = false;
      return std::span<const char>{};
    }
    const auto result = bytes.first(count);
    bytes = bytes.subspan(count);
    return result;
  };
  const auto integer = [&] {
    std::uint32_t value{};
    const auto raw = take(sizeof(value));
    if (!raw.empty()) {
      std::memcpy(&value, raw.data(), sizeof(value));
    }
    return value;
  };
  const auto readString = [&]() -> std::string_view {
    const auto raw = take(integer());
    if (raw.empty()) {
      return {};
    }
    if (raw.back() != '\0') {
      valid = false;
      return {};
    }
    return {raw.data(), raw.size() - 1};
  };

  constexpr std::string_view header("\x1bLua\x50\x01\x04\x04\x04\x06\x08\x09\x09\x08", 14);
  const auto rawHeader = take(header.size());
  if (!valid || std::string_view(rawHeader.data(), rawHeader.size()) != header) {
    return false;
  }
  take(8); // Lua number format marker
  readString();
  take(8); // Definition line and function metadata
  const auto lineCount = integer();
  if (lineCount > bytes.size() / 4) {
    return false;
  }
  take(lineCount * 4);
  // Both resource chunks have no locals or upvalues at the top level.
  if (integer() != 0 || integer() != 0) {
    return false;
  }

  using Value = std::variant<std::monostate, int, std::string_view>;
  const auto constantCount = integer();
  if (constantCount > bytes.size()) {
    return false;
  }
  std::vector<Value> constants;
  constants.reserve(constantCount);
  for (std::uint32_t index = 0; valid && index < constantCount; ++index) {
    const auto tag = take(1);
    if (!tag.empty() && tag[0] == 4) {
      constants.emplace_back(readString());
    } else if (!tag.empty() && tag[0] == 3) {
      double number{};
      const auto raw = take(sizeof(number));
      if (raw.empty()) {
        return false;
      }
      std::memcpy(&number, raw.data(), sizeof(number));
      if (!(number >= 0 && number <= 32767) || number != static_cast<int>(number)) {
        return false;
      }
      constants.emplace_back(static_cast<int>(number));
    } else {
      return false;
    }
  }
  if (!valid || integer() != 0) { // Nested functions are outside this format.
    return false;
  }
  const auto instructionCount = integer();
  if (!valid || bytes.size() % 4 != 0 || instructionCount != bytes.size() / 4) {
    return false;
  }

  std::array<Value, 250> registers{};
  const Value empty;
  const auto constant = [&](unsigned index) -> const Value& {
    return index < constants.size() ? constants[index] : empty;
  };
  const auto operand = [&](unsigned index) -> const Value& {
    return index < registers.size() ? registers[index] : constant(index - registers.size());
  };
  bool published = false;
  for (std::uint32_t index = 0; index < instructionCount; ++index) {
    const auto instruction = integer();
    const auto target = instruction >> 24;
    const auto left = (instruction >> 15) & 511;
    const auto right = (instruction >> 6) & 511;
    const auto wide = (instruction >> 6) & 0x3ffff;
    if (target >= registers.size()) {
      return false;
    }
    switch (instruction & 63) {
    case 1: // LOADK
      registers[target] = constant(wide);
      break;
    case 5: // GETGLOBAL jobtbl
      if (!names || constant(wide) != Value{std::string_view("jobtbl")}) {
        return false;
      }
      registers[target] = std::string_view("jobtbl");
      break;
    case 6: { // GETTABLE jobtbl[identity]
      const auto* key = std::get_if<std::string_view>(&operand(right));
      if (!names || left >= registers.size() || registers[left] != Value{std::string_view("jobtbl")} || !key) {
        return false;
      }
      const auto found = identities.find(*key);
      registers[target] = found == identities.end() ? Value{} : Value{found->second};
      break;
    }
    case 7: // SETGLOBAL
      published = target == 0 &&
          constant(wide) == Value{std::string_view(names ? "JobNameTable" : "jobtbl")};
      break;
    case 9: { // SETTABLE
      if (target != 0) {
        return false;
      }
      if (names) {
        const auto* job = std::get_if<int>(&operand(left));
        const auto* name = std::get_if<std::string_view>(&operand(right));
        if (!job || !name || name->empty() || name->front() == '\\' ||
            name->find_first_of("/:") != std::string_view::npos || name->find("..") != std::string_view::npos ||
            name->find('\0') != std::string_view::npos || name->size() >= 64) {
          return false;
        }
        names->insert_or_assign(*job, *name);
      } else {
        const auto* key = std::get_if<std::string_view>(&operand(left));
        const auto* job = std::get_if<int>(&operand(right));
        if (!key || !job) {
          return false;
        }
        identities.insert_or_assign(*key, *job);
      }
      break;
    }
    case 10: // NEWTABLE
      if (index != 0 || target != 0) {
        return false;
      }
      break;
    case 27: // RETURN
      return published && index + 1 == instructionCount;
    default:
      return false;
    }
  }
  return false;
}

} // namespace KoeROJobNames

#endif
