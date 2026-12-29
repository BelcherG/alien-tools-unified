#pragma once
#include <windows.h>

// Allows one instance per Windows session.
class SingleInstance {
public:
    SingleInstance();
    ~SingleInstance();
    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    bool IsPrimary() const { return primary_; }

    // Asks the running instance to show its window. Returns false if it could not be reached.
    static bool ActivateExisting(const wchar_t* windowClass);

    // Message sent to the running instance.
    static UINT ActivateMessage();

private:
    HANDLE mutex_ = nullptr;
    bool primary_ = false;
};
