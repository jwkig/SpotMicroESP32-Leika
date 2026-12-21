#pragma once

#include <platform_shared/api.pb.h>

// 6S is 25.2 V full, near the 26 V an INA219 takes.
constexpr uint32_t MAX_BATTERY_CELLS = 6;

/** The status display; a settings file from before it gets these, which leave it off. */
inline api_DisplaySettings displayDefaults() {
    return {.enabled = false, .address = 0x3C, .flipped = false, .battery_cells = 0};
}

inline api_DisplaySettings effectiveDisplaySettings(const api_PeripheralSettings &settings) {
    return settings.has_display ? settings.display : displayDefaults();
}

/** An SSD1306 answers at 0x3C or 0x3D, by a solder bridge on its module. */
inline bool validDisplaySettings(const api_DisplaySettings &display) {
    return (display.address == 0x3C || display.address == 0x3D) && display.battery_cells <= MAX_BATTERY_CELLS;
}
