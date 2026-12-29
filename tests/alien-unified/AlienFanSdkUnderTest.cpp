// The application's SDK wrapper, with the WMI locator replaced. The refresher stays real: it is a local
// Windows object, and this checks that it copes with the read-only filter.
#undef UNICODE
#undef _UNICODE
#include "FakeFirmware.h"

static HRESULT TestCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, void** object) {
    if (clsid == CLSID_WbemLocator)
        return CreateFakeLocator(iid, object);
    return CoCreateInstance(clsid, outer, context, iid, object);
}
#define CoCreateInstance TestCreateInstance
#include "../../alien-unified/src/sdk/AlienFanSdk.cpp"
