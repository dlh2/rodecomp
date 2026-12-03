#include "Client/Mode/ModeMgr.h"
#include "Client/Mode/ModeMessage.h"

#include "Client/Mode/CGameMode.h"
#include "Client/Mode/CLoginMode.h"

#include <cstring>

#ifdef KOERO_LEGACY
#include "Client/Application/ApplicationMessages.h"
#include "Client/Application/ApplicationWindow.h"
#include "Client/Application/KoeRODiagnostics.h"
#include "Client/Application/Timer.h"
#include "Client/Input/Mouse.h"
#include "Client/Session/Session.h"
#include "Contents/Actors/Pc.h"
#include "Contents/Actors/ActorPickNode.h"
#include "Contents/Camera/Camera.h"
#include "Contents/Configuration/ServiceConfiguration.h"
#include "Contents/Configuration/ServiceEnums.h"
#include "Contents/Effects/Particles/Particle.h"
#include "Contents/Jobs/JobId.h"
#include "Contents/Movement/TerrainPathSearch.h"
#include "Contents/Sprites/SpriteLayerOrder.h"
#include "Contents/World/World.h"
#include "Network/Connection/Connection.h"
#include "Network/TextEncoding.h"
#include "Network/Packets/KoeROWorldPackets.h"
#include "Render/DeviceContext/DCSurface.h"
#include "Render/RenderSystemBase.h"
#include "Render/Renderer.h"
#include "Resource/World/TerrainResource.h"
#include "UI/Window/UIEnums.h"
#include "UI/Window/UIWindow.h"
#include "UI/Window/UIWindowMgr.h"
#include "UI/Window/WindowId.h"
#include "UI/Text/KoeRONpcText.h"

#include <algorithm>
#include <cstdlib>
#include <timeapi.h>
#include <utility>
#include <vector>

namespace {
std::uint64_t KoeROPacketPadding() {
  return static_cast<unsigned>(std::rand()) |
      (static_cast<std::uint64_t>(std::rand()) << 15) |
      (static_cast<std::uint64_t>(std::rand()) << 30);
}

class KoeRONpcTextContext {
public:
  KoeRONpcTextContext()
      : language(std::exchange(g_language, LANGUAGE_ENGLISH)),
        codePage(std::exchange(g_textCodePage, 1252)) {}

  ~KoeRONpcTextContext() {
    g_language = this->language;
    g_textCodePage = this->codePage;
  }

private:
  signed char language;
  UINT codePage;
};

std::pair<int, int> FindMapViewCenter(const C3dAttr& terrain) {
  std::vector<int> rowSizes(static_cast<std::size_t>(terrain.width) + 1);
  std::pair<int, int> center{terrain.width / 2, terrain.height / 2};
  int largestSquare = 0;
  for (int row = 0; row < terrain.height; ++row) {
    int diagonal = 0;
    for (int column = 0; column < terrain.width; ++column) {
      auto& square = rowSizes[column + 1];
      const int previous = square;
      square = terrain.Walkable(column, row) ? 1 + std::min({rowSizes[column], diagonal, previous}) : 0;
      diagonal = previous;
      if (square > largestSquare) {
        largestSquare = square;
        const int half = square / 2;
        center = {column - half, row - half};
      }
    }
  }
  return center;
}

class CKoeROMapViewMode final : public CGameMode {
public:
  void Initialize(const char* name) override {
    this->mapSessionOpen = GetRagConnection().NativeSocket() != INVALID_SOCKET;
    g_windowMgr.Shutdown();
    g_windowMgr.SetBackgroundSurface(nullptr);
    strcpy_s(this->mapName, sizeof(this->mapName), name);
    this->scene = new CWorld();
    this->scene->gameMode = this;
    LogKoeROPhase("world-load-begin");
    if (!this->scene->InitWorld(false)) {
      LogKoeROPhase("world-load-failed");
      g_modeMgr.Switch(MT_LOGIN, "login.rsw");
      return;
    }

    this->camera = new CView();
    this->camera->scene = this->scene;
    this->camera->Reset();
    auto* terrain = this->scene->terrain;
    g_pathFinder.SetAttr(terrain);
    g_actorPickNode.MakeQuardTree(1, {0, 0, g_renderer->viewport.width, g_renderer->viewport.height});
    const bool spawnUsable = this->mapSessionOpen
        ? terrain->CellAt(g_session.m_playerX, g_session.m_playerY) != nullptr
        : terrain->Walkable(g_session.m_playerX, g_session.m_playerY);
    if (this->mapSessionOpen && !spawnUsable) {
      LogKoeROPhase("world-spawn-outside-terrain");
    }
    const auto [column, row] = spawnUsable
        ? std::pair{g_session.m_playerX, g_session.m_playerY}
        : FindMapViewCenter(*terrain);
    auto& view = this->camera->camera;
    this->CellCenter(column, row, view.target.x, view.target.z);
    view.target.y = terrain->Height(view.target.x, view.target.z);
    view.desiredTarget = view.target;
    view.pitch = view.desiredPitch = g_outdoorCameraPitch;
    view.distance = view.desiredDistance = g_outdoorCameraDistance;
    g_session.SetPlayerPosition(column, row, g_session.m_playerDir);
    this->LoadPlayerSprite();
    g_session.LoadDamageSkinSettings();
    if (this->mapSessionOpen) {
      g_session.strengthBonus = 0;
      g_session.agilityBonus = 0;
      g_session.vitalityBonus = 0;
      g_session.intelligenceBonus = 0;
      g_session.dexterityBonus = 0;
      g_session.luckBonus = 0;
      if (!this->scene->player) {
        LogKoeROPhase("world-ready-player-unavailable");
        this->CloseMapSession();
      }
    }
    g_renderer->SetFog(0);
    ResetTimer();
    this->running = 1;
    LogKoeROPhase("world-loaded");
  }

