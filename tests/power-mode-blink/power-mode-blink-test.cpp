// Regression test: failed power mode reads must not make Caps Lock blink for hours.
//
// Runs the real MonHelper.cpp and FanCurve.cpp. The hardware SDK, the registry-backed
// configuration and the keyboard are replaced below, so nothing outside this process changes.

#include <windows.h>
#include <cstdio>
#include "MonHelper.h"
#include "ConfigFan.h"
#include "common.h"

void CMonProc(LPVOID);
void PowerChangeNotify(bool needBlink, HWND power_list);

// Globals the upstream code expects from its host application.
ConfigFan* fan_conf = NULL;
MonHelper* mon = NULL;
HWND fanWindow = NULL, tipWindow = NULL, tempList = NULL, mDlg = NULL;
HINSTANCE hInst = NULL;

namespace {
	enum class Read { ok, failed, failedAfterGModeCheck };

	Read readResult = Read::ok;
	int biosMode = 0xa0, readsInPoll = 0;
	bool hasGMode = false, notifyDuringPoll = false;
	int setPowerCalls = 0, lastSetPower = -1, setBoostCalls = 0, setGModeCalls = 0;
	int blinks = 0, lastBlink = -1, maxBlink = -1, notifications = 0;
	string lastMessage;
	int failures = 0;

	void Check(bool ok, const char* what) {
		printf("%s %s\n", ok ? "PASS" : "FAIL", what);
		failures += !ok;
	}

	void ResetCounters() {
		setPowerCalls = setBoostCalls = setGModeCalls = blinks = notifications = 0;
		lastSetPower = lastBlink = maxBlink = -1;
	}

	struct FakeRefresher : IWbemRefresher {
		STDMETHODIMP QueryInterface(REFIID, void** out) { *out = NULL; return E_NOINTERFACE; }
		STDMETHODIMP_(ULONG) AddRef() { return 1; }
		STDMETHODIMP_(ULONG) Release() { return 1; }
		STDMETHODIMP Refresh(long) { return S_OK; }
	} refresher;
}

// --- Hardware SDK replacement. GetPower and GetGMode follow alienfan-SDK_v2.
namespace AlienFan_SDK {
	Control::Control() { m_Refresher = &refresher; }
	Control::~Control() {}
	bool Control::Probe(bool) {
		isAlienware = isSupported = true;
		isGmode = hasGMode;
		fans = { { 0x32, 1 }, { 0x33, 6 } };
		powers = { 0, 0xa0, 0xa1, 0xa3 };
		sensors.push_back({ { 1, 1 }, "CPU" });
		return true;
	}
	int Control::GetFanRPM(int) { return 2000; }
	int Control::GetMaxRPM(int) { return 5000; }
	int Control::GetFanBoost(int) { return 0; }
	int Control::GetTempValue(int) { return 50; }
	int Control::SetFanBoost(int, byte) { setBoostCalls++; return 0; }
	int Control::SetTCC(byte) { return 0; }
	int Control::SetXMP(byte) { return 0; }
	int Control::SetGMode(bool) { setGModeCalls++; return 0; }
	int Control::SetPower(byte level) {
		setPowerCalls++;
		lastSetPower = level;
		// The polling thread is here while powerMode still holds the failed read.
		// A hotkey handled now is the race that started the endless blinking.
		if (notifyDuringPoll)
			PowerChangeNotify(true, NULL);
		return 0;
	}
	int Control::GetPower(bool raw) {
		readsInPoll++;
		if (readResult == Read::failed || (readResult == Read::failedAfterGModeCheck && readsInPoll > 1))
			return -1;
		if (raw) return biosMode;
		for (size_t i = 0; i < powers.size(); i++)
			if (powers[i] == biosMode) return (int)i;
		return -1;
	}
	int Control::GetGMode() {
		if (!isGmode) return 0;
		int pm = GetPower(true);
		return pm == 0xab || pm < 0;
	}
}

