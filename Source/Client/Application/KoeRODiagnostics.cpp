#include "Client/Application/KoeRODiagnostics.h"
#include "Archive/PakDiskFormat.h"
#ifdef KOERO_LEGACY
#include "Archive/PakRegistry.h"
#include "File/File.h"
#endif

#include <windows.h>
#include <wrl/client.h>
#include <shlwapi.h>
#include <xmllite.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <io.h>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::uint32_t MaxGrfTable = 128 * 1024 * 1024;
constexpr std::uint32_t MaxConfiguration = 1024 * 1024;
using ArchiveFile = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
using Microsoft::WRL::ComPtr;

bool ReadAt(std::FILE* file, std::uint64_t offset, void* data, std::size_t length) {
  return _fseeki64(file, offset, SEEK_SET) == 0 && std::fread(data, 1, length, file) == length;
}

bool InflateAt(std::FILE* file, std::uint64_t offset, std::uint32_t compressedSize,
               std::vector<std::uint8_t>& decoded) {
  std::vector<std::uint8_t> compressed(compressedSize);
  if (!ReadAt(file, offset, compressed.data(), compressed.size())) {
    return false;
  }
  uLongf length = static_cast<uLongf>(decoded.size());
  return uncompress(decoded.data(), &length, compressed.data(), compressedSize) == Z_OK && length == decoded.size();
}

ComPtr<IStream> FindArchiveConfiguration(std::FILE* log, const char* name, std::FILE* file,
                                        std::uint64_t size, const myGPack::PakHeaderFile& header, const char* requested) {
  const std::uint64_t tableOffset = sizeof(header) + static_cast<std::uint64_t>(header.tableOffset);
  myGPack::PakTableFile table{};
  if (size - tableOffset < sizeof(table) || !ReadAt(file, tableOffset, &table, sizeof(table)) ||
      table.originalSize > MaxGrfTable ||
      table.compressedSize > MaxGrfTable || table.compressedSize > size - tableOffset - sizeof(table)) {
    std::fprintf(log, "grf=%s invalid-table\n", name);
    return {};
  }

  std::vector<std::uint8_t> decoded(table.originalSize);
  if (!InflateAt(file, tableOffset + sizeof(table), table.compressedSize, decoded)) {
    std::fprintf(log, "grf=%s invalid-table\n", name);
    return {};
  }

  const auto entries = header.entryCount - header.seed - 7;
  myGPack::PakEntryFile configEntry{};
  const char* selected = nullptr;
  for (std::size_t cursor = 0, index = 0; index < entries; ++index) {
    if (cursor >= decoded.size()) {
      std::fprintf(log, "grf=%s truncated-entry\n", name);
      return {};
    }
    const char* path = reinterpret_cast<const char*>(decoded.data() + cursor);
    const char* terminator = static_cast<const char*>(std::memchr(path, '\0', decoded.size() - cursor));
    if (!terminator || decoded.size() - cursor - (terminator - path) - 1 < sizeof(myGPack::PakEntryFile)) {
      std::fprintf(log, "grf=%s truncated-entry\n", name);
      return {};
    }
    if (!selected && _stricmp(path, requested) == 0) {
      selected = _stricmp(requested, "data\\sclientinfo.xml") == 0 ? "data/sclientinfo.xml" : "data/clientinfo.xml";
      std::memcpy(&configEntry, terminator + 1, sizeof(configEntry));
    }
    cursor += terminator - path + 1 + sizeof(myGPack::PakEntryFile);
  }

  if (!selected) {
    std::fprintf(log, "grf=%s configuration-not-found\n", name);
    return {};
  }
  if (configEntry.flags != myGPack::PAK_ENTRY_FILE) {
    std::fprintf(log, "grf=%s path=%s unsupported-entry-flags=0x%x\n", name, selected, configEntry.flags);
    return {};
  }
  const std::uint64_t offset = sizeof(header) + static_cast<std::uint64_t>(configEntry.dataOffset);
  if (!configEntry.originalSize || configEntry.originalSize > MaxConfiguration ||
      configEntry.compressedSize > MaxConfiguration || configEntry.compressedSize > configEntry.alignedSize ||
      offset > tableOffset || configEntry.alignedSize > tableOffset - offset) {
    std::fprintf(log, "grf=%s path=%s invalid-entry\n", name, selected);
    return {};
  }

  std::vector<std::uint8_t> xml(configEntry.originalSize);
  if (!InflateAt(file, offset, configEntry.compressedSize, xml)) {
    std::fprintf(log, "grf=%s path=%s invalid-compressed-entry\n", name, selected);
    return {};
  }
  ComPtr<IStream> stream;
  stream.Attach(SHCreateMemStream(xml.data(), static_cast<UINT>(xml.size())));
  if (stream) {
    std::fprintf(log, "configuration=%s:%s\n", name, selected);
  }
  return stream;
}

