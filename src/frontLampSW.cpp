#include <windows.h>

// The official BVE header declares the ATS callbacks. Give those declarations
// C linkage so the loader sees the exact ATS callback names on both targets.
extern "C" {
#include "atsplugin.h"
}

#include <cwchar>

namespace {

HMODULE g_module = nullptr;
wchar_t g_iniPath[MAX_PATH] = {};

enum class LampMode : int {
    Off = 0,
    LowBeam = 1,
    HighBeam = 2
};

struct PluginConfig {
    // ATS key channel numbers defined by the official atsplugin.h:
    // J=13, K=14, L=15.
    int offKey = ATS_KEY_L;
    int lowBeamKey = ATS_KEY_K;
    int highBeamKey = ATS_KEY_J;

    // ATS panel subject indexes. Preserve the original plugin defaults.
    int lowBeamPanel = 221;
    int highBeamPanel = 220;

    // 新增：灯光模式数值输出接口
    int lampModePanel = 222;
};

PluginConfig g_config;
LampMode g_lampMode = LampMode::Off;

// This plugin does not control traction/braking. It passes the handle state
// received from BVE back unchanged.
ATS_HANDLES g_handles = { 0, 0, 0, ATS_CONSTANTSPEED_CONTINUE };

void BuildIniPath()
{
    if (g_module == nullptr) {
        return;
    }

    wchar_t modulePath[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(g_module, modulePath, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return;
    }

    wchar_t* slash = std::wcsrchr(modulePath, L'\\');
    if (slash == nullptr) {
        return;
    }

    *(slash + 1) = L'\0';
    if (wcscat_s(modulePath, MAX_PATH, L"frontLampSW.ini") == 0) {
        wcscpy_s(g_iniPath, MAX_PATH, modulePath);
    }
}

void CreateDefaultIniIfMissing()
{
    if (g_iniPath[0] == L'\0' ||
        GetFileAttributesW(g_iniPath) != INVALID_FILE_ATTRIBUTES) {
        return;
    }

    WritePrivateProfileStringW(L"Keys", L"Off", L"L", g_iniPath);
    WritePrivateProfileStringW(L"Keys", L"LowBeam", L"K", g_iniPath);
    WritePrivateProfileStringW(L"Keys", L"HighBeam", L"J", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"LowBeam", L"221", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"HighBeam", L"220", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"Mode", L"222", g_iniPath);
}

int ParseAtsKeyName(const wchar_t* name, int fallback)
{
    // Names and numeric values are taken from the official ATS header.
    static const wchar_t* const names[16] = {
        L"S", L"A1", L"A2", L"B1", L"B2", L"C1", L"C2", L"D",
        L"E", L"F", L"G", L"H", L"I", L"J", L"K", L"L"
    };

    if (name == nullptr || name[0] == L'\0') {
        return fallback;
    }

    for (int i = 0; i < 16; ++i) {
        if (_wcsicmp(name, names[i]) == 0) {
            return i;
        }
    }
    return fallback;
}

int ReadAtsKey(const wchar_t* iniName, const wchar_t* defaultName, int fallback)
{
    wchar_t value[32] = {};
    GetPrivateProfileStringW(
        L"Keys", iniName, defaultName, value,
        static_cast<DWORD>(sizeof(value) / sizeof(value[0])), g_iniPath);
    return ParseAtsKeyName(value, fallback);
}

int ReadPanelIndex(const wchar_t* iniName, int defaultValue)
{
    const int value = GetPrivateProfileIntW(
        L"Panel", iniName, defaultValue, g_iniPath);
    return (value >= 0 && value <= 255) ? value : defaultValue;
}

void LoadConfiguration()
{
    g_config = PluginConfig{};

    BuildIniPath();
    CreateDefaultIniIfMissing();
    if (g_iniPath[0] == L'\0') {
        return;
    }

    const int offKey = ReadAtsKey(L"Off", L"L", ATS_KEY_L);
    const int lowKey = ReadAtsKey(L"LowBeam", L"K", ATS_KEY_K);
    const int highKey = ReadAtsKey(L"HighBeam", L"J", ATS_KEY_J);

    // Each command must have a unique ATS key channel. If the INI has
    // conflicting assignments, use all three documented defaults.
    if (offKey != lowKey && offKey != highKey && lowKey != highKey) {
        g_config.offKey = offKey;
        g_config.lowBeamKey = lowKey;
        g_config.highBeamKey = highKey;
    }

    const int lowPanel = ReadPanelIndex(L"LowBeam", 221);
    const int highPanel = ReadPanelIndex(L"HighBeam", 220);
    const int modePanel = ReadPanelIndex(L"Mode", 222);

    // 三个 PANEL 接口必须互不重复，避免输出互相覆盖。
    if (lowPanel != highPanel &&
        lowPanel != modePanel &&
        highPanel != modePanel) {
    
        g_config.lowBeamPanel = lowPanel;
        g_config.highBeamPanel = highPanel;
        g_config.lampModePanel = modePanel;
    }
}

void ResetLampMode()
{
    g_lampMode = LampMode::Off;
}

} // namespace

// On x86, MSVC decorates WINAPI exports as _Name@N. These aliases expose
// the undecorated callback names expected by BVE's ATS plug-in loader.
// On x64, WINAPI uses the unified Windows x64 calling convention and the
// C-linkage callback declarations export the plain names directly.
#if defined(_M_IX86)
#pragma comment(linker, "/EXPORT:Load=_Load@0")
#pragma comment(linker, "/EXPORT:Dispose=_Dispose@0")
#pragma comment(linker, "/EXPORT:GetPluginVersion=_GetPluginVersion@0")
#pragma comment(linker, "/EXPORT:SetVehicleSpec=_SetVehicleSpec@20")
#pragma comment(linker, "/EXPORT:Initialize=_Initialize@4")
#pragma comment(linker, "/EXPORT:Elapse=_Elapse@48")
#pragma comment(linker, "/EXPORT:SetPower=_SetPower@4")
#pragma comment(linker, "/EXPORT:SetBrake=_SetBrake@4")
#pragma comment(linker, "/EXPORT:SetReverser=_SetReverser@4")
#pragma comment(linker, "/EXPORT:KeyDown=_KeyDown@4")
#pragma comment(linker, "/EXPORT:KeyUp=_KeyUp@4")
#pragma comment(linker, "/EXPORT:HornBlow=_HornBlow@4")
#pragma comment(linker, "/EXPORT:DoorOpen=_DoorOpen@0")
#pragma comment(linker, "/EXPORT:DoorClose=_DoorClose@0")
#pragma comment(linker, "/EXPORT:SetSignal=_SetSignal@4")
#pragma comment(linker, "/EXPORT:SetBeaconData=_SetBeaconData@16")
#endif

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    } else if (reason == DLL_PROCESS_DETACH) {
        g_module = nullptr;
    }
    return TRUE;
}