// --- Configuration replacement: same results, no registry.
ConfigFan::ConfigFan() {
	lastSelectedSensor = 0;
	startWithWindows = startMinimized = updateCheck = awcc_disable = keyShortcuts = 0;
	keepSystem = ocEnable = diskSensors = forceControl = 0;
	pollingRate = 750;
	numlockActive = 1;
}
ConfigFan::~ConfigFan() {}
string ConfigFan::GetPowerName(vector<byte>* list, int index) {
	return index < 0 ? "Unknown" : index >= (int)list->size() ? "G-Mode" : GetPowerName(list->at(index));
}
string ConfigFan::GetPowerName(int index) { return "Level " + to_string(index); }
string ConfigFan::GetSensorName(AlienFan_SDK::ALIENFAN_SEN_INFO* s) { return s->name; }
int ConfigFan::GetFanScale(byte) { return 100; }
int ConfigFan::GetRawBoost(int boost, byte) { return boost; }
void ConfigFan::UpdateBoost(byte, byte, WORD) {}
map<WORD, sen_block>* ConfigFan::GetFanBlocks() { return &lastProf->fanControls[lastSelectedFan]; }
sen_block* ConfigFan::GetSenBlock() { return &lastProf->fanControls[lastSelectedFan][lastSelectedSensor]; }

// --- Common.cpp replacements: record instead of pressing keys or showing messages.
void BlinkNumLock(int howmany) {
	blinks++;
	lastBlink = howmany;
	maxBlink = max(maxBlink, howmany);
}
void ShowNotification(NOTIFYICONDATA*, string, string message) { notifications++; lastMessage = message; }
HWND SetToolTip(HWND, string) { return NULL; }
void CreateToolTip(HWND, HWND&) {}

static void Poll() {
	readsInPoll = 0;
	CMonProc(mon);
}

static void RepeatedFailures(bool gmode, Read failure, const char* name) {
	const int kPolls = 1000;
	hasGMode = gmode;
	readResult = Read::ok;
	biosMode = 0xa0;
	notifyDuringPoll = false;
	fan_conf->lastProf->powerStage = 1; // 0xa0: not manual, so no polling thread is started.
	mon = new MonHelper();
	Poll();
	printf("\n[%s]\n", name);
	Check(mon->powerMode == 1, "starts in the profile's mode");

	ResetCounters();
	readResult = failure;
	notifyDuringPoll = true;
	for (int i = 0; i < kPolls; i++)
		Poll();
	notifyDuringPoll = false;
	printf("     polls %d, SetPower %d (last 0x%x), SetGMode %d, SetFanBoost %d, notifications %d, longest blink request %d\n",
		kPolls, setPowerCalls, lastSetPower, setGModeCalls, setBoostCalls, notifications, maxBlink);
	Check(maxBlink <= mon->powerSize, "no blink request is longer than the number of modes");
	Check(mon->powerMode == 1, "power mode is valid after every failed poll");
	Check(setPowerCalls == 0 || lastSetPower == 0xa0, "only the profile's own mode is re-applied");

	readResult = Read::ok;
	ResetCounters();
	Poll();
	Check(mon->powerMode == 1 && !setPowerCalls && !setBoostCalls, "normal polling resumes without writes");
	delete mon;
	mon = NULL;
}

int main() {
	fan_conf = new ConfigFan();

	RepeatedFailures(false, Read::failed, "every read fails, no G-Mode");
	RepeatedFailures(true, Read::failed, "every read fails, G-Mode available");
	RepeatedFailures(true, Read::failedAfterGModeCheck, "read fails after the G-Mode check");

	// Same bad value without the race, so Debug builds (which mask failed reads) test it too.
	printf("\n[notification handling]\n");
	hasGMode = true;
	readResult = Read::ok;
	mon = new MonHelper();
	ResetCounters();
	mon->powerMode = (WORD)-1;
	PowerChangeNotify(true, NULL);
	Check(!blinks, "an unknown mode does not blink");
	Check(notifications == 1 && lastMessage.find("Unknown") != string::npos, "an unknown mode is reported as Unknown");
	bool allRight = true;
	for (WORD mode = 0; mode <= mon->powerSize; mode++) { // powerSize itself means G-Mode.
		ResetCounters();
		mon->powerMode = mode;
		PowerChangeNotify(true, NULL);
		allRight = allRight && blinks == 1 && lastBlink == mode;
	}
	Check(allRight && lastMessage.find("G-Mode") != string::npos, "every valid mode still blinks its own number");
	ResetCounters();
	PowerChangeNotify(false, NULL);
	Check(!blinks && notifications == 1, "blinking stays off when the option is off");

	printf("\nfailures: %d\n", failures);
	return failures;
}
