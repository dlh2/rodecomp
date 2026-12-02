#include "Archive/PakRegistry.h"
#include "File/ResourcePath.h"
#include "Utility/Hash/GGHashMgr.h"

#include <cstdint>
#include <cstring>
#include <cstdio>
#include <memory>
#ifdef KOERO_LEGACY
#include "Client/Application/KoeRODiagnostics.h"

namespace {
bool preferLooseResources = false;
std::FILE* configurationLog = nullptr;
}

void SetKoeROResourceLog(std::FILE* log) {
  configurationLog = log;
}

static void LogResource(const char* resource, const char* origin) {
  if (configurationLog) {
    std::fprintf(configurationLog, "resource=%s source=%s\n", resource, origin ? origin : "missing");
  } else {
    LogKoeROResource(resource, origin);
  }
}

void SetKoeROLoosePriority(bool looseFirst) {
  preferLooseResources = looseFirst;
}
#endif
#include <vector>

// STATIC: 0x016D5688
// GLOBAL: gl_24380
PakRegistry g_pakRegistry;

// INLINED
PakRegistry::~PakRegistry() {
  for (auto& archive : this->m_archives) {
    delete archive.first;
    delete archive.second;
  }

  this->m_archives.clear();
}

// OFFSET: 0x00AE99D0
// FUNCTION: fn_18111
bool PakRegistry::Add(const char* filename) {
  auto archive = std::make_unique<CGPak>();
  auto file = std::make_unique<CMemMapPakFile>(filename);
  if (!archive->Open(file.get())) {
    return false;
  }
#ifdef KOERO_LEGACY
  this->m_archives.push_front({file.get(), archive.get(), filename});
#else
  this->m_archives.push_front({file.get(), archive.get()});
#endif
  file.release();
  archive.release();
  return true;
}

// OFFSET: 0x00AE9BF0
// FUNCTION: fn_18112
// VIRTUALIZED: emulated 0x0271DE3A
void* PakRegistry::Read(const char* filename, std::uint32_t* size, bool looseOnly) {
#ifdef KOERO_LEGACY
  if (looseOnly || preferLooseResources) {
    if (void* data = this->ReadLooseResource(filename, size)) {
      LogResource(filename, "loose");
      return data;
    }
  }
  if (!looseOnly) {
    if (void* data = this->ReadArchive(filename, size)) {
      return data;
    }
    if (!preferLooseResources) {
      if (void* data = this->ReadLooseResource(filename, size)) {
        LogResource(filename, "loose");
        return data;
      }
    }
  }
  LogResource(filename, nullptr);
  return nullptr;
#else
  if (!looseOnly) {
    void* result = this->ReadArchive(filename, size);
    if (result) {
      return result;
    }
  }

  return this->ReadLooseResource(filename, size);
#endif
}

// OFFSET: 0x00AE9FE0
// FUNCTION: fn_18114
void* PakRegistry::ReadArchive(const char* filename, std::uint32_t* size) {
  if (std::strlen(filename) >= sizeof(myGPack::PakName::m_name)) {
    return nullptr;
  }
  for (const auto& archive : this->m_archives) {
    myGPack::PakEntry entry;
    CGPak* pak = archive.second;
    myGPack::PakName name(filename);

    if (pak->Find(name, &entry)) {
      *size = entry.originalSize;

      void* buffer = VirtualAlloc(nullptr, entry.originalSize + 8, MEM_COMMIT, PAGE_READWRITE);
      if (buffer && archive.second->Extract(&entry, buffer)) {
        if (g_ggHashMgr) {
          g_ggHashMgr->VerifyBuffer(filename, static_cast<const unsigned char*>(buffer), *size);
        }
#ifdef KOERO_LEGACY
        LogResource(filename, archive.name.c_str());
#endif
        return buffer;
      }

      VirtualFree(buffer, 0, MEM_RELEASE);
    }
  }

  return nullptr;
}

// OFFSET: 0x00AEA0E0
// FUNCTION: fn_18115
bool PakRegistry::Exists(const char* filename, bool looseOnly) const {
  if (!looseOnly && std::strlen(filename) < sizeof(myGPack::PakName::m_name)) {
    for (const auto& archive : this->m_archives) {
      CGPak* pak = archive.second;
      myGPack::PakName name(filename);
      if (pak->Find(name, nullptr)) {
        return true;
      }
    }
  }

  {
    WIN32_FIND_DATAA information;
    HANDLE search = FindFirstFileA(filename, &information);
    if (search == INVALID_HANDLE_VALUE) {
      return false;
    }

    FindClose(search);
    return true;
  }
}

// OFFSET: 0x00AEA1F0
// FUNCTION: fn_18116
void PakRegistry::ApplyAuxiliary(const void* data, std::uint32_t size) {
  std::vector<std::uint8_t> best;
  std::int64_t bestIdentifier = 0;
  for (const auto& archive : this->m_archives) {
    std::vector<std::uint8_t> auxiliary;
    std::int64_t identifier = 0;
    archive.second->ReadAuxiliary(auxiliary, reinterpret_cast<std::uint64_t*>(&identifier));
    if (bestIdentifier < identifier) {
      best = auxiliary;
      bestIdentifier = identifier;
    }
  }

  if (!best.empty() && bestIdentifier > 0) {
    for (const auto& archive : this->m_archives) {
      archive.second->ApplyAuxiliary(data, size, best);
    }
  }
}

// OFFSET: 0x00AEA400
// FUNCTION: fn_18118
BOOL PakRegistry::Free(void* buffer) {
  return VirtualFree(buffer, 0, MEM_RELEASE);
}