void WINAPI Load(void)
{
    LoadConfiguration();
    ResetLampMode();
    g_handles = { 0, 0, 0, ATS_CONSTANTSPEED_CONTINUE };
}

void WINAPI Dispose(void)
{
    ResetLampMode();
}

int WINAPI GetPluginVersion(void)
{
    return ATS_VERSION;
}

void WINAPI SetVehicleSpec(ATS_VEHICLESPEC)
{
}

void WINAPI Initialize(int)
{
    ResetLampMode();
}

ATS_HANDLES WINAPI Elapse(ATS_VEHICLESTATE, int* panel, int*)
{
    if (panel != nullptr) {

        // 每帧先清零
        panel[g_config.lowBeamPanel] = 0;
        panel[g_config.highBeamPanel] = 0;
        panel[g_config.lampModePanel] = 0;

        if (g_lampMode == LampMode::LowBeam) {

            panel[g_config.lowBeamPanel] = 1;
            panel[g_config.lampModePanel] = 2;

        } else if (g_lampMode == LampMode::HighBeam) {

            panel[g_config.highBeamPanel] = 1;
            panel[g_config.lampModePanel] = 3;
        }
    }

    return g_handles;
}

void WINAPI SetPower(int notch)
{
    g_handles.Power = notch;
}

void WINAPI SetBrake(int notch)
{
    g_handles.Brake = notch;
}

void WINAPI SetReverser(int position)
{
    g_handles.Reverser = position;
}

void WINAPI KeyDown(int atsKeyCode)
{
    // KeyDown receives ATS_KEY_* channel numbers, not physical keyboard
    // virtual-key codes. L=15, K=14, J=13 according to atsplugin.h.
    if (atsKeyCode == g_config.offKey) {
        g_lampMode = LampMode::Off;
    } else if (atsKeyCode == g_config.lowBeamKey) {
        g_lampMode = LampMode::LowBeam;
    } else if (atsKeyCode == g_config.highBeamKey) {
        g_lampMode = LampMode::HighBeam;
    }
}

void WINAPI KeyUp(int) {}
void WINAPI HornBlow(int) {}
void WINAPI DoorOpen(void) {}
void WINAPI DoorClose(void) {}
void WINAPI SetSignal(int) {}
void WINAPI SetBeaconData(ATS_BEACONDATA) {}
