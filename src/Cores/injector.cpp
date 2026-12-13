#include <windows.h>
#include <iostream>
#include <tlhelp32.h>
#include <string.h>
#include <string>

namespace
{
  constexpr const char* kTargetProcessName = "Otherworld Legends.exe";
  constexpr const char* kDefaultDllName    = "Otherworld-Legends.dll";

  DWORD GetProcessIdByName(const char* procName)
  {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE)
      return 0;

    PROCESSENTRY32 pe;
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;

    if (Process32First(hSnap, &pe)) {
      do {
        if (_stricmp(pe.szExeFile, procName) == 0) {
          pid = pe.th32ProcessID;
          break;
        }
      } while (Process32Next(hSnap, &pe));
    }

    CloseHandle(hSnap);
    return pid;
  }

  bool IsModuleLoaded(DWORD pid, const char* moduleName)
  {
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (hSnap == INVALID_HANDLE_VALUE)
      return false;

    MODULEENTRY32 me;
    me.dwSize  = sizeof(me);
    bool found = false;

    if (Module32First(hSnap, &me)) {
      do {
        if (_stricmp(me.szModule, moduleName) == 0) {
          found = true;
          break;
        }
      } while (Module32Next(hSnap, &me));
    }

    CloseHandle(hSnap);
    return found;
  }

  struct WindowSearchState
  {
    DWORD pid   = 0;
    bool  found = false;
  };

  BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam)
  {
    auto* state  = reinterpret_cast<WindowSearchState*>(lParam);
    DWORD wndPid = 0;
    GetWindowThreadProcessId(hwnd, &wndPid);
    if (wndPid == state->pid && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
      state->found = true;
      return FALSE;
    }
    return TRUE;
  }

  bool HasMainWindow(DWORD pid)
  {
    WindowSearchState state{pid, false};
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&state));
    return state.found;
  }

  bool IsProcessAlive(HANDLE hProc)
  {
    DWORD exitCode = 0;
    return GetExitCodeProcess(hProc, &exitCode) && exitCode == STILL_ACTIVE;
  }

  std::string GetDefaultDllPath()
  {
    char  exePath[MAX_PATH] = {};
    DWORD len               = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
      return kDefaultDllName;

    std::string dir(exePath, len);
    size_t      slash = dir.find_last_of("\\/");
    if (slash != std::string::npos)
      return dir.substr(0, slash + 1) + kDefaultDllName;

    return kDefaultDllName;
  }

  const char* GetBaseName(const char* path)
  {
    const char* slash1 = strrchr(path, '\\');
    const char* slash2 = strrchr(path, '/');
    const char* last   = (slash1 > slash2) ? slash1 : slash2;
    return last ? (last + 1) : path;
  }
}  // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
  (void) hInstance;
  (void) hPrevInstance;
  (void) lpCmdLine;
  (void) nCmdShow;

  int     argc  = 0;
  LPWSTR* argvW = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (!argvW)
    return 1;

  std::string procName = kTargetProcessName;
  std::string dllPath;

  auto wideToUtf8 = [](LPCWSTR src) -> std::string {
    char buf[MAX_PATH] = {};
    WideCharToMultiByte(CP_UTF8, 0, src, -1, buf, MAX_PATH, nullptr, nullptr);
    return buf;
  };

  if (argc >= 3) {
    procName = wideToUtf8(argvW[1]);
    dllPath  = wideToUtf8(argvW[2]);
  }
  else if (argc == 2) {
    dllPath = wideToUtf8(argvW[1]);
  }
  else {
    dllPath = GetDefaultDllPath();
  }
  LocalFree(argvW);

  char fullDllPath[MAX_PATH] = {};
  if (!GetFullPathNameA(dllPath.c_str(), MAX_PATH, fullDllPath, nullptr)) {
    std::cerr << "Failed to resolve absolute path for DLL.\n";
    return 1;
  }

  DWORD fileAttr = GetFileAttributesA(fullDllPath);
  if (fileAttr == INVALID_FILE_ATTRIBUTES || (fileAttr & FILE_ATTRIBUTE_DIRECTORY)) {
    std::cerr << "DLL file not found or is a directory: " << fullDllPath << "\n";
    return 1;
  }

  // Wait for the process if it is not open yet; proceed immediately if already running.
  DWORD pid              = GetProcessIdByName(procName.c_str());
  bool  waitedForProcess = (pid == 0);
  if (waitedForProcess) {
    std::cout << "Waiting for " << procName << " to start...\n";
    while (pid == 0) {
      Sleep(500);
      pid = GetProcessIdByName(procName.c_str());
    }
  }

  std::cout << "Found process " << procName << " with PID " << pid << "\n";

  HANDLE hProc = OpenProcess(
    PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
    FALSE, pid
  );
  if (!hProc) {
    std::cerr << "OpenProcess failed! Error: " << GetLastError() << "\n";
    return 1;
  }

  // Ensure IL2CPP/Unity modules are loaded before injecting (handles early startup vs already running).
  bool waitedForLoad = false;
  while (!IsModuleLoaded(pid, "GameAssembly.dll") || !IsModuleLoaded(pid, "UnityPlayer.dll")) {
    if (!waitedForLoad) {
      std::cout << "Waiting for GameAssembly.dll and UnityPlayer.dll to load...\n";
      waitedForLoad = true;
    }
    if (!IsProcessAlive(hProc)) {
      std::cerr << "Target process exited before loading completed.\n";
      CloseHandle(hProc);
      return 1;
    }
    Sleep(250);
  }

  if (waitedForProcess || waitedForLoad) {
    // Wait briefly for the main window and HybridCLR initialization so hooks find game classes.
    for (int i = 0; i < 60 && !HasMainWindow(pid); ++i) {
      if (!IsProcessAlive(hProc)) {
        std::cerr << "Target process exited while waiting for main window.\n";
        CloseHandle(hProc);
        return 1;
      }
      Sleep(250);
    }
    Sleep(1500);
  }

  const char* dllBaseName = GetBaseName(fullDllPath);
  if (IsModuleLoaded(pid, dllBaseName)) {
    std::cout << dllBaseName << " is already loaded in " << procName << ".\n";
    CloseHandle(hProc);
    return 0;
  }

  size_t pathSize = strlen(fullDllPath) + 1;
  void*  loc      = VirtualAllocEx(hProc, nullptr, pathSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!loc) {
    std::cerr << "VirtualAllocEx failed! Error: " << GetLastError() << "\n";
    CloseHandle(hProc);
    return 1;
  }

  if (!WriteProcessMemory(hProc, loc, fullDllPath, pathSize, nullptr)) {
    std::cerr << "WriteProcessMemory failed! Error: " << GetLastError() << "\n";
    VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
    CloseHandle(hProc);
    return 1;
  }

  auto loadLibAddr =
    reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "LoadLibraryA"));
  if (!loadLibAddr) {
    std::cerr << "Failed to resolve LoadLibraryA.\n";
    VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
    CloseHandle(hProc);
    return 1;
  }

  HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, loadLibAddr, loc, 0, nullptr);
  if (!hThread) {
    std::cerr << "CreateRemoteThread failed! Error: " << GetLastError() << "\n";
    VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
    CloseHandle(hProc);
    return 1;
  }

  WaitForSingleObject(hThread, INFINITE);

  DWORD remoteModule = 0;
  GetExitCodeThread(hThread, &remoteModule);

  VirtualFreeEx(hProc, loc, 0, MEM_RELEASE);
  CloseHandle(hThread);
  CloseHandle(hProc);

  if (remoteModule == 0) {
    std::cerr << "LoadLibraryA failed inside target process.\n";
    return 1;
  }

  std::cout << "Successfully injected " << fullDllPath << "\n";
  return 0;
}
