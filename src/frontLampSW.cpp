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

    int offKey = ATS_KEY_J;
    int lowBeamKey = ATS_KEY_K;
    int highBeamKey = ATS_KEY_L;

    // ATS panel subject indexes. Preserve the original plugin defaults.
    int lowBeamPanel = 221;
    int highBeamPanel = 220;
    int lampModePanel = 222;

    // ATS sound indexes from the vehicle's Sound.cfg [ Ats ] section.
    // -1 disables the corresponding sound.
    int keyDownSound = -1;
    int keyUpSound = -1;
};

PluginConfig g_config;
LampMode g_lampMode = LampMode::Off;

// Key callbacks queue events; Elapse consumes one event per sound channel
// per frame so repeated events are not collapsed into a single PLAY command.
volatile LONG g_pendingKeyDownSounds = 0;
volatile LONG g_pendingKeyUpSounds = 0;
bool g_keyPressed[16] = {};

void QueueSoundEvent(volatile LONG* pending)
{
    LONG current = InterlockedCompareExchange(pending, 0, 0);
    while (current < 0x7fffffff) {
        const LONG previous = InterlockedCompareExchange(pending, current + 1, current);
        if (previous == current) {
            return;
        }
        current = previous;
    }
}

bool ConsumeSoundEvent(volatile LONG* pending)
{
    LONG current = InterlockedCompareExchange(pending, 0, 0);
    while (current > 0) {
        const LONG previous = InterlockedCompareExchange(pending, current - 1, current);
        if (previous == current) {
            return true;
        }
        current = previous;
    }
    return false;
}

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

    WritePrivateProfileStringW(L"Keys", L"Off", L"J", g_iniPath);
    WritePrivateProfileStringW(L"Keys", L"LowBeam", L"K", g_iniPath);
    WritePrivateProfileStringW(L"Keys", L"HighBeam", L"L", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"LowBeam", L"221", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"HighBeam", L"220", g_iniPath);
    WritePrivateProfileStringW(L"Panel", L"Mode", L"222", g_iniPath);
    WritePrivateProfileStringW(L"Sound", L"KeyDown", L"-1", g_iniPath);
    WritePrivateProfileStringW(L"Sound", L"KeyUp", L"-1", g_iniPath);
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

int ReadSoundIndex(const wchar_t* iniName, int defaultValue)
{
    const int value = GetPrivateProfileIntW(
        L"Sound", iniName, defaultValue, g_iniPath);
    return (value >= -1 && value <= 255) ? value : defaultValue;
}

void LoadConfiguration()
{
    g_config = PluginConfig{};

    BuildIniPath();
    CreateDefaultIniIfMissing();
    if (g_iniPath[0] == L'\0') {
        return;
    }

    const int offKey = ReadAtsKey(L"Off", L"J", ATS_KEY_J);
    const int lowKey = ReadAtsKey(L"LowBeam", L"K", ATS_KEY_K);
    const int highKey = ReadAtsKey(L"HighBeam", L"L", ATS_KEY_L);

    g_config.offKey = offKey;
    g_config.lowBeamKey = lowKey;
    g_config.highBeamKey = highKey;


    const int lowPanel = ReadPanelIndex(L"LowBeam", 221);
    const int highPanel = ReadPanelIndex(L"HighBeam", 220);
    const int modePanel = ReadPanelIndex(L"Mode", 222);

    g_config.lowBeamPanel = lowPanel;
    g_config.highBeamPanel = highPanel;
    g_config.lampModePanel = modePanel;

    g_config.keyDownSound = ReadSoundIndex(L"KeyDown", -1);
    g_config.keyUpSound = ReadSoundIndex(L"KeyUp", -1);

}

