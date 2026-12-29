#include "FirmwareFilter.h"

#include <algorithm>
#include <format>

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kFirmwareClass[] = L"AWCCWmiMethodFunction";
constexpr DWORD kMaxResources = 64; // The SDK lists resources until an error, with no limit of its own.

struct Operation {
    std::wstring_view method;
    BYTE code;
};

// Sources: alienfan-controls.h (SDK) and the Linux kernel's alienware-wmi documentation, which agree.
constexpr Operation kReadOperations[] = {
    { L"Thermal_Information", 0x02 }, // System description
    { L"Thermal_Information", 0x03 }, // List fan, sensor and thermal mode IDs
    { L"Thermal_Information", 0x04 }, // Temperature
    { L"Thermal_Information", 0x05 }, // Fan RPM
#if ALIENUNIFIED_LIVE_FANMAX
    { L"Thermal_Information", 0x09 }, // Maximum fan RPM
#endif
    { L"Thermal_Information", 0x0b }, // Current thermal mode
    { L"GetFanSensors", 0x02 },       // Temperature sensor paired with a fan
};

} // namespace

bool IsReadOnlyFirmwareCall(std::wstring_view method, DWORD args) {
    const BYTE operation = LOBYTE(LOWORD(args)), first = HIBYTE(LOWORD(args));
    if (HIWORD(args)) // No read here uses the other parameters.
        return false;
    if (operation == 0x03 && first >= kMaxResources)
        return false;
    return std::any_of(std::begin(kReadOperations), std::end(kReadOperations),
        [&](const Operation& allowed) { return allowed.code == operation && allowed.method == method; });
}

STDMETHODIMP FirmwareFilter::QueryInterface(REFIID iid, void** object) {
    if (!object)
        return E_POINTER;
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IWbemServices)) {
        *object = static_cast<IWbemServices*>(this);
        AddRef();
        return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
}

STDMETHODIMP_(ULONG) FirmwareFilter::Release() {
    const ULONG left = --references_;
    if (!left)
        delete this;
    return left;
}

HRESULT FirmwareFilter::Refuse(std::wstring call) {
    ++stats_.refused;
    auto& calls = stats_.refusedCalls;
    if (calls.size() < 20 && std::find(calls.begin(), calls.end(), call) == calls.end())
        calls.push_back(std::move(call));
    return WBEM_E_METHOD_DISABLED;
}

HRESULT FirmwareFilter::Record(HRESULT result) {
    lastError_ = FAILED(result) ? result : S_OK;
    if (result == WBEM_E_ACCESS_DENIED || result == E_ACCESSDENIED)
        accessDenied_ = true;
    return result;
}

STDMETHODIMP FirmwareFilter::GetObject(const BSTR path, long flags, IWbemContext* context, IWbemClassObject** object, IWbemCallResult** result) {
    if (!path || !object || wcscmp(path, kFirmwareClass))
        return Refuse(L"GetObject");
    ComPtr<IWbemClassObject> definition, parameters;
    HRESULT hr = Record(inner_->GetObject(path, flags, context, &definition, result));
    if (FAILED(hr))
        return hr;
    // Probe mishandles a class without this method (it releases an object twice), so stop here instead.
    hr = definition ? definition->GetMethod(L"Thermal_Information", 0, &parameters, nullptr) : WBEM_E_NOT_FOUND;
    if (FAILED(hr) || !parameters)
        return Record(WBEM_E_NOT_FOUND);
    *object = definition.Detach();
    return hr;
}

STDMETHODIMP FirmwareFilter::CreateInstanceEnum(const BSTR filter, long flags, IWbemContext* context, IEnumWbemClassObject** enumerator) {
    if (!filter || !enumerator || wcscmp(filter, kFirmwareClass))
        return Refuse(L"CreateInstanceEnum");
    // Probe uses an uninitialized pointer if there is no instance, so check first. This also shows the real error.
    ComPtr<IEnumWbemClassObject> check;
    HRESULT hr = Record(inner_->CreateInstanceEnum(filter, flags, context, &check));
    if (FAILED(hr))
        return hr;
    ComPtr<IWbemClassObject> instance;
    ULONG count = 0;
    hr = check->Next(10000, 1, &instance, &count);
    if (FAILED(hr))
        return Record(hr);
    if (count != 1 || !instance)
        return Record(WBEM_E_NOT_FOUND);
    return Record(inner_->CreateInstanceEnum(filter, flags, context, enumerator));
}

STDMETHODIMP FirmwareFilter::ExecMethod(const BSTR path, const BSTR method, long flags, IWbemContext* context, IWbemClassObject* in,
    IWbemClassObject** out, IWbemCallResult** result) {
    const std::wstring name = method ? method : L"(none)";
    VARIANT args{};
    if (!path || !wcsstr(path, kFirmwareClass) || !in || FAILED(in->Get(L"arg2", 0, &args, nullptr, nullptr)) || args.vt != VT_I4) {
        VariantClear(&args);
        return Refuse(name + L" with unexpected arguments");
    }
    if (!rule_(name, args.ulVal))
        return Refuse(std::format(L"{} operation 0x{:02X}", name, args.ulVal & 0xff));
    ++stats_.allowed;
    return Record(inner_->ExecMethod(path, method, flags, context, in, out, result));
}