bool InspectArchive(std::FILE* log, const char* name, ComPtr<IStream>& fallback, const char* requested) {
  std::FILE* opened = nullptr;
  if (fopen_s(&opened, name, "rb") != 0) {
    std::fprintf(log, "grf=%s missing-or-unreadable\n", name);
    return false;
  }
  ArchiveFile archive(opened, &std::fclose);
  myGPack::PakHeaderFile header{};
  const auto size = _filelengthi64(_fileno(opened));
  if (!ReadAt(opened, 0, &header, sizeof(header)) ||
      std::memcmp(header.signature, "Master of Magic", sizeof(header.signature)) != 0 ||
      header.entryCount < 7 || header.seed > header.entryCount - 7 ||
      size < static_cast<std::int64_t>(sizeof(header)) || header.tableOffset > static_cast<std::uint64_t>(size) - sizeof(header)) {
    std::fprintf(log, "grf=%s invalid-header\n", name);
    return false;
  }

  const auto family = header.version & 0xFF00;
  std::fprintf(log, "grf=%s header-version=0x%x entries=%u\n", name, header.version, header.entryCount - header.seed - 7);
  if (family != 0x100 && family != 0x200) {
    std::fprintf(log, "grf=%s unsupported-version\n", name);
    return false;
  }
  if (requested && family == 0x200 && !fallback && header.entryCount - header.seed > 7) {
    fallback = FindArchiveConfiguration(log, name, archive.get(), size, header, requested);
  }
  return true;
}

std::string_view Trim(std::string_view text) {
  const auto start = text.find_first_not_of(" \t\r\n");
  return start == std::string_view::npos ? std::string_view{} : text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1);
}

bool ReadUnsigned(std::string_view text, std::uint32_t& number) {
  if (text.empty()) {
    return false;
  }
  const char* end = text.data() + text.size();
  const auto parsed = std::from_chars(text.data(), end, number);
  return parsed.ec == std::errc{} && parsed.ptr == end;
}

bool LogVersion(std::FILE* log, unsigned connection, const std::string& value) {
  std::uint32_t version = 0;
  if (ReadUnsigned(Trim(value), version)) {
    std::fprintf(log, "connection=%u client-version=%u\n", connection, version);
    return true;
  }
  std::fprintf(log, "connection=%u invalid-version\n", connection);
  return false;
}

enum LoginField { Address, Port, Language, RootServerType, ServerType, FieldCount };
constexpr std::array LoginFieldNames{L"address", L"port", L"langtype", L"servertype", L"servertype"};
using LoginFields = std::array<std::string, FieldCount>;