void ResetLampMode()
{
    g_lampMode = LampMode::Off;
    ZeroMemory(g_keyPressed, sizeof(g_keyPressed));
    InterlockedExchange(&g_pendingKeyDownSounds, 0);
    InterlockedExchange(&g_pendingKeyUpSounds, 0);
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

ATS_HANDLES WINAPI Elapse(ATS_VEHICLESTATE, int* panel, int* sound)
{
    if (sound != nullptr) {
        // If both settings intentionally use the same ATS sound slot, serialize
        // their requests because one slot can carry only one command per frame.
        if (g_config.keyDownSound >= 0 &&
            g_config.keyDownSound == g_config.keyUpSound) {
            const int soundIndex = g_config.keyDownSound;
            sound[soundIndex] = ATS_SOUND_CONTINUE;
            if (ConsumeSoundEvent(&g_pendingKeyDownSounds) ||
                ConsumeSoundEvent(&g_pendingKeyUpSounds)) {
                sound[soundIndex] = ATS_SOUND_PLAY;
            }
        } else {
            if (g_config.keyDownSound >= 0) {
                sound[g_config.keyDownSound] = ATS_SOUND_CONTINUE;
                if (ConsumeSoundEvent(&g_pendingKeyDownSounds)) {
                    sound[g_config.keyDownSound] = ATS_SOUND_PLAY;
                }
            }

            if (g_config.keyUpSound >= 0) {
                sound[g_config.keyUpSound] = ATS_SOUND_CONTINUE;
                if (ConsumeSoundEvent(&g_pendingKeyUpSounds)) {
                    sound[g_config.keyUpSound] = ATS_SOUND_PLAY;
                }
            }
        }
    }

    if (panel != nullptr) {
        panel[g_config.lowBeamPanel] = 0;
        panel[g_config.highBeamPanel] = 0;
        panel[g_config.lampModePanel] = 0;

        if (g_lampMode == LampMode::LowBeam) {

            panel[g_config.lowBeamPanel] = 1;
            panel[g_config.lampModePanel] = 1;

        } else if (g_lampMode == LampMode::HighBeam) {

            panel[g_config.highBeamPanel] = 1;
            panel[g_config.lampModePanel] = 2;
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
    // KeyDown receives ATS_KEY_* channel numbers, not physical keyboard keys.
    if (atsKeyCode < 0 || atsKeyCode >= 16) {
        return;
    }

    const bool isLampKey =
        atsKeyCode == g_config.offKey ||
        atsKeyCode == g_config.lowBeamKey ||
        atsKeyCode == g_config.highBeamKey;

    if (!isLampKey) {
        return;
    }

    // Play only on the up-to-down edge; repeated KeyDown callbacks while held
    // must not repeatedly retrigger the button sound.
    if (!g_keyPressed[atsKeyCode]) {
        g_keyPressed[atsKeyCode] = true;
        if (g_config.keyDownSound >= 0) {
            QueueSoundEvent(&g_pendingKeyDownSounds);
        }
    }

    if (atsKeyCode == g_config.offKey) {
        g_lampMode = LampMode::Off;
    } else if (atsKeyCode == g_config.lowBeamKey) {
        g_lampMode = LampMode::LowBeam;
    } else if (atsKeyCode == g_config.highBeamKey) {
        g_lampMode = LampMode::HighBeam;
    }
}

void WINAPI KeyUp(int atsKeyCode)
{
    if (atsKeyCode < 0 || atsKeyCode >= 16) {
        return;
    }

    const bool isLampKey =
        atsKeyCode == g_config.offKey ||
        atsKeyCode == g_config.lowBeamKey ||
        atsKeyCode == g_config.highBeamKey;

    if (!isLampKey || !g_keyPressed[atsKeyCode]) {
        return;
    }

    g_keyPressed[atsKeyCode] = false;
    if (g_config.keyUpSound >= 0) {
        QueueSoundEvent(&g_pendingKeyUpSounds);
    }
}

void WINAPI HornBlow(int) {}
void WINAPI DoorOpen(void) {}
void WINAPI DoorClose(void) {}
void WINAPI SetSignal(int) {}
void WINAPI SetBeaconData(ATS_BEACONDATA) {}
