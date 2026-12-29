#pragma once
#include <windows.h>
#include <wbemcli.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <string_view>

#include "HardwareReader.h"

// Set by the project file. 0 refuses the read of the maximum fan speeds.
#ifndef ALIENUNIFIED_LIVE_FANMAX
#define ALIENUNIFIED_LIVE_FANMAX 0
#endif

// True only for firmware operations known to read. args is the packed argument: operation, then two parameters.
// Every other operation, known or not, is refused.
bool IsReadOnlyFirmwareCall(std::wstring_view method, DWORD args);

// Stands between the AlienFan SDK and Windows Management Instrumentation (WMI).
// The SDK has getters and setters in one class, so the limits are enforced here:
// a call that the rule does not allow never reaches the firmware, whatever the SDK asks for.
// Monitoring uses IsReadOnlyFirmwareCall. Cooling control uses its own rule, see ThermalFilter.h.
class FirmwareFilter final : public IWbemServices {
public:
    using Rule = std::function<bool(std::wstring_view method, DWORD args)>;
    FirmwareFilter(IWbemServices* inner, Rule rule) : rule_(std::move(rule)) { inner_.Attach(inner); } // Takes over the reference.

    const FirmwareCallStats& Stats() const { return stats_; }
    HRESULT LastError() const { return lastError_; } // S_OK if the last call worked.
    bool AccessDenied() const { return accessDenied_; }

    // Other interfaces are not offered, because they could go around the filter.
    STDMETHODIMP QueryInterface(REFIID iid, void** object) override;
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP GetObject(const BSTR path, long flags, IWbemContext* context, IWbemClassObject** object, IWbemCallResult** result) override;
    STDMETHODIMP CreateInstanceEnum(const BSTR filter, long flags, IWbemContext* context, IEnumWbemClassObject** enumerator) override;
    STDMETHODIMP ExecMethod(const BSTR path, const BSTR method, long flags, IWbemContext* context, IWbemClassObject* in,
        IWbemClassObject** out, IWbemCallResult** result) override;

    // Not needed, so not available.
    STDMETHODIMP OpenNamespace(const BSTR, long, IWbemContext*, IWbemServices**, IWbemCallResult**) override { return Refuse(L"OpenNamespace"); }
    STDMETHODIMP CancelAsyncCall(IWbemObjectSink*) override { return Refuse(L"CancelAsyncCall"); }
    STDMETHODIMP QueryObjectSink(long, IWbemObjectSink**) override { return Refuse(L"QueryObjectSink"); }
    STDMETHODIMP GetObjectAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"GetObjectAsync"); }
    STDMETHODIMP PutClass(IWbemClassObject*, long, IWbemContext*, IWbemCallResult**) override { return Refuse(L"PutClass"); }
    STDMETHODIMP PutClassAsync(IWbemClassObject*, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"PutClassAsync"); }
    STDMETHODIMP DeleteClass(const BSTR, long, IWbemContext*, IWbemCallResult**) override { return Refuse(L"DeleteClass"); }
    STDMETHODIMP DeleteClassAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"DeleteClassAsync"); }
    STDMETHODIMP CreateClassEnum(const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Refuse(L"CreateClassEnum"); }
    STDMETHODIMP CreateClassEnumAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"CreateClassEnumAsync"); }
    STDMETHODIMP PutInstance(IWbemClassObject*, long, IWbemContext*, IWbemCallResult**) override { return Refuse(L"PutInstance"); }
    STDMETHODIMP PutInstanceAsync(IWbemClassObject*, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"PutInstanceAsync"); }
    STDMETHODIMP DeleteInstance(const BSTR, long, IWbemContext*, IWbemCallResult**) override { return Refuse(L"DeleteInstance"); }
    STDMETHODIMP DeleteInstanceAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"DeleteInstanceAsync"); }
    STDMETHODIMP CreateInstanceEnumAsync(const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"CreateInstanceEnumAsync"); }
    STDMETHODIMP ExecQuery(const BSTR, const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Refuse(L"ExecQuery"); }
    STDMETHODIMP ExecQueryAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"ExecQueryAsync"); }
    STDMETHODIMP ExecNotificationQuery(const BSTR, const BSTR, long, IWbemContext*, IEnumWbemClassObject**) override { return Refuse(L"ExecNotificationQuery"); }
    STDMETHODIMP ExecNotificationQueryAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemObjectSink*) override { return Refuse(L"ExecNotificationQueryAsync"); }
    STDMETHODIMP ExecMethodAsync(const BSTR, const BSTR, long, IWbemContext*, IWbemClassObject*, IWbemObjectSink*) override { return Refuse(L"ExecMethodAsync"); }

private:
    ~FirmwareFilter() = default;
    HRESULT Refuse(std::wstring call);
    HRESULT Record(HRESULT result);

    const Rule rule_;
    Microsoft::WRL::ComPtr<IWbemServices> inner_;
    ULONG references_ = 1; // Used from one thread.
    FirmwareCallStats stats_;
    HRESULT lastError_ = S_OK;
    bool accessDenied_ = false;
};