bool ConfigureTraditionalLogin(std::FILE* log, KoeROLoginConfiguration& login, const LoginFields& fields,
                               bool passwordEncryption) {
  const auto host = Trim(fields[Address]);
  std::uint32_t port = 0;
  if (host.empty() || host.size() > 122 ||
      host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.") != std::string_view::npos ||
      !ReadUnsigned(Trim(fields[Port]), port) || port == 0 || port > 65535) {
    std::fprintf(log, "invalid-login-endpoint\n");
    return false;
  }

  auto serverType = Trim(fields[ServerType]);
  if (serverType.empty()) {
    serverType = Trim(fields[RootServerType]);
  }
  std::uint32_t language = 0;
  if (passwordEncryption || !ReadUnsigned(Trim(fields[Language]), language) || language == 0) {
    std::fprintf(log, "unsupported-login-variant\n");
    return false;
  }

  // Client-type return values from the original's 0x59c250 dispatch.
  constexpr std::array<std::uint8_t, 18> primary{1, 3, 4, 5, 7, 12, 15, 16, 17, 20, 21, 22, 23, 25, 26, 0, 30, 31};
  constexpr std::array<std::uint8_t, 13> sakray{14, 9, 4, 5, 10, 13, 18, 16, 17, 20, 21, 22, 23};
  if (serverType.empty() || serverType == "sakray") {
    login.clientType = language <= sakray.size() ? sakray[language - 1] : 2;
  } else if (serverType == "primary" || serverType == "local") {
    login.clientType = language <= primary.size() ? primary[language - 1] : 0;
  } else if (serverType == "pk") {
    switch (language) {
    case 2: login.clientType = 28; break;
    case 5: login.clientType = 29; break;
    case 7: login.clientType = 27; break;
    default: login.clientType = 0; break;
    }
  } else {
    std::fprintf(log, "unsupported-server-type\n");
    return false;
  }
  login.host = host;
  login.port = static_cast<std::uint16_t>(port);
  std::fprintf(log, "packet=0x0064 client-type=%u\n", static_cast<unsigned>(login.clientType));
  return true;
}

ComPtr<IStream> OpenLooseConfiguration(std::FILE* log, const wchar_t* location) {
  ComPtr<IStream> stream;
  const HRESULT result = SHCreateStreamOnFileEx(location, STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE, nullptr, stream.GetAddressOf());
  if (SUCCEEDED(result)) {
    std::fprintf(log, "configuration=%ls\n", location);
  } else if (result != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) && result != HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)) {
    std::fprintf(log, "configuration loose-unreadable HRESULT=0x%08lx\n", static_cast<unsigned long>(result));
  }
  return stream;
}

ComPtr<IStream> PrepareXml(std::FILE* log, IStream* input) {
  STATSTG stat{};
  if (FAILED(input->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart == 0 || stat.cbSize.QuadPart > MaxConfiguration) {
    std::fprintf(log, "configuration invalid-length\n");
    return {};
  }
  std::string bytes(static_cast<std::size_t>(stat.cbSize.QuadPart), '\0');
  ULONG count = 0;
  if (FAILED(input->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &count)) || count != bytes.size()) {
    std::fprintf(log, "configuration short-read\n");
    return {};
  }
  const auto declarationEnd = bytes.find("?>");
  const auto encoding = bytes.find("encoding=");
  if (encoding < declarationEnd && declarationEnd != std::string::npos && bytes.starts_with("<?xml")) {
    const auto quote = encoding + std::strlen("encoding=");
    const auto finish = bytes.find(bytes[quote], quote + 1);
    if (finish < declarationEnd) {
      const auto name = bytes.substr(quote + 1, finish - quote - 1);
      std::fprintf(log, "configuration encoding=%s bytes=%u\n", name.c_str(), static_cast<unsigned>(count));
      if (_stricmp(name.c_str(), "euc-kr") == 0) {
        const int chars = MultiByteToWideChar(949, MB_ERR_INVALID_CHARS, bytes.data(), bytes.size(), nullptr, 0);
        if (!chars) {
          std::fprintf(log, "configuration encoding-conversion-failed\n");
          return {};
        }
        std::wstring wide(chars, L'\0');
        MultiByteToWideChar(949, MB_ERR_INVALID_CHARS, bytes.data(), bytes.size(), wide.data(), chars);
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), chars, nullptr, 0, nullptr, nullptr);
        if (!size) {
          return {};
        }
        bytes.resize(size);
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), chars, bytes.data(), size, nullptr, nullptr);
        bytes.replace(quote + 1, finish - quote - 1, "UTF-8");
      }
    }
  } else {
    const bool utf16 = bytes.starts_with("\xFF\xFE") || bytes.starts_with("\xFE\xFF");
    std::fprintf(log, "configuration encoding=%s bytes=%u\n", utf16 ? "UTF-16-BOM" : "XML-default", static_cast<unsigned>(count));
  }
  // Old client ignores the two non-XML help annotations. Replace just their lines.
  for (std::size_t line = 0; line < bytes.size();) {
    const auto end = bytes.find('\n', line);
    const auto stop = end == std::string::npos ? bytes.size() : end;
    const auto start = bytes.find_first_not_of(" \t", line);
    if (start < stop && (bytes.compare(start, 18, "<!! servicetype : ") == 0 ||
                         bytes.compare(start, 17, "<!! servertype : ") == 0)) {
      const auto close = bytes.find('>', start);
      if (close < stop && Trim(std::string_view(bytes).substr(close + 1, stop - close - 1)).empty()) {
        std::fill(bytes.begin() + start, bytes.begin() + close + 1, ' ');
        std::fprintf(log, "configuration removed-legacy-annotation\n");
      }
    }
    line = end == std::string::npos ? bytes.size() : end + 1;
  }
  ComPtr<IStream> stream;
  stream.Attach(SHCreateMemStream(reinterpret_cast<const BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())));
  return stream;
}

