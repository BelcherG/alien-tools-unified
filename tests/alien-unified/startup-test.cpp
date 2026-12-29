// The task that starts the application at sign-in. It is only read by Windows' own parser here, never registered.
#include <windows.h>
#include <comdef.h>
#include <taskschd.h>
#include <wrl/client.h>

#include "Startup.h"

using Microsoft::WRL::ComPtr;

void RunStartupTests(void (*check)(bool ok, const char* what)) {
    puts("\n[start with Windows]");
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        const wchar_t program[] = L"C:\\Program Files\\A & B\\alien-unified.exe", sid[] = L"S-1-5-21-1-2-3-1001";
        ComPtr<ITaskService> service;
        ComPtr<ITaskDefinition> task;
        check(SUCCEEDED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service)))
            && SUCCEEDED(service->Connect(_variant_t(), _variant_t(), _variant_t(), _variant_t())) && SUCCEEDED(service->NewTask(0, &task))
            && SUCCEEDED(task->put_XmlText(_bstr_t(Startup::TaskXml(sid, program).c_str()))), "Windows accepts the task");
        if (task) {
            ComPtr<IPrincipal> principal;
            ComPtr<ITaskSettings> settings;
            ComPtr<IActionCollection> actions;
            ComPtr<IAction> action;
            ComPtr<IExecAction> start;
            ComPtr<ITriggerCollection> triggers;
            ComPtr<ITrigger> trigger;
            ComPtr<ILogonTrigger> logon;
            TASK_RUNLEVEL_TYPE level{};
            TASK_LOGON_TYPE type{};
            _bstr_t path, arguments, user, limit;
            VARIANT_BOOL noBattery = VARIANT_TRUE, stops = VARIANT_TRUE;
            LONG count = 0;
            int priority = 0;
            check(SUCCEEDED(task->get_Principal(&principal)) && SUCCEEDED(principal->get_RunLevel(&level)) && SUCCEEDED(principal->get_LogonType(&type))
                && level == TASK_RUNLEVEL_HIGHEST && type == TASK_LOGON_INTERACTIVE_TOKEN, "it runs as administrator in the user's own session");
            check(SUCCEEDED(task->get_Settings(&settings)) && SUCCEEDED(settings->get_DisallowStartIfOnBatteries(&noBattery))
                && SUCCEEDED(settings->get_StopIfGoingOnBatteries(&stops)) && noBattery == VARIANT_FALSE && stops == VARIANT_FALSE,
                "it starts on battery, and unplugging does not end it");
            check(settings && SUCCEEDED(settings->get_ExecutionTimeLimit(limit.GetAddress())) && limit == _bstr_t(L"PT0S")
                && SUCCEEDED(settings->get_Priority(&priority)) && priority == 5, "it has no time limit and normal priority");
            check(SUCCEEDED(task->get_Actions(&actions)) && SUCCEEDED(actions->get_Count(&count)) && count == 1 && SUCCEEDED(actions->get_Item(1, &action))
                && SUCCEEDED(action.As(&start)) && SUCCEEDED(start->get_Path(path.GetAddress())) && SUCCEEDED(start->get_Arguments(arguments.GetAddress()))
                && path == _bstr_t(program) && arguments == _bstr_t(L"--tray"), "it starts the given program, hidden");
            check(SUCCEEDED(task->get_Triggers(&triggers)) && SUCCEEDED(triggers->get_Count(&count)) && count == 1 && SUCCEEDED(triggers->get_Item(1, &trigger))
                && SUCCEEDED(trigger.As(&logon)) && SUCCEEDED(logon->get_UserId(user.GetAddress())) && user.length() > 0, "it starts when this user signs in");
        }
    }
    check(Startup::CopyFolder().ends_with(L"\\AlienTools Unified"), "the copy goes into its own folder in Program Files");
    if (SUCCEEDED(com))
        CoUninitialize();
}
