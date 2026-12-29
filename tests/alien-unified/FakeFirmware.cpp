#include "FakeFirmware.h"

FakeFirmware g_firmware;

namespace {

template <class Interface>
class Unknown : public Interface {
public:
    Unknown() { ++g_firmware.liveObjects; }
    virtual ~Unknown() { --g_firmware.liveObjects; }
    STDMETHODIMP QueryInterface(REFIID iid, void** object) override {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(Interface)) {
            *object = this;
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG left = --references_;
        if (!left)
            delete this;
        return left;
    }

private:
    ULONG references_ = 1;
};

constexpr const wchar_t* kMethods[] = { L"Thermal_Information", L"Thermal_Control", L"GameShiftStatus", L"GetFanSensors",
    L"TccControl", L"MemoryOCControl" };

class Object final : public Unknown<IWbemClassObject> {
public:
    int argument = 0, result = -1;

    STDMETHODIMP Get(LPCWSTR name, long, VARIANT* value, CIMTYPE*, long*) override {
        VariantInit(value);
        if (!wcscmp(name, L"__Path")) {
            value->vt = VT_BSTR;
            value->bstrVal = SysAllocString(L"\\\\PC\\ROOT\\WMI:AWCCWmiMethodFunction.InstanceName=\"FAKE\"");
            return S_OK;
        }
        value->vt = VT_I4;
        value->lVal = !wcscmp(name, L"arg2") ? argument : result;
        return S_OK;
    }
    STDMETHODIMP Put(LPCWSTR, long, VARIANT* value, CIMTYPE) override {
        argument = value->lVal;
        return S_OK;
    }
    STDMETHODIMP GetMethod(LPCWSTR name, long, IWbemClassObject** in, IWbemClassObject**) override {
        if (!g_firmware.methodExists)
            return WBEM_E_NOT_FOUND;
        for (const auto* method : kMethods)
            if (!wcscmp(method, name)) {
                if (in)
                    *in = new Object;
                return S_OK;
            }
        return WBEM_E_NOT_FOUND;
    }
    STDMETHODIMP GetQualifierSet(IWbemQualifierSet**) override { return E_NOTIMPL; }
    STDMETHODIMP Delete(LPCWSTR) override { return E_NOTIMPL; }
    STDMETHODIMP GetNames(LPCWSTR, long, VARIANT*, SAFEARRAY**) override { return E_NOTIMPL; }
    STDMETHODIMP BeginEnumeration(long) override { return E_NOTIMPL; }
    STDMETHODIMP Next(long, BSTR*, VARIANT*, CIMTYPE*, long*) override { return E_NOTIMPL; }
    STDMETHODIMP EndEnumeration() override { return E_NOTIMPL; }
    STDMETHODIMP GetPropertyQualifierSet(LPCWSTR, IWbemQualifierSet**) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(IWbemClassObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetObjectText(long, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP SpawnDerivedClass(long, IWbemClassObject**) override { return E_NOTIMPL; }
    STDMETHODIMP SpawnInstance(long, IWbemClassObject**) override { return E_NOTIMPL; }
    STDMETHODIMP CompareTo(long, IWbemClassObject*) override { return E_NOTIMPL; }
    STDMETHODIMP GetPropertyOrigin(LPCWSTR, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP InheritsFrom(LPCWSTR) override { return E_NOTIMPL; }
    STDMETHODIMP PutMethod(LPCWSTR, long, IWbemClassObject*, IWbemClassObject*) override { return E_NOTIMPL; }
    STDMETHODIMP DeleteMethod(LPCWSTR) override { return E_NOTIMPL; }
    STDMETHODIMP BeginMethodEnumeration(long) override { return E_NOTIMPL; }
    STDMETHODIMP NextMethod(long, BSTR*, IWbemClassObject**, IWbemClassObject**) override { return E_NOTIMPL; }
    STDMETHODIMP EndMethodEnumeration() override { return E_NOTIMPL; }
    STDMETHODIMP GetMethodQualifierSet(LPCWSTR, IWbemQualifierSet**) override { return E_NOTIMPL; }
    STDMETHODIMP GetMethodOrigin(LPCWSTR, BSTR*) override { return E_NOTIMPL; }
};

class Enumerator final : public Unknown<IEnumWbemClassObject> {
public:
    STDMETHODIMP Next(long, ULONG, IWbemClassObject** object, ULONG* count) override {
        *count = 0;
        if (FAILED(g_firmware.enumResult))
            return g_firmware.enumResult;
        if (!g_firmware.hasInstance)
            return WBEM_S_FALSE;
        *object = new Object;
        *count = 1;
        return S_OK;
    }
    STDMETHODIMP Reset() override { return E_NOTIMPL; }
    STDMETHODIMP NextAsync(ULONG, IWbemObjectSink*) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(IEnumWbemClassObject**) override { return E_NOTIMPL; }
    STDMETHODIMP Skip(long, ULONG) override { return E_NOTIMPL; }
};

int Respond(const std::wstring& method, DWORD args) {
    // As listed by a real m16 R1 AMD: four fans, each sensor twice, five modes.
    static const int resources[] = { 0x32, 0x33, 0x35, 0x37, 0x101, 0x106, 0x101, 0x106, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4 };
    const BYTE operation = LOBYTE(args), first = HIBYTE(LOWORD(args));
    if (method == L"GetFanSensors")
        return first == 0x32 || first == 0x35 ? 1 : 6;
    if (method == L"GameShiftStatus")
        return operation == 1 ? g_firmware.gameShift ^= 1 : g_firmware.gameShift;
    if (method == L"Thermal_Control" && operation == 1 && !g_firmware.ignoreModes) {
        g_firmware.mode = first;
        if (g_firmware.gameShift >= 0)
            g_firmware.gameShift = first == 0xa4; // Seen on the m16 R1 AMD.
    }
    if (method != L"Thermal_Information")
        return 0;
    if (const auto it = g_firmware.overrides.find(args); it != g_firmware.overrides.end())
        return it->second;
    if (operation == 0x03)
        return first < std::size(resources) ? resources[first] : g_firmware.endlessResources ? 0xa4 : -1;
    if (g_firmware.failReadings)
        return -1;
    switch (operation) {
    case 0x04: return first == 1 ? 61 : 52;
    case 0x05: return first == 0x32 ? 2300 : first == 0x33 ? 2100 : 0;
    case 0x09: return first == 0x32 ? 5300 : first == 0x33 ? 5100 : 0;
    case 0x0b: return g_firmware.failModeReadsAfter < 0 || g_firmware.failModeReadsAfter-- > 0 ? g_firmware.mode : (g_firmware.failModeReadsAfter = 0, -1);
    default: return 0;
    }
}

class Services final : public Unknown<IWbemServices> {
public:
    STDMETHODIMP GetObject(const BSTR, long, IWbemContext*, IWbemClassObject** object, IWbemCallResult**) override {
        if (FAILED(g_firmware.classResult))
            return g_firmware.classResult;
        if (!g_firmware.classExists)
            return WBEM_E_NOT_FOUND;
        *object = new Object;
        return S_OK;
    }
    STDMETHODIMP CreateInstanceEnum(const BSTR, long, IWbemContext*, IEnumWbemClassObject** enumerator) override {
        *enumerator = new Enumerator;
        return S_OK;
    }
    STDMETHODIMP ExecMethod(const BSTR, const BSTR method, long, IWbemContext*, IWbemClassObject* in, IWbemClassObject** out, IWbemCallResult**) override {
        VARIANT args{};
        in->Get(L"arg2", 0, &args, nullptr, nullptr);
        g_firmware.calls.push_back({ method, args.ulVal });
        if (FAILED(g_firmware.callResult))
            return g_firmware.callResult;
        auto* object = new Object;
        object->result = Respond(method, args.ulVal);
        *out = object;
        return S_OK;
    }
    // Any of these would be a surprise, so they are recorded too.
    HRESULT Unexpected(const wchar_t* name) { g_firmware.calls.push_back({ name, 0xffffffff }); return E_NOTIMPL; }
    STDMETHODIMP OpenNamespace(const BSTR, long, IWbemContext*, IWbemServices**, IWbemCallResult**) override { return Unexpected(L"OpenNamespace"); }
    STDMETHODIMP CancelAsyncCall(IWbemObjectSink*) override { return Unexpected(L"CancelAsyncCall"); }
    STDMETHODIMP QueryObjectSink(long, IWbemObjectSink**) override { return Unexpected(L"QueryObjectSink"); }
    STDMETHODIMP GetObjectAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"GetObjectAsync"); }
    STDMETHODIMP PutClass(IWbemClassObject*, long, IWbemContext*, IWbemCallResult**) override { return Unexpected(L"PutClass"); }
    STDMETHODIMP PutClassAsync(IWbemClassObject*, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"PutClassAsync"); }
    STDMETHODIMP DeleteClass(const BSTR, long, IWbemContext*, IWbemCallResult**) override { return Unexpected(L"DeleteClass"); }
    STDMETHODIMP DeleteClassAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"DeleteClassAsync"); }
    STDMETHODIMP CreateClassEnum(const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Unexpected(L"CreateClassEnum"); }
    STDMETHODIMP CreateClassEnumAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"CreateClassEnumAsync"); }
    STDMETHODIMP PutInstance(IWbemClassObject*, long, IWbemContext*, IWbemCallResult**) override { return Unexpected(L"PutInstance"); }
    STDMETHODIMP PutInstanceAsync(IWbemClassObject*, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"PutInstanceAsync"); }
    STDMETHODIMP DeleteInstance(const BSTR, long, IWbemContext*, IWbemCallResult**) override { return Unexpected(L"DeleteInstance"); }
    STDMETHODIMP DeleteInstanceAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"DeleteInstanceAsync"); }
    STDMETHODIMP CreateInstanceEnumAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"CreateInstanceEnumAsync"); }
    STDMETHODIMP ExecQuery(const BSTR, const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Unexpected(L"ExecQuery"); }
    STDMETHODIMP ExecQueryAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"ExecQueryAsync"); }
    STDMETHODIMP ExecNotificationQuery(const BSTR, const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Unexpected(L"ExecNotificationQuery"); }
    STDMETHODIMP ExecNotificationQueryAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Unexpected(L"ExecNotificationQueryAsync"); }
    STDMETHODIMP ExecMethodAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemClassObject*, IWbemObjectSink*) override { return Unexpected(L"ExecMethodAsync"); }
};

class Locator final : public Unknown<IWbemLocator> {
public:
    STDMETHODIMP ConnectServer(const BSTR path, const BSTR, const BSTR, const BSTR, long, const BSTR, IWbemContext*, IWbemServices** services) override {
        *services = nullptr;
        if (!g_firmware.connects || wcscmp(path, L"ROOT\\WMI"))
            return WBEM_E_INVALID_NAMESPACE;
        *services = new Services;
        return S_OK;
    }
};

} // namespace

HRESULT CreateFakeLocator(REFIID iid, void** object) {
    auto* locator = new Locator;
    const HRESULT result = locator->QueryInterface(iid, object);
    locator->Release();
    return result;
}

IWbemServices* CreateFakeServices() { return new Services; }

IWbemClassObject* CreateFakeArguments(DWORD args) {
    auto* object = new Object;
    object->argument = static_cast<int>(args);
    return object;
}