bool ReadConfiguration(std::FILE* log, IStream* stream, KoeROLoginConfiguration* login = nullptr) {
  if (!stream) {
    std::fprintf(log, "configuration missing-or-unreadable\n");
    return false;
  }
  const auto prepared = PrepareXml(log, stream);
  if (!prepared) {
    return false;
  }
  ComPtr<IXmlReader> reader;
  HRESULT result = CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(reader.GetAddressOf()), nullptr);
  if (SUCCEEDED(result)) {
    result = reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit);
  }
  if (SUCCEEDED(result)) {
    result = reader->SetInput(prepared.Get());
  }
  if (FAILED(result)) {
    std::fprintf(log, "configuration reader-failed HRESULT=0x%08lx\n", static_cast<unsigned long>(result));
    return false;
  }

  XmlNodeType type;
  bool clientInfo = false;
  bool inConnection = false;
  bool inVersion = false;
  bool sawVersion = false;
  bool valid = true;
  unsigned connection = 0;
  std::string value;
  LoginFields fields;
  std::array<bool, FieldCount> seenFields{};
  bool passwordEncryption = false;
#ifdef KOERO_LEGACY
  bool readFolder = false;
#endif
  LoginField field = FieldCount;
  UINT fieldDepth = 0;
  while ((result = reader->Read(&type)) == S_OK) {
    UINT depth;
    if (FAILED(reader->GetDepth(&depth))) {
      return false;
    }

    if (type == XmlNodeType_Element) {
      const wchar_t* name;
      if (FAILED(reader->GetQualifiedName(&name, nullptr))) {
        return false;
      }
      const bool loginScope = login && clientInfo && (depth == 1 || (depth == 2 && inConnection && connection == 1));
#ifdef KOERO_LEGACY
      if (loginScope && std::wcscmp(name, L"readfolder") == 0) {
        readFolder = true;
      }
#endif
      if (loginScope && (std::wcscmp(name, L"passwordencrypt") == 0 || std::wcscmp(name, L"passwordencrypt2") == 0)) {
        passwordEncryption = true;
      }
      if (loginScope) {
        for (auto index = 0; index < FieldCount; ++index) {
          if ((index == RootServerType ? depth == 1 : depth == 2) && std::wcscmp(name, LoginFieldNames[index]) == 0) {
            if (seenFields[index]) {
              std::fprintf(log, "duplicate-field=%ls\n", name);
              return false;
            }
            seenFields[index] = true;
            if (!reader->IsEmptyElement()) {
              field = static_cast<LoginField>(index);
              fieldDepth = depth;
            }
            break;
          }
        }
      }
      if (field != FieldCount && depth > fieldDepth) {
        std::fprintf(log, "nested-login-field\n");
        return false;
      }
      if (depth == 0) {
        clientInfo = std::wcscmp(name, L"clientinfo") == 0;
      } else if (clientInfo && depth == 1 && std::wcscmp(name, L"connection") == 0) {
        ++connection;
        inConnection = !reader->IsEmptyElement();
        sawVersion = false;
        if (!inConnection) {
          std::fprintf(log, "connection=%u missing-version\n", connection);
          valid = false;
        }
      } else if (inConnection && depth == 2 && std::wcscmp(name, L"version") == 0) {
        if (sawVersion) {
          std::fprintf(log, "connection=%u duplicate-version\n", connection);
          valid = false;
        }
        sawVersion = true;
        inVersion = !reader->IsEmptyElement();
        value.clear();
        if (!inVersion) {
          LogVersion(log, connection, value);
          valid = false;
        }
      } else if (inVersion) {
        std::fprintf(log, "connection=%u nested-version-element\n", connection);
        valid = false;
      }
    } else if (type == XmlNodeType_EndElement) {
      --depth;
      if (field != FieldCount && depth == fieldDepth) {
        field = FieldCount;
      }
      if (depth == 2 && inVersion) {
        valid = LogVersion(log, connection, value) && valid;
        if (login && connection == 1) {
          ReadUnsigned(Trim(value), login->version);
        }
        inVersion = false;
      } else if (depth == 1 && inConnection) {
        if (!sawVersion) {
          std::fprintf(log, "connection=%u missing-version\n", connection);
          valid = false;
        }
        inConnection = false;
      }
    } else if (type == XmlNodeType_Text || type == XmlNodeType_Whitespace || type == XmlNodeType_CDATA) {
      std::string* destination = nullptr;
      if (depth == 3 && inVersion) {
        destination = &value;
      } else if (field != FieldCount && depth == fieldDepth + 1) {
        destination = &fields[field];
      }
      if (!destination) {
        continue;
      }
      const wchar_t* text;
      UINT length;
      if (FAILED(reader->GetValue(&text, &length))) {
        return false;
      }
      if (length > 256 - destination->size()) {
        std::fprintf(log, "connection=%u configuration-field-too-long\n", connection);
        return false;
      }
      for (UINT i = 0; i < length; ++i) {
        destination->push_back(text[i] < 128 ? static_cast<char>(text[i]) : '?');
      }
    }
  }

  if (FAILED(result)) {
    UINT line = 0, column = 0;
    reader->GetLineNumber(&line);
    reader->GetLinePosition(&column);
    const char* description = "invalid XML syntax";
    switch (result) {
    case MX_E_ENCODINGSIGNATURE: description = "encoding signature does not match the declaration"; break;
    case MX_E_ENCODING: description = "invalid or unsupported encoding"; break;
    case MX_E_INPUTEND: description = "unexpected end of XML"; break;
    case WC_E_ELEMENTMATCH: description = "closing tag does not match the opening element"; break;
    case WC_E_COMMENT: description = "invalid XML comment"; break;
    default: break;
    }
    std::fprintf(log, "configuration malformed HRESULT=0x%08lx line=%u column=%u (%s)\n",
                 static_cast<unsigned long>(result), line, column, description);
    return false;
  }
  if (connection == 0) {
    std::fprintf(log, "configuration no-clientinfo-connections\n");
    return false;
  }
