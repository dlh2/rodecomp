#ifndef RAGNAROK_SOURCE_UI_TEXT_KOERONPCTEXT_H
#define RAGNAROK_SOURCE_UI_TEXT_KOERONPCTEXT_H

#include <algorithm>
#include <string>
#include <string_view>
#include <windows.h>

// The classic dialog renderer accepts Windows-1252 bytes.
inline std::string NormalizeKoeRONpcText(std::string_view text) {
  text = text.substr(0, text.find('\0'));
  if (std::ranges::all_of(text, [](unsigned char byte) { return byte < 0x80; })) {
    return std::string(text);
  }
  const int bytes = static_cast<int>(text.size());
  const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, nullptr, 0);
  if (count == 0) {
    return std::string(text);
  }
  std::wstring wide(count, L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), bytes, wide.data(), count) != count) {
    return std::string(text);
  }
  const int outputSize = WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, wide.data(), count, nullptr, 0, nullptr, nullptr);
  if (outputSize == 0) {
    return std::string(text);
  }
  std::string result(outputSize, '\0');
  if (WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, wide.data(), count, result.data(), outputSize, nullptr, nullptr) != outputSize) {
    return std::string(text);
  }
  return result;
}

#endif
