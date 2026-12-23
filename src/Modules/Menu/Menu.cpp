#include "Menu.hpp"
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_dx12.h"
#include <d3d12.h>
#include <dxgi1_4.h>
#include "MinHook.h"
#include <cstdio>
#include <fstream>
#include <string>
#include <sstream>
#include "../../Features/Player/GodMode.hpp"
#include "../../Features/Player/SetExp.hpp"
#include "../../Features/Player/AsuraPower.hpp"
#include "../../Features/Economy/Currency.hpp"
#include "../../Features/Economy/LuckyDecomposer.hpp"
#include "../../Features/Economy/DailyTasks.hpp"
#include "../../Features/Unlock/Walkman.hpp"
#include "../../Features/Unlock/BossSkills.hpp"
#include "../../Features/Unlock/Achievements.hpp"
#include "../../Features/Unlock/Statues.hpp"
#include "../../Features/AntiCheat/AntiCheat.hpp"
#include "../../Features/Tools/SignatureDumper.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace Menu
{
  ConfigData         Config;
  static std::string g_IniPath;

  std::string GetConfigPath()
  {
    char    path[MAX_PATH];
    HMODULE hMod = NULL;
    GetModuleHandleExA(
      GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR) &GetConfigPath,
      &hMod
    );
    if (hMod && GetModuleFileNameA(hMod, path, MAX_PATH)) {
      std::string fullPath(path);
      size_t      lastSlash = fullPath.find_last_of("\\/");
      if (lastSlash != std::string::npos) {
        return fullPath.substr(0, lastSlash) + ("\\config.txt");
      }
    }
    return ("config.txt");
  }

  static float SafeParseFloat(const std::string& value, float defaultValue)
  {
    try {
      return std::stof(value);
    } catch (...) {
      return defaultValue;
    }
  }

  void ConfigData::LoadConfig()
  {
    std::ifstream f(GetConfigPath());
    if (!f.is_open())
      return;

    std::string line;
    while (std::getline(f, line)) {
      std::istringstream is_line(line);
      std::string        key;
      if (std::getline(is_line, key, '=')) {
        std::string value;
        if (std::getline(is_line, value)) {
          if (key == ("god_mode"))
            bGodMode = (value == "1");
          else if (key == ("god_mode_infinite_hp"))
            bGodMode_InfiniteHP = (value == "1");
          else if (key == ("god_mode_damage"))
            bGodMode_Damage = (value == "1");
          else if (key == ("god_mode_speed"))
            bGodMode_Speed = (value == "1");
          else if (key == ("god_mode_damage_val"))
            fGodModeDamage = SafeParseFloat(value, fGodModeDamage);
          else if (key == ("god_mode_speed_val"))
            fGodModeSpeedMultiplier = SafeParseFloat(value, fGodModeSpeedMultiplier);
          else if (key == ("no_cooldown"))
            bNoCooldown = (value == "1");
          else if (key == ("lucky_decomposer"))
            bLuckyDecomposer = (value == "1");
          else if (key == ("free_store"))
            bFreeStore = (value == "1");
        }
      }
    }
  }

  void ConfigData::SaveConfig()
  {
    std::ofstream out(GetConfigPath());
    if (!out.is_open())
      return;

    out << ("god_mode=") << (bGodMode ? "1" : "0") << "\n";
    out << ("god_mode_infinite_hp=") << (bGodMode_InfiniteHP ? "1" : "0") << "\n";
    out << ("god_mode_damage=") << (bGodMode_Damage ? "1" : "0") << "\n";
    out << ("god_mode_speed=") << (bGodMode_Speed ? "1" : "0") << "\n";
    out << ("god_mode_damage_val=") << fGodModeDamage << "\n";
    out << ("god_mode_speed_val=") << fGodModeSpeedMultiplier << "\n";
    out << ("no_cooldown=") << (bNoCooldown ? "1" : "0") << "\n";
    out << ("lucky_decomposer=") << (bLuckyDecomposer ? "1" : "0") << "\n";
    out << ("free_store=") << (bFreeStore ? "1" : "0") << "\n";
  }

  typedef HRESULT(__stdcall* Present_t)(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
  Present_t oPresent = nullptr;

  typedef HRESULT(__stdcall* ResizeBuffers_t)(
    IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags
  );
  ResizeBuffers_t oResizeBuffers = nullptr;

  typedef LRESULT(CALLBACK* WNDPROC)(HWND, UINT, WPARAM, LPARAM);
  WNDPROC oWndProc                                         = nullptr;

  HWND                    window                           = nullptr;
  ID3D11Device*           pDevice                          = nullptr;
  ID3D11DeviceContext*    pContext                         = nullptr;
  ID3D11RenderTargetView* mainRenderTargetView             = nullptr;
  bool                    init                             = false;

  ID3D12Device*              g_pd3dDevice                  = nullptr;
  ID3D12DescriptorHeap*      g_pd3dRtvDescHeap             = nullptr;
  ID3D12DescriptorHeap*      g_pd3dSrvDescHeap             = nullptr;
  ID3D12CommandQueue*        g_pd3dCommandQueue            = nullptr;
  ID3D12GraphicsCommandList* g_pd3dCommandList             = nullptr;
  ID3D12CommandAllocator*    g_commandAllocators[3]        = {};
  ID3D12Resource*            g_mainRenderTargetResource[3] = {};
  UINT                       g_NUM_FRAMES_IN_FLIGHT        = 3;
  bool                       initDX12                      = false;

  typedef void(__stdcall* ExecuteCommandLists_t)(
    ID3D12CommandQueue* queue, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists
  );
  ExecuteCommandLists_t oExecuteCommandLists = nullptr;

  void CleanupRenderTargetDX12()
  {
    for (UINT i = 0; i < g_NUM_FRAMES_IN_FLIGHT; i++) {
      if (g_mainRenderTargetResource[i]) {
        g_mainRenderTargetResource[i]->Release();
        g_mainRenderTargetResource[i] = nullptr;
      }
    }
  }

  void CreateRenderTargetDX12(IDXGISwapChain* pSwapChain, ID3D12Device* pDevice)
  {
    for (UINT i = 0; i < g_NUM_FRAMES_IN_FLIGHT; i++) {
      ID3D12Resource* pBackBuffer = nullptr;
      pSwapChain->GetBuffer(i, __uuidof(ID3D12Resource), (void**) &pBackBuffer);
      D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = g_pd3dRtvDescHeap->GetCPUDescriptorHandleForHeapStart();
      rtvHandle.ptr += i * pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
      pDevice->CreateRenderTargetView(pBackBuffer, nullptr, rtvHandle);
      g_mainRenderTargetResource[i] = pBackBuffer;
    }
  }

  void CleanupRenderTarget()
  {
    if (mainRenderTargetView) {
      mainRenderTargetView->Release();
      mainRenderTargetView = nullptr;
    }
  }

  void CreateRenderTarget(IDXGISwapChain* pSwapChain)
  {
    ID3D11Texture2D* pBackBuffer;
    pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*) &pBackBuffer);
    pDevice->CreateRenderTargetView(pBackBuffer, NULL, &mainRenderTargetView);
    pBackBuffer->Release();
  }

  static bool IsMouseMessage(UINT uMsg)
  {
    return uMsg == WM_MOUSEMOVE || uMsg == WM_LBUTTONDOWN || uMsg == WM_LBUTTONUP || uMsg == WM_RBUTTONDOWN
        || uMsg == WM_RBUTTONUP || uMsg == WM_MOUSEWHEEL || uMsg == WM_XBUTTONDOWN || uMsg == WM_XBUTTONUP;
  }

  static bool IsKeyboardMessage(UINT uMsg)
  {
    return uMsg == WM_KEYDOWN || uMsg == WM_KEYUP || uMsg == WM_CHAR || uMsg == WM_SYSKEYDOWN || uMsg == WM_SYSKEYUP;
  }

  LRESULT __stdcall WndProc(const HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
  {
    if (uMsg == WM_KEYDOWN && wParam == VK_INSERT) {
      Config.bMenuOpen = !Config.bMenuOpen;
      return 1;
    }

    if (Config.bMenuOpen) {
      ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam);

      ImGuiIO& io = ImGui::GetIO();

      // Block mouse input to the game ONLY if ImGui wants to capture it (e.g. hovering over the menu)
      if (io.WantCaptureMouse && IsMouseMessage(uMsg)) {
        return 1;
      }

      // Block keyboard input to the game ONLY if ImGui is focused on a text input
      if (io.WantCaptureKeyboard && IsKeyboardMessage(uMsg)) {
        return 1;
      }
    }

    return CallWindowProc(oWndProc, hWnd, uMsg, wParam, lParam);
  }

  HRESULT __stdcall hkResizeBuffers(
    IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags
  )
  {
    CleanupRenderTarget();
    if (initDX12)
      CleanupRenderTargetDX12();

    HRESULT hr = oResizeBuffers(pSwapChain, BufferCount, Width, Height, NewFormat, SwapChainFlags);

    if (pDevice)
      CreateRenderTarget(pSwapChain);
    if (initDX12 && g_pd3dDevice)
      CreateRenderTargetDX12(pSwapChain, g_pd3dDevice);

    return hr;
  }

  void DrawMenuUI()
  {
    if (Config.bMenuOpen) {
      ImGui::SetNextWindowSize(ImVec2(650, 650), ImGuiCond_FirstUseEver);
      ImGui::Begin(
        ("Otherworld Legends v" PROJECT_VERSION), nullptr,
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
      );

      if (ImGui::BeginTabBar("CheatTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
        // Player Tab menu
        if (ImGui::BeginTabItem("Player")) {
          ImGui::BeginChild("PlayerChild", ImVec2(0, -65), false, 0);

          ImGui::Checkbox("God Mode (Master)", &Config.bGodMode);
          if (ImGui::TreeNode("God Mode Settings")) {
            ImGui::Checkbox("Infinite HP", &Config.bGodMode_InfiniteHP);
            ImGui::Checkbox("High Damage", &Config.bGodMode_Damage);
            ImGui::InputFloat("Damage##GodModeDamage", &Config.fGodModeDamage, 100.0f, 1000.0f, "%.0f");
            if (Config.fGodModeDamage < 1.0f)
              Config.fGodModeDamage = 1.0f;
            if (Config.fGodModeDamage > 1e38f)
              Config.fGodModeDamage = 1e38f;
            ImGui::Checkbox("Movement Speed", &Config.bGodMode_Speed);
            ImGui::SliderFloat("##GodModeSpeed", &Config.fGodModeSpeedMultiplier, 1.0f, 15.0f);
            ImGui::TreePop();
          }

          ImGui::Checkbox("No Cooldown skills", &Config.bNoCooldown);

          ImGui::Separator();
          ImGui::Text("Set Player Exp)");
          int advLevel  = Features::Player::SetExp::GetLevel();
          int advMaxLv  = Features::Player::SetExp::GetMaxLevel();
          int advExp    = Features::Player::SetExp::GetExp();
          int advPend   = Features::Player::SetExp::GetPendingExp();
          int expToNext = Features::Player::SetExp::GetExpToNextLevel();
          int expToMax  = Features::Player::SetExp::GetExpToMaxLevel();
          if (advLevel >= 0) {
            ImGui::Text("Level: %d / %d  |  Exp: %d  |  Pending: %d", advLevel, advMaxLv, advExp, advPend);
            if (expToMax == 0 && advPend == 0) {
              ImGui::TextDisabled("Max Level Reached");
            }
            else if (expToMax >= 0) {
              ImGui::TextDisabled("Need Next Lv: %d  |  Need Max (Lv %d): %d", expToNext, advMaxLv, expToMax);
            }
          }
          else {
            ImGui::TextDisabled("Level: N/A");
          }

          static int s_AddExpAmount = 1000;
          ImGui::SetNextItemWidth(140.0f);
          ImGui::InputInt("Exp Amount##SetExpAmount", &s_AddExpAmount, 100, 1000);
          if (s_AddExpAmount < 1)
            s_AddExpAmount = 1;
          if (expToMax > 0 && s_AddExpAmount > expToMax)
            s_AddExpAmount = expToMax;
          else if (s_AddExpAmount > 999999)
            s_AddExpAmount = 999999;
          ImGui::SameLine();
          if (ImGui::Button("+Add Exp##SetExpAdd") && expToMax != 0) {
            Features::Player::SetExp::AddExp(s_AddExpAmount);
          }
          ImGui::TextDisabled("Tip: Open Chronicles of Adventures after +Add Exp to animate & unlock rewards.");

          ImGui::Separator();
          ImGui::Text("Power of Asura");
          int32_t asuraPoints = Features::Player::AsuraPower::GetPoints();
          if (asuraPoints >= 0) {
            ImGui::Text("Points: %d / %d", asuraPoints, Features::Player::AsuraPower::kMaxPoints);
          }
          else {
            ImGui::TextDisabled("Points: N/A");
          }

          static int s_AsuraAmount = 1000;
          ImGui::SetNextItemWidth(140.0f);
          ImGui::InputInt("##AsuraPowerAmt", &s_AsuraAmount, 100, 1000);
          if (s_AsuraAmount < 0)
            s_AsuraAmount = 0;
          if (s_AsuraAmount > Features::Player::AsuraPower::kMaxPoints)
            s_AsuraAmount = Features::Player::AsuraPower::kMaxPoints;

          ImGui::SameLine();
          if (ImGui::Button("Set##AsuraSet")) {
            Features::Player::AsuraPower::SetPoints(s_AsuraAmount);
          }
          ImGui::SameLine();
          if (ImGui::Button("+Add##AsuraAdd")) {
            Features::Player::AsuraPower::AddPoints(s_AsuraAmount);
          }
          ImGui::SameLine();
          if (ImGui::Button("Max (50000)##AsuraMax")) {
            Features::Player::AsuraPower::MaxPoints();
          }
          if (ImGui::Button("Unlock All Asura Schemes (9/9)##AsuraSchemes")) {
            Features::Player::AsuraPower::UnlockAllSchemes();
          }
          ImGui::TextDisabled("Cap: 50,000 points. Persists immediately; cannot drop below already-invested points.");

          ImGui::EndChild();
          ImGui::EndTabItem();
        }

        // Economy Tab menu
        if (ImGui::BeginTabItem("Economy")) {
          ImGui::BeginChild("EconomyChild", ImVec2(0, -65), false, 0);

          ImGui::Checkbox("Always Lucky Decomposer", &Config.bLuckyDecomposer);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Forces the lobby Decomposer slot rolls to always hit the 1.4x max payout.");

          ImGui::Checkbox("Free Lobby Shops", &Config.bFreeStore);
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Sets lobby in-game currency shop & hero upgrade costs to 0 (Store stones/skills/styles, fragment "
              "unlocks, NPC skins, Bar drinks, Garden seeds/plots, Season/Event exchange shops, Hero Level-Up, Naga "
              "Power, Mythic Divinity, and Power of Asura reset/scheme costs; excludes real-money IAP). Reopen open "
              "shop tabs to refresh displayed prices."
            );
          }

          if (ImGui::Button("Complete Commissions##CompleteCommissions")) {
            Features::Economy::DailyTasks::CompleteCommissions();
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Instantly completes all active Daily Box / Commission Board missions.");
          ImGui::SameLine();
          if (ImGui::Button("Complete Daily Tasks##CompleteDailyTasks")) {
            Features::Economy::DailyTasks::CompleteDailyTasks();
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Instantly completes all Daily Activity / Mirage Pass daily quest.");
          ImGui::Separator();

          ImGui::TextWrapped(
            "Use inside the lobby. Static stones/consumables persist after spending something and relogging."
          );
          ImGui::Spacing();

          using CurrencyType = Features::Currency::CurrencyType;
          struct CurrencyRow
          {
            CurrencyType type;
            const char*  label;
          };

          static int s_CurrencyAmount[static_cast<size_t>(CurrencyType::Count)] = {100, 100, 100, 100, 100,
                                                                                   100, 100, 100, 100, 100,
                                                                                   100, 100, 100, 100, 100};

          auto RenderCurrencyTable = [&](const char* tableId, const CurrencyRow* rows, size_t count) {
            if (
              ImGui::BeginTable(
                tableId, 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp
              )
            ) {
              ImGui::TableSetupColumn("Currency", ImGuiTableColumnFlags_WidthStretch);
              ImGui::TableSetupColumn("Current", ImGuiTableColumnFlags_WidthFixed, 70.0f);
              ImGui::TableSetupColumn("Amount", ImGuiTableColumnFlags_WidthFixed, 120.0f);
              ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 115.0f);
              ImGui::TableHeadersRow();

              for (size_t i = 0; i < count; ++i) {
                const auto& row      = rows[i];
                const int   idx      = static_cast<int>(row.type);
                int&        inputVal = s_CurrencyAmount[idx];

                ImGui::TableNextRow();
                ImGui::PushID(idx);

                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(row.label);

                ImGui::TableSetColumnIndex(1);
                int32_t cur = Features::Currency::GetCurrency(row.type);
                if (cur >= 0)
                  ImGui::Text("%d", cur);
                else
                  ImGui::TextUnformatted("--");

                ImGui::TableSetColumnIndex(2);
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputInt("##amt", &inputVal, 10, 100);
                if (inputVal < 0)
                  inputVal = 0;
                if (inputVal > Features::Currency::kMaxCurrencyValue)
                  inputVal = Features::Currency::kMaxCurrencyValue;

                ImGui::TableSetColumnIndex(3);
                if (ImGui::Button("Set", ImVec2(48, 0)))
                  Features::Currency::SetCurrency(row.type, inputVal);
                ImGui::SameLine();
                if (ImGui::Button("+Add", ImVec2(54, 0)))
                  Features::Currency::AddCurrency(row.type, inputVal);

                ImGui::PopID();
              }

              ImGui::EndTable();
            }
          };

          if (ImGui::CollapsingHeader("Stones & Consumables", ImGuiTreeNodeFlags_DefaultOpen)) {
            static constexpr CurrencyRow kPrimaryRows[] = {
              {CurrencyType::SoulStone,           "Soul Stones"           },
              {CurrencyType::BlueStone,           "Sapphires"             },
              {CurrencyType::RedStone,            "Rubies"                },
              {CurrencyType::WeaponUpgradeTicket, "Weapon Enhancer Ticket"},
              {CurrencyType::RebornCard,          "Resurrection Card"     },
              {CurrencyType::Fertilizer,          "Fertilizer"            },
              {CurrencyType::ProbationTicket,     "Trial Ticket"          },
            };
            RenderCurrencyTable("CurrencyPrimaryTable", kPrimaryRows, sizeof(kPrimaryRows) / sizeof(kPrimaryRows[0]));
          }

          if (
            ImGui::CollapsingHeader(
              "Fragments, Pets & Events (Carefull dealt with this)", ImGuiTreeNodeFlags_DefaultOpen
            )
          ) {
            static constexpr CurrencyRow kResourceRows[] = {
              {CurrencyType::UniversalHeroFragment, "Universal Hero Fragment"},
              {CurrencyType::SkinFragment,          "Skin Fragment"          },
              {CurrencyType::PetFood,               "Pet Food"               },
              {CurrencyType::PetToy,                "Pet Toy"                },
              {CurrencyType::MiragePassKey,         "Mirage Pass Key"        },
              {CurrencyType::PurificationSolution,  "Purification Solution"  },
              {CurrencyType::GachaCoin,             "Gacha Coin"             },
              {CurrencyType::SeasonCoin,            "Season Coin"            },
            };
            RenderCurrencyTable(
              "CurrencyResourceTable", kResourceRows, sizeof(kResourceRows) / sizeof(kResourceRows[0])
            );
          }

          ImGui::EndChild();
          ImGui::EndTabItem();
        }

        // Unlock Tab menu
        if (ImGui::BeginTabItem("Unlock")) {
          ImGui::BeginChild("UnlockChild", ImVec2(0, -65), false, 0);

          ImGui::TextWrapped("Use inside the lobby. Reopen open NPC or Achievement windows to refresh.");
          ImGui::Spacing();

          if (ImGui::Button("Unlock All Walkman Tapes##UnlockWalkman", ImVec2(-1, 30))) {
            Features::Unlock::Walkman::UnlockAll();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Repairs the lobby Walkman (if locked) and unlocks all music tapes in AlbumConfig/AlbumName."
            );
          }

          if (ImGui::Button("Unlock All Boss Skills (Khan)##UnlockBossSkills", ImVec2(-1, 30))) {
            Features::Unlock::BossSkills::UnlockAll();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Unlocks all boss skills at Khan (ExSkillNPC) so you can equip any boss-skill starting weapon without "
              "grinding parts."
            );
          }

          if (ImGui::Button("Complete All Achievements##CompleteAchievements", ImVec2(-1, 30))) {
            Features::Unlock::Achievements::CompleteAll();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Marks all achievements complete, saves in one flush, and syncs achievement skins & Steam achievements. "
              "Use the in-game Claim All button on each page to collect Soul Stone rewards."
            );
          }

          if (ImGui::Button("Unlock All Statues##UnlockStatues", ImVec2(-1, 30))) {
            Features::Unlock::Statues::UnlockAll();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Unlocks all Achievement Room Boss, Monster (Level 3 Max), and Special/Anniversary statues. "
              "Active statues in the room light up immediately; Special statues become placeable in Edit Mode."
            );
          }

          if (ImGui::Button("Unlock Achievement Room Scenes##UnlockRoomScenes", ImVec2(-1, 30))) {
            Features::Unlock::Statues::UnlockAllRoomScenes();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
              "Unlocks all Achievement Room floor/room scenes (FloorSkinConfigData) without gathering scene pieces. "
              "Switch tabs or reopen Edit Mode to refresh."
            );
          }

          ImGui::EndChild();
          ImGui::EndTabItem();
        }

        // Tools Tab menu
        if (ImGui::BeginTabItem("Tools")) {
          ImGui::BeginChild("ToolsChild", ImVec2(0, -65), false, 0);

          if (ImGui::Button("Dump Offset Signatures", ImVec2(-1, 30))) {
            Features::SignatureDumper::DumpSignatures();
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Dumps structural signatures (Type/Index) to config.json based on current Offsets.hpp.");

          if (ImGui::Button("Generate Offsets.hpp", ImVec2(-1, 30))) {
            Features::SignatureDumper::GenerateOffsetsHpp();
          }
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Reads config.json and uses structural signatures to generate a new Offsets_New.hpp!");

          ImGui::EndChild();
          ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
      }

      // Save Config button
      ImGui::Separator();
      if (ImGui::Button("Save Config", ImVec2(-1, 0))) {
        Config.SaveConfig();
      }
      ImGui::Separator();
      ImGui::TextColored(ImVec4(0.2f, 0.8f, 0.2f, 1.0f), "[INSERT] show/hide menu");

      ImGui::End();
    }
  }

  void SetupImGuiStyleAndConfig()
  {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    char    path[MAX_PATH];
    HMODULE hMod = NULL;
    GetModuleHandleExA(
      GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR) &GetConfigPath,
      &hMod
    );
    if (hMod && GetModuleFileNameA(hMod, path, MAX_PATH)) {
      std::string fullPath(path);
      size_t      lastSlash = fullPath.find_last_of("\\/");
      if (lastSlash != std::string::npos) {
        g_IniPath      = fullPath.substr(0, lastSlash) + ("\\imgui.ini");
        io.IniFilename = g_IniPath.c_str();
      }
    }

    ImGui::StyleColorsDark();

    // --- Apply Styling ---
    ImGuiStyle& style                 = ImGui::GetStyle();
    style.WindowRounding              = 8.0f;
    style.FrameRounding               = 6.0f;
    style.PopupRounding               = 6.0f;
    style.ScrollbarRounding           = 6.0f;
    style.GrabRounding                = 6.0f;
    style.TabRounding                 = 6.0f;

    style.WindowPadding               = ImVec2(12, 12);
    style.FramePadding                = ImVec2(8, 4);
    style.ItemSpacing                 = ImVec2(8, 8);
    style.ItemInnerSpacing            = ImVec2(6, 6);

    // Custom Dark/Vibrant Palette
    ImVec4* colors                    = style.Colors;
    colors[ImGuiCol_WindowBg]         = ImVec4(0.08f, 0.08f, 0.09f, 0.96f);
    colors[ImGuiCol_Header]           = ImVec4(0.18f, 0.18f, 0.20f, 1.00f);
    colors[ImGuiCol_HeaderHovered]    = ImVec4(0.24f, 0.24f, 0.26f, 1.00f);
    colors[ImGuiCol_HeaderActive]     = ImVec4(0.30f, 0.30f, 0.32f, 1.00f);
    colors[ImGuiCol_Button]           = ImVec4(0.20f, 0.25f, 0.30f, 1.00f);
    colors[ImGuiCol_ButtonHovered]    = ImVec4(0.26f, 0.35f, 0.44f, 1.00f);
    colors[ImGuiCol_ButtonActive]     = ImVec4(0.36f, 0.45f, 0.54f, 1.00f);
    colors[ImGuiCol_FrameBg]          = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]   = ImVec4(0.18f, 0.18f, 0.20f, 1.00f);
    colors[ImGuiCol_FrameBgActive]    = ImVec4(0.24f, 0.24f, 0.26f, 1.00f);
    colors[ImGuiCol_CheckMark]        = ImVec4(0.30f, 0.65f, 1.00f, 1.00f);
    colors[ImGuiCol_SliderGrab]       = ImVec4(0.30f, 0.65f, 1.00f, 1.00f);
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.38f, 0.73f, 1.00f, 1.00f);
    colors[ImGuiCol_TitleBg]          = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
    colors[ImGuiCol_TitleBgActive]    = ImVec4(0.15f, 0.15f, 0.18f, 1.00f);
  }

  void RenderImGui_DX11(IDXGISwapChain* pSwapChain, ID3D11Device* pDeviceArg)
  {
    if (!init) {
      pDevice = pDeviceArg;
      if (pDevice) {
        pDevice->GetImmediateContext(&pContext);
        DXGI_SWAP_CHAIN_DESC sd;
        pSwapChain->GetDesc(&sd);
        window = sd.OutputWindow;
        CreateRenderTarget(pSwapChain);

        oWndProc = (WNDPROC) SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR) WndProc);

        SetupImGuiStyleAndConfig();

        ImGui_ImplWin32_Init(window);
        ImGui_ImplDX11_Init(pDevice, pContext);

        init = true;
      }
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    DrawMenuUI();

    ImGui::Render();

    pContext->OMSetRenderTargets(1, &mainRenderTargetView, NULL);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  }  // namespace Menu


  void RenderImGui_DX12(IDXGISwapChain* pSwapChain, ID3D12Device* pDevice)
  {
    if (!g_pd3dCommandQueue)
      return;

    if (!initDX12) {
      g_pd3dDevice = pDevice;

      DXGI_SWAP_CHAIN_DESC sd;
      pSwapChain->GetDesc(&sd);
      window                 = sd.OutputWindow;
      oWndProc               = (WNDPROC) SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR) WndProc);

      g_NUM_FRAMES_IN_FLIGHT = sd.BufferCount;
      if (g_NUM_FRAMES_IN_FLIGHT > 3)
        g_NUM_FRAMES_IN_FLIGHT = 3;

      D3D12_DESCRIPTOR_HEAP_DESC desc = {};
      desc.Type                       = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
      desc.NumDescriptors             = g_NUM_FRAMES_IN_FLIGHT;
      desc.Flags                      = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
      desc.NodeMask                   = 1;
      if (pDevice->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&g_pd3dRtvDescHeap)) != S_OK)
        return;

      D3D12_DESCRIPTOR_HEAP_DESC srvdesc = {};
      srvdesc.Type                       = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
      srvdesc.NumDescriptors             = 1;
      srvdesc.Flags                      = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
      if (pDevice->CreateDescriptorHeap(&srvdesc, IID_PPV_ARGS(&g_pd3dSrvDescHeap)) != S_OK)
        return;

      for (UINT i = 0; i < g_NUM_FRAMES_IN_FLIGHT; i++) {
        if (
          pDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_commandAllocators[i])) != S_OK
        )
          return;
      }

      if (
        pDevice->CreateCommandList(
          0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_commandAllocators[0], NULL, IID_PPV_ARGS(&g_pd3dCommandList)
        )
        != S_OK
      )
        return;
      g_pd3dCommandList->Close();

      CreateRenderTargetDX12(pSwapChain, pDevice);

      SetupImGuiStyleAndConfig();

      ImGui_ImplWin32_Init(window);
      ImGui_ImplDX12_InitInfo info      = {};
      info.Device                       = pDevice;
      info.CommandQueue                 = g_pd3dCommandQueue;
      info.NumFramesInFlight            = g_NUM_FRAMES_IN_FLIGHT;
      info.RTVFormat                    = DXGI_FORMAT_R8G8B8A8_UNORM;
      info.DSVFormat                    = DXGI_FORMAT_UNKNOWN;
      info.SrvDescriptorHeap            = g_pd3dSrvDescHeap;
      info.LegacySingleSrvCpuDescriptor = g_pd3dSrvDescHeap->GetCPUDescriptorHandleForHeapStart();
      info.LegacySingleSrvGpuDescriptor = g_pd3dSrvDescHeap->GetGPUDescriptorHandleForHeapStart();
      ImGui_ImplDX12_Init(&info);

      initDX12 = true;
    }

    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    DrawMenuUI();

    ImGui::Render();

    IDXGISwapChain3* pSwapChain3   = nullptr;
    UINT             backBufferIdx = 0;
    if (SUCCEEDED(pSwapChain->QueryInterface(__uuidof(IDXGISwapChain3), (void**) &pSwapChain3))) {
      backBufferIdx = pSwapChain3->GetCurrentBackBufferIndex();
      pSwapChain3->Release();
    }

    ID3D12CommandAllocator* commandAllocator = g_commandAllocators[backBufferIdx];
    commandAllocator->Reset();
    g_pd3dCommandList->Reset(commandAllocator, nullptr);

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type                   = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags                  = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource   = g_mainRenderTargetResource[backBufferIdx];
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_pd3dCommandList->ResourceBarrier(1, &barrier);

    D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = g_pd3dRtvDescHeap->GetCPUDescriptorHandleForHeapStart();
    rtvHandle.ptr += backBufferIdx * pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    g_pd3dCommandList->OMSetRenderTargets(1, &rtvHandle, FALSE, NULL);
    g_pd3dCommandList->SetDescriptorHeaps(1, &g_pd3dSrvDescHeap);

    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), g_pd3dCommandList);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter  = D3D12_RESOURCE_STATE_PRESENT;
    g_pd3dCommandList->ResourceBarrier(1, &barrier);
    g_pd3dCommandList->Close();

    ID3D12CommandList* ppCommandLists[] = {g_pd3dCommandList};
    g_pd3dCommandQueue->ExecuteCommandLists(1, ppCommandLists);
  }

  void __stdcall
  hkExecuteCommandLists(ID3D12CommandQueue* queue, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists)
  {
    if (!g_pd3dCommandQueue && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
      g_pd3dCommandQueue = queue;
    }
    return oExecuteCommandLists(queue, NumCommandLists, ppCommandLists);
  }

  HRESULT __stdcall hkPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags)
  {
    // Feature Ticks
    Features::GodMode::OnTick();
    Features::Economy::LuckyDecomposer::OnTick();
    Features::AntiCheat::OnTick();

    ID3D11Device* pD11 = nullptr;
    ID3D12Device* pD12 = nullptr;
    if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**) &pD11))) {
      RenderImGui_DX11(pSwapChain, pD11);
      pD11->Release();
    }
    else if (SUCCEEDED(pSwapChain->GetDevice(__uuidof(ID3D12Device), (void**) &pD12))) {
      RenderImGui_DX12(pSwapChain, pD12);
      pD12->Release();
    }
    return oPresent(pSwapChain, SyncInterval, Flags);
  }

  void Initialize()
  {
    Config.LoadConfig();

    // Dummy DX11 swap chain creation to get the vtable address of Present
    WNDCLASSEXA wc = {sizeof(WNDCLASSEXA),
                      CS_CLASSDC,
                      DefWindowProcA,
                      0L,
                      0L,
                      GetModuleHandleA(NULL),
                      NULL,
                      NULL,
                      NULL,
                      NULL,
                      "Dummy",
                      NULL};
    RegisterClassExA(&wc);
    HWND dummyWindow =
      CreateWindowA("Dummy", "", WS_OVERLAPPEDWINDOW, 100, 100, 300, 300, NULL, NULL, wc.hInstance, NULL);

    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount                       = 1;
    sd.BufferDesc.Format                 = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage                       = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                      = dummyWindow;
    sd.SampleDesc.Count                  = 1;
    sd.Windowed                          = TRUE;
    sd.SwapEffect                        = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL featureLevels[]    = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};

    IDXGISwapChain*      pDummySwapChain = nullptr;
    ID3D11Device*        pDummyDevice    = nullptr;
    ID3D11DeviceContext* pDummyContext   = nullptr;

    HRESULT hr                           = D3D11CreateDeviceAndSwapChain(
      NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, featureLevels, 3, D3D11_SDK_VERSION, &sd, &pDummySwapChain,
      &pDummyDevice, NULL, &pDummyContext
    );

    if (FAILED(hr)) {
      hr = D3D11CreateDeviceAndSwapChain(
        NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, featureLevels, 3, D3D11_SDK_VERSION, &sd, &pDummySwapChain, &pDummyDevice,
        NULL, &pDummyContext
      );
    }

    if (SUCCEEDED(hr) && pDummySwapChain) {

      void** pVTable         = *reinterpret_cast<void***>(pDummySwapChain);
      void*  pPresent        = pVTable[8];

      MH_STATUS createStatus = MH_CreateHook(pPresent, (void*) hkPresent, (void**) &oPresent);
      if (createStatus != MH_OK) {
        char buf[64];
        snprintf(buf, sizeof(buf), ("MH_CreateHook for Present failed: %d"), (int) createStatus);
        MessageBoxA(NULL, buf, ("Otherworld Legends Error"), MB_OK);
      }

      MH_STATUS enableStatus = MH_EnableHook(pPresent);
      if (enableStatus != MH_OK) {
        char buf[64];
        snprintf(buf, sizeof(buf), ("MH_EnableHook for Present failed: %d"), (int) enableStatus);
        MessageBoxA(NULL, buf, ("Otherworld Legends Error"), MB_OK);
      }

      void*     pResizeBuffers = pVTable[13];
      MH_STATUS createStatusRB = MH_CreateHook(pResizeBuffers, (void*) hkResizeBuffers, (void**) &oResizeBuffers);
      if (createStatusRB == MH_OK) {
        MH_EnableHook(pResizeBuffers);
      }

      pDummySwapChain->Release();
      pDummyDevice->Release();
      pDummyContext->Release();
    }
    else {
      MessageBoxA(NULL, "Failed to create D3D11 Device (Menu might not show)", "Otherworld Legends Error", MB_OK);
    }

    // Dummy DX12 device creation to get the vtable address of ExecuteCommandLists
    ID3D12Device* pDummyD12Device = nullptr;
    if (SUCCEEDED(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**) &pDummyD12Device))) {
      D3D12_COMMAND_QUEUE_DESC queueDesc = {};
      queueDesc.Type                     = D3D12_COMMAND_LIST_TYPE_DIRECT;
      queueDesc.Priority                 = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
      queueDesc.Flags                    = D3D12_COMMAND_QUEUE_FLAG_NONE;
      queueDesc.NodeMask                 = 0;

      ID3D12CommandQueue* pDummyQueue    = nullptr;
      if (
        SUCCEEDED(pDummyD12Device->CreateCommandQueue(&queueDesc, __uuidof(ID3D12CommandQueue), (void**) &pDummyQueue))
      ) {
        void** pQueueVTable         = *reinterpret_cast<void***>(pDummyQueue);
        void*  pExecuteCommandLists = pQueueVTable[10];

        if (
          MH_CreateHook(pExecuteCommandLists, (void*) hkExecuteCommandLists, (void**) &oExecuteCommandLists) == MH_OK
        ) {
          MH_EnableHook(pExecuteCommandLists);
        }

        pDummyQueue->Release();
      }
      pDummyD12Device->Release();
    }

    DestroyWindow(dummyWindow);
    UnregisterClassA("Dummy", wc.hInstance);
  }

  void Uninitialize()
  {
    if (init) {
      SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR) oWndProc);
      ImGui_ImplDX11_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImGui::DestroyContext();
      CleanupRenderTarget();
    }
    if (initDX12) {
      SetWindowLongPtr(window, GWLP_WNDPROC, (LONG_PTR) oWndProc);
      ImGui_ImplDX12_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImGui::DestroyContext();
      CleanupRenderTargetDX12();
      for (UINT i = 0; i < g_NUM_FRAMES_IN_FLIGHT; i++)
        if (g_commandAllocators[i]) {
          g_commandAllocators[i]->Release();
          g_commandAllocators[i] = nullptr;
        }
      if (g_pd3dCommandList) {
        g_pd3dCommandList->Release();
        g_pd3dCommandList = nullptr;
      }
      if (g_pd3dRtvDescHeap) {
        g_pd3dRtvDescHeap->Release();
        g_pd3dRtvDescHeap = nullptr;
      }
      if (g_pd3dSrvDescHeap) {
        g_pd3dSrvDescHeap->Release();
        g_pd3dSrvDescHeap = nullptr;
      }
    }
  }
}  // namespace Menu