#ifdef KOERO_LEGACY
  if (valid && login) {
    SetKoeROLoosePriority(readFolder);
    std::fprintf(log, "resources precedence=%s\n", readFolder ? "loose-first" : "grf-first");
  }
#endif
  return valid && (!login || ConfigureTraditionalLogin(log, *login, fields, passwordEncryption));
}

struct ConfiguredArchive {
  unsigned priority;
  std::string name;
};

std::vector<ConfiguredArchive> ReadArchiveOrder(std::FILE* log) {
  char path[MAX_PATH];
  const DWORD length = GetFullPathNameA("DATA.ini", MAX_PATH, path, nullptr);
  if (length == 0 || length >= MAX_PATH || GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
    std::fprintf(log, "data-ini=DATA.ini missing-or-unreadable\n");
    return {};
  }
  std::fprintf(log, "data-ini=%s\n", path);
  char section[8192];
  const DWORD count = GetPrivateProfileSectionA("Data", section, sizeof(section), path);
  if (count == 0 || count == sizeof(section) - 2) {
    std::fprintf(log, "data-ini empty-or-truncated-section\n");
    return {};
  }
  std::vector<ConfiguredArchive> archives;
  for (const char* entry = section; *entry; entry += std::strlen(entry) + 1) {
    const std::string_view setting(entry);
    const auto equal = setting.find('=');
    std::uint32_t priority = 0;
    if (equal == std::string_view::npos || !ReadUnsigned(Trim(setting.substr(0, equal)), priority)) {
      std::fprintf(log, "data-ini invalid-priority\n");
      return {};
    }
    const auto name = Trim(setting.substr(equal + 1));
    if (name.empty() || name.front() == '\\' || name.front() == '/' ||
        name.find(':') != std::string_view::npos || name.find("..") != std::string_view::npos ||
        std::ranges::any_of(archives, [priority](const auto& archive) { return archive.priority == priority; })) {
      std::fprintf(log, "data-ini invalid-path-or-duplicate-priority=%u\n", priority);
      return {};
    }
    archives.push_back({priority, std::string(name)});
  }
  std::ranges::sort(archives, {}, &ConfiguredArchive::priority);
  for (const auto& archive : archives) {
    std::fprintf(log, "grf-priority=%u path=%s\n", archive.priority, archive.name.c_str());
  }
  return archives;
}

