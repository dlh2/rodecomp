#ifndef RAGNAROK_SOURCE_ARCHIVE_PAKREGISTRY_H
#define RAGNAROK_SOURCE_ARCHIVE_PAKREGISTRY_H

#include "Archive/GPak.h"
#include "Archive/MemMapPakFile.h"

#include <cstdio>
#include <list>
#include <string>
#include <utility>

class PakRegistry {
public:
  ~PakRegistry();
  bool Add(const char* filename);
  bool Exists(const char* filename, bool looseOnly) const;
  void* Read(const char* filename, std::uint32_t* size, bool option = false);
  __declspec(noinline) void* ReadArchive(const char* filename, std::uint32_t* size);
  void* ReadLooseResource(const char* filename, std::uint32_t* size);
  BOOL Free(void* buffer);
  void ApplyAuxiliary(const void* data, std::uint32_t size);

private:
  struct Archive {
    CMemMapPakFile* first;
    CGPak* second;
#ifdef KOERO_LEGACY
    std::string name;
#endif
  };
  /* 0000 */ std::list<Archive> m_archives;
};

#if defined(_WIN32) && !defined(_WIN64)
static_assert(sizeof(PakRegistry) == 8);
#endif

extern PakRegistry g_pakRegistry;

#ifdef KOERO_LEGACY
void SetKoeROLoosePriority(bool looseFirst);
void SetKoeROResourceLog(std::FILE* log);
#endif

#endif