  int Run() override {
    while (this->running && !g_modalImmediate) {
      this->Update();
      Sleep(8);
    }
    return 0;
  }

  void Update() override {
    PumpApplicationMessages();
    if (g_modalImmediate || !this->running) {
      return;
    }
    if (GetForegroundWindow() == hWnd && (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) {
      g_modeMgr.Switch(MT_LOGIN, "login.rsw");
      return;
    }
    if (this->mapSessionOpen) {
      this->PollMapSession();
    }
    if (!this->running) {
      return;
    }
    g_mouse.Update();
    const bool dialogOpen = g_windowMgr.LookupWindow(WID_SAYDIALOGWND) != nullptr ||
        g_windowMgr.LookupWindow(WID_CHOOSEWND) != nullptr;
    int mouseHandled;
    {
      const KoeRONpcTextContext textContext;
      // ProcessMouse also retires windows after CloseWindow clears their handles.
      mouseHandled = g_windowMgr.ProcessMouse();
    }
    if (!dialogOpen && mouseHandled == 0 && this->mapSessionOpen && this->inspectMapPackets && this->displayed &&
        GetForegroundWindow() == hWnd &&
        (g_mouse.buttons[0] == MOUSE_BUTTON_PRESSED || g_mouse.buttons[0] == MOUSE_BUTTON_DOUBLE_CLICKED)) {
      if (!this->InteractWithActor()) {
        this->RequestMove();
      }
    }
    if (g_restoreSurfaces) {
      g_restoreSurfaces = 0;
      GetRenderSystemHolder()->TestDevice();
    }
    if (!ShouldRenderFrame()) {
      return;
    }
    g_renderer->ClearWorld();
    this->scene->OnProcess();
    if (this->scene->player) {
      this->camera->Update();
    } else {
      this->camera->Refresh();
    }
    g_actorPickNode.Clear();
    this->camera->Render();
    {
      const KoeRONpcTextContext textContext;
      g_windowMgr.UpdateFrameWindows();
      g_windowMgr.DrawWindows();
    }
    this->DrawCursor();
    if (g_renderer->Draw()) {
      g_renderer->Present(1);
      if (!this->displayed) {
        this->displayed = true;
        LogKoeROPhase("world-first-frame");
        LogKoeROPhase("world-cursor-drawn");
        if (this->mapSessionOpen) {
          if (GetRagConnection().SendTraditional(sizeof(kKoeROWorldReady), &kKoeROWorldReady)) {
            LogKoeROPhase("world-ready-queued", kKoeROWorldReady, sizeof(kKoeROWorldReady));
          } else {
            LogKoeROPhase("world-ready-send-failed", kKoeROWorldReady);
            this->CloseMapSession();
          }
        }
      }
    }
  }

  void OnUpdateEx(int) override {
  }

  int SendMsg(int event, int actor, int menuActor, int, int) override {
    if (event == MM_QUERYRSWNAME) {
      return reinterpret_cast<int>(this->mapName);
    }
    if (event == MM_QUIT) {
      g_modeMgr.Quit();
    }
    if (event == MM_CHOOSE_MENU && this->mapSessionOpen && this->menuOwner != 0 &&
        static_cast<std::uint32_t>(menuActor) == this->menuOwner && (actor == -1 || (actor >= 1 && actor <= 254))) {
      this->SendNpcAction(ID_CZ_CHOOSE_MENU, this->menuOwner, static_cast<std::uint8_t>(actor), "world-npc-choice-queued");
      this->menuOwner = 0;
      g_windowMgr.CloseWindow(WID_CHOOSEWND);
      return 0;
    }
    if ((event == MM_CLOSE_DIALOG || event == MM_REQ_NEXT_SCRIPT) && this->mapSessionOpen &&
        static_cast<std::uint32_t>(actor) == this->dialogActor && this->dialogActor != 0) {
      const bool close = event == MM_CLOSE_DIALOG;
      if (this->dialogAction != (close ? ID_CZ_CLOSE_DIALOG : ID_CZ_REQ_NEXT_SCRIPT)) {
        return 0;
      }
      const auto response = MakeKoeRONpcDialogResponse(this->dialogAction, this->dialogActor);
      this->dialogAction = 0;
      if (GetRagConnection().SendTraditional(static_cast<int>(response.size()), response.data())) {
        LogKoeROPhase(close ? "world-dialog-close-queued" : "world-dialog-next-queued",
                      close ? ID_CZ_CLOSE_DIALOG : ID_CZ_REQ_NEXT_SCRIPT, static_cast<int>(response.size()));
      } else {
        this->CloseMapSession();
      }
      if (close) {
        this->dialogActor = 0;
        g_windowMgr.CloseWindow(WID_SAYDIALOGWND);
      }
    }
    return 0;
  }

  void End() override {
    if (!this->handoffMapSession) {
      this->CloseMapSession();
    }
    g_windowMgr.CloseWindow(WID_SAYDIALOGWND);
    g_windowMgr.CloseWindow(WID_CHOOSEWND);
    g_actorPickNode.Clear();
    g_pathFinder.SetAttr(nullptr);
    this->scene->OnExitFrame();
    delete this->camera;
    delete this->scene;
    g_renderer->ClearFrame();
  }

private:
  void SendNpcAction(std::uint16_t id, std::uint32_t actor, std::uint8_t action, const char* phase) {
    const auto packet = MakeKoeRONpcAction(id, actor, action);
    if (GetRagConnection().SendTraditional(static_cast<int>(packet.size()), packet.data())) {
      LogKoeROPhase(phase, id, static_cast<int>(packet.size()));
    } else {
      LogKoeROPhase("world-npc-send-failed", id);
      this->CloseMapSession();
    }
  }

  bool InteractWithActor() {
    const auto* pick = g_actorPickNode.Pick(vector2d(static_cast<float>(g_mouse.x), static_cast<float>(g_mouse.y)));
    if (!pick) {
      return false;
    }
    const auto* actor = this->scene->GetGameActorByAID(pick->accountId);
    if (!actor || pick->job == JT_WARPNPC) {
      return false;
    }
    if (g_session.IsNpcJob(pick->job)) {
      this->SendNpcAction(ID_CZ_CONTACTNPC, pick->accountId, 1, "world-npc-contact-queued");
      return true;
    }
    if (actor->objectType != NPC_MOB_TYPE || actor->render.state == ST_DEAD) {
      return false;
    }
    const auto packet = MakeKoeROAttackRequest(pick->accountId, KoeROPacketPadding());
    if (GetRagConnection().SendTraditional(static_cast<int>(packet.size()), packet.data())) {
      LogKoeROPhase("world-attack-queued", kKoeROAttackRequest, static_cast<int>(packet.size()));
    } else {
      LogKoeROPhase("world-attack-send-failed", kKoeROAttackRequest);
      this->CloseMapSession();
    }
    return true;
  }

  void ChangeMap(std::span<const char, kKoeROMapMoveLength> packet, bool connected) {
    const auto move = DecodeKoeROMapMove(packet);
    if (!connected || move.map.empty() || move.x < 0 || move.x > 1023 || move.y < 0 || move.y > 1023) {
      LogKoeROPhase("world-map-change-invalid", ID_ZC_NPCACK_MAPMOVE, static_cast<int>(packet.size()));
      g_modeMgr.Switch(MT_LOGIN, "login.rsw");
      return;
    }
    const std::string map(move.map);
    if (!ProbeKoeROMapResources(map.c_str())) {
      LogKoeROPhase("world-map-change-resources-unavailable", ID_ZC_NPCACK_MAPMOVE, static_cast<int>(packet.size()));
      g_modeMgr.Switch(MT_LOGIN, "login.rsw");
      return;
    }
    g_session.SetNavigationPlayerMap(map.c_str());
    g_session.SetPlayerPosition(move.x, move.y, g_session.m_playerDir);
    this->handoffMapSession = true;
    LogKoeROPhase("world-map-change-handoff", ID_ZC_NPCACK_MAPMOVE, static_cast<int>(packet.size()));
    g_modeMgr.Switch(MT_GAME, (map + ".rsw").c_str());
  }

  void ReceiveDialog(std::uint16_t id, std::span<const char> packet) {
    const KoeRONpcTextContext textContext;
    const bool say = id == ID_ZC_SAY_DIALOG;
    const std::size_t actorOffset = say ? 4 : 2;
    if (packet.size() < actorOffset + sizeof(this->dialogActor)) {
      return;
    }
    std::uint32_t actor;
    std::memcpy(&actor, packet.data() + actorOffset, sizeof(actor));
    if (actor == 0) {
      return;
    }
    UIWindow* window = g_windowMgr.EnsureWindow(WID_SAYDIALOGWND);
    if (!window) {
      return;
    }
    if (actor != this->dialogActor) {
      window->SendMsg(nullptr, UM_DISABLENEXTBUTTON, 0, 0, 0, 0);
      window->SendMsg(nullptr, UM_CLEAR_ITEM, 0, 0, 0, 0);
      this->dialogActor = actor;
      this->dialogAction = 0;
    }
    if (say) {
      const auto text = NormalizeKoeRONpcText(std::string_view(packet.data() + 8, packet.size() - 8));
      window->SendMsg(nullptr, UM_SETSAYDIALOG, reinterpret_cast<std::intptr_t>(text.c_str()), actor, 0, 0);
    } else {
      window->SendMsg(nullptr, UM_SETSAYDIALOG, 0, actor, 0, 0);
      window->SendMsg(nullptr, UM_DISABLENEXTBUTTON, 0, 0, 0, 0);
      const bool close = id == ID_ZC_CLOSE_DIALOG;
      this->dialogAction = close ? ID_CZ_CLOSE_DIALOG : ID_CZ_REQ_NEXT_SCRIPT;
      window->SendMsg(nullptr, close ? UM_ENABLECLOSEBUTTON : UM_ENABLENEXTBUTTON, 0, 0, 0, 0);
      LogKoeROPhase(close ? "world-dialog-close-available" : "world-dialog-next-available", id, static_cast<int>(packet.size()));
    }
  }

  void RequestMove() {
    int column, row;
    if (!this->PickScreenTerrain(column, row) || column < 0 || column > 1023 || row < 0 || row > 1023 ||
        !this->scene->terrain->Walkable(column, row)) {
      LogKoeROPhase("world-move-ground-unavailable");
      return;
    }
    const auto& position = this->scene->player->render.position;
    int startColumn, startRow, subColumn, subRow;
    this->WorldSubcell(position.x, position.z, startColumn, startRow, subColumn, subRow);
    if (column == startColumn && row == startRow) {
      LogKoeROPhase("world-move-same-cell");
      return;
    }
    if (!this->CanFindPath(startColumn, startRow, subColumn, subRow, column, row)) {
      LogKoeROPhase("world-move-local-route-unavailable");
      return;
    }
    const auto packet = MakeKoeROMoveRequest(column, row, KoeROPacketPadding());
    if (GetRagConnection().SendTraditional(static_cast<int>(packet.size()), packet.data())) {
      LogKoeROPhase("world-move-queued", kKoeROMoveRequest, static_cast<int>(packet.size()));
      this->moveRequestTick = timeGetTime();
      this->awaitingMoveReply = true;
    } else {
      LogKoeROPhase("world-move-send-failed", kKoeROMoveRequest);
      this->CloseMapSession();
    }
  }

  void CloseMapSession() {
    if (!this->mapSessionOpen) {
      return;
    }
    auto& connection = GetRagConnection();
    connection.Close();
    connection.ResetQueue();
    this->mapSessionOpen = false;
  }

  void PollMapSession() {
    auto& connection = GetRagConnection();
    const bool connected = connection.NativeSocket() != INVALID_SOCKET && connection.Update();
    auto& input = connection.Input();
    int& loggedPackets = this->displayed ? this->loggedPacketsAfterFrame : this->loggedPacketsBeforeFrame;
    for (int count = 0; this->inspectMapPackets && input.GetSize() > 0 && count < 64; ++count) {
      const std::span<const char> bytes(input.Data(), static_cast<std::size_t>(input.GetSize()));
      const auto frame = InspectKoeROWorldPacket(bytes);
      if (frame.status == KoeROReplyStatus::Pending) {
        if (!connected) {
          LogKoeROPhase("world-packet-truncated", frame.id, frame.length);
        }
        break;
      }
      if (frame.status != KoeROReplyStatus::Ready) {
        LogKoeROPhase(frame.status == KoeROReplyStatus::Invalid ? "world-packet-invalid-length" : "world-packet-unframed",
                      frame.id);
        this->inspectMapPackets = false;
        break;
      }
      if (loggedPackets < 64) {
        LogKoeROPhase(this->displayed ? "world-packet-received" : "world-packet-before-first-frame", frame.id, frame.length);
        ++loggedPackets;
      }
      const auto* packet = reinterpret_cast<const unsigned char*>(bytes.data());
      if (frame.id == ID_ZC_NPCACK_MAPMOVE) {
        this->ChangeMap(bytes.first<kKoeROMapMoveLength>(), connected);
        input.RemoveData(frame.length);
        return;
      } else if (frame.id == ID_ZC_NPCACK_SERVERMOVE) {
        LogKoeROPhase("world-map-server-change-unhandled", frame.id, frame.length);
        input.RemoveData(frame.length);
        g_modeMgr.Switch(MT_LOGIN, "login.rsw");
        return;
      } else if (frame.id == ID_ZC_COUPLESTATUS && IsKoeROClassicStatPacket(bytes.first(frame.length))) {
        this->ReceiveStatusBonus(packet);
        if (!this->loggedClassicStats) {
          LogKoeROPhase("world-classic-stat-applied", frame.id, frame.length);
          this->loggedClassicStats = true;
        }
      } else if (frame.id == ID_ZC_NOTIFY_STANDENTRY) {
        const bool applied = this->ReceiveKoeROStandEntry(packet);
        if (this->loggedActorPackets < 16) {
          LogKoeROPhase(applied ? "world-actor-applied" : "world-actor-skipped", frame.id, frame.length);
          ++this->loggedActorPackets;
        }
      } else if (frame.id == ID_ZC_NOTIFY_VANISH) {
        this->ReceiveActorDisappear(packet);
      } else if (frame.id == ID_ZC_NOTIFY_ACT) {
        if (this->ReceiveKoeROActorAction(packet)) {
          LogKoeROPhase("world-player-action-received", frame.id, frame.length);
        }
      } else if (frame.id == ID_ZC_SAY_DIALOG || frame.id == ID_ZC_WAIT_DIALOG || frame.id == ID_ZC_CLOSE_DIALOG) {
        this->ReceiveDialog(frame.id, bytes.first(frame.length));
      } else if (frame.id == ID_ZC_MENU_LIST && frame.length >= 9) {
        std::uint32_t owner;
        std::memcpy(&owner, packet + 4, sizeof(owner));
        if (owner != 0 && frame.length <= 2048) {
          const KoeRONpcTextContext textContext;
          this->menuOwner = owner;
          this->dialogAction = 0;
          this->ReceiveWindow17Entries(packet);
          LogKoeROPhase("world-npc-menu-available", frame.id, frame.length);
        }
      } else if (frame.id == ID_ZC_NOTIFY_PLAYERMOVE) {
        this->awaitingMoveReply = false;
        const bool applied = this->ReceiveKoeROPlayerMove(packet);
        LogKoeROPhase(applied ? "world-move-confirmed" : "world-move-skipped", frame.id, frame.length);
      } else if (frame.id == ID_ZC_PAR_CHANGE && packet[2] == SP_SPEED && packet[3] == 0) {
        std::int32_t speed;
        std::memcpy(&speed, packet + 4, sizeof(speed));
        if (speed > 0) {
          g_session.m_moveSpeed = speed;
        }
      }
      input.RemoveData(frame.length);
    }
    if (!this->inspectMapPackets) {
      input.RemoveData(input.GetSize());
    }
    if (!connected) {
      LogKoeROPhase("world-map-session-closed");
      this->CloseMapSession();
    } else if (this->awaitingMoveReply && timeGetTime() - this->moveRequestTick >= 2000) {
      LogKoeROPhase("world-move-no-confirmation", kKoeROMoveRequest);
      this->awaitingMoveReply = false;
    }
  }

  void LoadPlayerSprite() {
    const int job = g_session.GetDisplayJob();
    const int spriteJob = g_session.GetSpriteJob(job, 0, true);
    if (job < 0 || spriteJob < 0 ||
        static_cast<std::size_t>(spriteJob) >= g_session.m_bodyJobNames.size() ||
        static_cast<std::size_t>(spriteJob) >= g_session.m_imfNames.size()) {
      LogKoeROPhase("world-player-job-unsupported");
      return;
    }

    this->scene->CreatePlayer();
    auto* player = this->scene->player;
    if (!player->equipSprites[SPRITE_LAYER_BODY] || !player->equipActions[SPRITE_LAYER_BODY]) {
      LogKoeROPhase("world-player-body-missing");
      this->scene->player = nullptr;
      this->scene->RemoveObject(player);
      return;
    }
    player->render.trackBounds = 0;
    if (player->equipSprites[SPRITE_LAYER_HEAD] && player->equipActions[SPRITE_LAYER_HEAD]) {
      LogKoeROPhase("world-player-ready");
    } else {
      LogKoeROPhase("world-player-head-missing");
    }
  }

  bool displayed = false;
  bool mapSessionOpen = false;
  bool handoffMapSession = false;
  bool inspectMapPackets = true;
  bool loggedClassicStats = false;
  bool awaitingMoveReply = false;
  std::uint32_t dialogActor = 0;
  std::uint32_t menuOwner = 0;
  std::uint16_t dialogAction = 0;
  std::uint32_t moveRequestTick = 0;
  int loggedActorPackets = 0;
  int loggedPacketsBeforeFrame = 0;
  int loggedPacketsAfterFrame = 0;
};
}
#endif

// STATIC: 0x013495b8
// GLOBAL: gl_24475
CModeMgr g_modeMgr = {1};

// OFFSET: 0x00AD6450
// FUNCTION: fn_17831
CGameMode* CModeMgr::GetGameMode() {
  return this->state == 1 ? static_cast<CGameMode*>(this->currentMode) : nullptr;
}

// OFFSET: 0x00AD6460
// FUNCTION: fn_17832
CLoginMode* CModeMgr::GetLoginMode() {
  return this->state == 0 ? static_cast<CLoginMode*>(this->currentMode) : nullptr;
}

// OFFSET: 0x00AD6820
// FUNCTION: fn_17846
void CModeMgr::Run(int mode, const char* name) {
  this->state = mode;
  this->nextState = mode;
  std::strcpy(this->modeName, name);
  std::strcpy(this->nextModeName, name);
  while (this->running && !g_modalImmediate) {
    this->state = this->nextState;
    std::strcpy(this->modeName, this->nextModeName);
    switch (this->state) {
    case MT_LOGIN:
      this->currentMode = new CLoginMode();
      break;
    case MT_GAME:
#ifdef KOERO_LEGACY
      this->currentMode = new CKoeROMapViewMode();
#else
      this->currentMode = new CGameMode();
#endif
      break;
    }

    this->currentMode->Initialize(this->modeName);
    this->currentMode->Run();
    this->currentMode->End();
    delete this->currentMode;
    this->currentMode = nullptr;
  }
}

// OFFSET: 0x00AD66D0
// FUNCTION: fn_17835
void CMode::OnChangeState(int) {
}

// OFFSET: 0x00AD66E0
// FUNCTION: fn_17836
void CMode::End() {
}

// OFFSET: 0x00AD66F0
// FUNCTION: fn_17837
void CMode::Initialize(const char*) {
}

// OFFSET: 0x00AD6700
// FUNCTION: fn_17838
void CMode::OnUpdateEx(int) {
}

// OFFSET: 0x00AD6720
// FUNCTION: fn_17840
void CMode::Update() {
}

// OFFSET: 0x00AD6710
// FUNCTION: fn_17839
int CMode::Run() {
  return 0;
}