ComPtr<IStream> ResolveOfflineConfiguration(std::FILE* log, const std::vector<ConfiguredArchive>& archives, bool& mounted) {
  struct SourceName {
    const char* archived;
    const wchar_t* loose;
  };
  constexpr SourceName names[]{
    {"data\\sclientinfo.xml", L"data\\sclientinfo.xml"},
    {"data\\clientinfo.xml", L"data\\clientinfo.xml"}
  };
  ComPtr<IStream> stream;
  mounted = !archives.empty();
  for (const auto& source : names) {
    for (const auto& archive : archives) {
      mounted = InspectArchive(log, archive.name.c_str(), stream, source.archived) && mounted;
    }
    if (!stream) {
      stream = OpenLooseConfiguration(log, source.loose);
    }
    if (stream) {
      break;
    }
  }
  return stream;
}

int Diagnose(std::FILE* log) {
  std::fprintf(log, "phase=archive-header\n");
  const auto archives = ReadArchiveOrder(log);
  bool mounted = false;
  const auto stream = ResolveOfflineConfiguration(log, archives, mounted);
  std::fprintf(log, "phase=configuration\n");
  const bool configuration = ReadConfiguration(log, stream.Get());
  const bool success = mounted && configuration;
  std::fprintf(log, "phase=completed status=%s\n", success ? "ok" : "failed");
  return success ? 0 : 1;
}

} // namespace

int RunKoeRODiagnostics() {
  std::FILE* log = nullptr;
  if (fopen_s(&log, "KoeRO-startup.log", "w") != 0) {
    return 2;
  }
  std::setvbuf(log, nullptr, _IONBF, 0);
  std::fprintf(log, "phase=entry mode=offline\n");
  int status;
  __try {
    status = Diagnose(log);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    std::fprintf(log, "critical-exception=0x%08lx\n", GetExceptionCode());
    status = 3;
  }
  std::fclose(log);
  return status;
}

