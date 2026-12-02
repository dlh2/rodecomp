#ifndef RAGNAROK_SOURCE_CLIENT_APPLICATION_KOERODIAGNOSTICS_H
#define RAGNAROK_SOURCE_CLIENT_APPLICATION_KOERODIAGNOSTICS_H

#include <cstdint>
#include <string>

struct KoeROLoginConfiguration {
  std::string host;
  std::uint16_t port = 0;
  std::uint32_t version = 0;
  std::uint8_t clientType = 0;
};

int RunKoeRODiagnostics();
bool LoadKoeROLoginConfiguration(KoeROLoginConfiguration& configuration);
void LogKoeROLuaError(const char* resource, const char* error);
void LogKoeROResource(const char* resource, const char* origin);
void LogKoeROPhase(const char* phase, int packetId = -1, int packetBytes = -1);

#ifdef KOERO_LEGACY
extern KoeROLoginConfiguration g_koeroLogin;
bool ProbeKoeROMapResources(const char* mapName);
#endif

#endif
