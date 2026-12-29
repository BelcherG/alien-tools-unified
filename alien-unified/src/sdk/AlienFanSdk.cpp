// Compiles the upstream AlienFan SDK by reference, with its own settings (ANSI, upstream warning level).
// All its firmware calls go through FirmwareFilter; see LiveReader.cpp.

#undef UNICODE
#undef _UNICODE
#include <windows.h>
#include <wbemcli.h>

#include <stdexcept>

// The SDK does not check whether these objects were created. Stop with an error instead of a crash.
static HRESULT CreateOrThrow(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, void** object) {
    const HRESULT result = CoCreateInstance(clsid, outer, context, iid, object);
    if (FAILED(result))
        throw std::runtime_error("Windows Management Instrumentation is not available.");
    return result;
}

#pragma warning(push, 0)
#pragma warning(disable : 4996 4701 4702 4703 4706)
#undef CoCreateInstance
#define CoCreateInstance CreateOrThrow
#include "../../../alienfan-tools/alienfan-SDK_v2/alienfan-SDK.cpp"
#pragma warning(pop)