bool LoadKoeROLoginConfiguration(KoeROLoginConfiguration& configuration) {
  std::FILE* opened = nullptr;
  if (fopen_s(&opened, "KoeRO-startup.log", "w") != 0) {
    return false;
  }
  ArchiveFile log(opened, &std::fclose);
  std::setvbuf(opened, nullptr, _IONBF, 0);
  std::fprintf(opened, "phase=legacy-login-configuration\n");
  const auto archives = ReadArchiveOrder(opened);
  if (archives.empty()) {
    return false;
  }
  ComPtr<IStream> stream;
#ifdef KOERO_LEGACY
  for (auto archive = archives.rbegin(); archive != archives.rend(); ++archive) {
    ComPtr<IStream> ignored;
    const bool metadata = InspectArchive(opened, archive->name.c_str(), ignored, nullptr);
    const bool loaded = metadata && g_pakRegistry.Add(archive->name.c_str());
    std::fprintf(opened, "grf=%s status=%s\n", archive->name.c_str(), loaded ? "loaded" : "failed");
    if (!loaded) {
      return false;
    }
  }
  std::uint32_t size = 0;
  SetKoeROResourceLog(opened);
  void* data = g_pakRegistry.Read("data\\sclientinfo.xml", &size);
  if (!data) {
    data = g_pakRegistry.Read("data\\clientinfo.xml", &size);
  }
  SetKoeROResourceLog(nullptr);
  if (data) {
    if (size <= MaxConfiguration) {
      stream.Attach(SHCreateMemStream(static_cast<const BYTE*>(data), size));
    }
    g_pakRegistry.Free(data);
  }
#else
  bool mounted = false;
  stream = ResolveOfflineConfiguration(opened, archives, mounted);
  if (!mounted) {
    return false;
  }
#endif
  KoeROLoginConfiguration candidate;
  if (!ReadConfiguration(opened, stream.Get(), &candidate)) {
    return false;
  }
  configuration = std::move(candidate);
  return true;
}

#ifdef KOERO_LEGACY
bool ProbeKoeROMapResources(const char* mapName) {
  if (!mapName[0]) {
    LogKoeROPhase("map-resources-skipped");
    return false;
  }
  constexpr const char* extensions[] = {"rsw", "gnd", "gat"};
  constexpr const char* signatures[] = {"GRSW", "GRGN", "GRAT"};
  bool allFound = true;
  for (std::size_t index = 0; index < std::size(extensions); ++index) {
    const auto extension = extensions[index];
    const auto path = std::string(mapName) + "." + extension;
    CFile file;
    unsigned char header[6];
    char phase[72];
    if (!file.Open(path.c_str(), 0, true, false) || !file.Read(header, sizeof(header)) ||
        std::memcmp(header, signatures[index], 4) != 0) {
      std::snprintf(phase, sizeof(phase), "map-resource-%s-missing-or-invalid", extension);
      allFound = false;
    } else {
      std::snprintf(phase, sizeof(phase), "map-resource-%s-header version=%u.%u", extension,
                    static_cast<unsigned>(header[4]), static_cast<unsigned>(header[5]));
    }
    LogKoeROPhase(phase);
  }
  LogKoeROPhase(allFound ? "map-resource-headers-verified" : "map-resource-headers-incomplete");
  return allFound;
}
#endif

void LogKoeROPhase(const char* phase, int packetId, int packetBytes) {
  std::FILE* log = nullptr;
  if (fopen_s(&log, "KoeRO-startup.log", "a") == 0) {
    std::fprintf(log, "phase=%s", phase);
    if (packetId >= 0) {
      std::fprintf(log, " packet=0x%04x", static_cast<unsigned>(packetId));
    }
    if (packetBytes >= 0) {
      std::fprintf(log, " packet-bytes=%d", packetBytes);
    }
    std::fprintf(log, "\n");
    std::fclose(log);
  }
}

void LogKoeROResource(const char* resource, const char* origin) {
  std::FILE* log = nullptr;
  if (fopen_s(&log, "KoeRO-startup.log", "a") == 0) {
    std::fprintf(log, "resource=%s source=%s\n", resource, origin ? origin : "missing");
    std::fclose(log);
  }
}

void LogKoeROLuaError(const char* resource, const char* error) {
  std::FILE* log = nullptr;
  if (fopen_s(&log, "KoeRO-startup.log", "a") == 0) {
    std::fprintf(log, "recoverable lua=%s error=%s\n", resource, error);
    std::fclose(log);
  }
}
