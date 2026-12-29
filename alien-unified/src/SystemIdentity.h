#pragma once
#include <windows.h>

#include <span>
#include <string>

struct SystemIdentity {
    std::wstring manufacturer, model;
};

// Reads the names from an SMBIOS structure table (the BIOS information table).
SystemIdentity ParseSmbios(std::span<const BYTE> table);

// Uses the copy of the table that Windows keeps. Does not contact the devices.
SystemIdentity ReadSystemIdentity();
