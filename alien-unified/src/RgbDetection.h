#pragma once
#include "HardwareReader.h"

// Lists supported lighting controllers. Sends no HID reports and opens devices without read or write access.
std::vector<RgbController> DetectRgbControllers();
