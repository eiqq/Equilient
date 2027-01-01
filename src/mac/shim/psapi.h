#pragma once
#include <windows.h>
struct PROCESS_MEMORY_COUNTERS { DWORD cb; SIZE_T WorkingSetSize, PeakWorkingSetSize, PagefileUsage, PeakPagefileUsage; };
struct PROCESS_MEMORY_COUNTERS_EX : PROCESS_MEMORY_COUNTERS { SIZE_T PrivateUsage; };
struct MODULEINFO { void* lpBaseOfDll; DWORD SizeOfImage; void* EntryPoint; };
BOOL GetProcessMemoryInfo(HANDLE, PROCESS_MEMORY_COUNTERS* out, DWORD size);
inline BOOL EnumProcessModules(HANDLE, HMODULE*, DWORD, DWORD* bytes) { return *bytes = 0, FALSE; }
inline BOOL GetModuleInformation(HANDLE, HMODULE, MODULEINFO*, DWORD) { return FALSE; }
