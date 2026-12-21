#pragma once

#include <peripherals/display/canvas.h>
#include <platform_shared/message.pb.h>
#include <cstdio>
#include <cstring>

/** What the display shows of the robot besides its battery; the service task hands it over once a second. */
struct RobotStatus {
    enum class Network { None, Station, AccessPoint };

    socket_message_ModesEnum mode = socket_message_ModesEnum_DEACTIVATED;
    Network network = Network::None;
    int rssi = 0;        // dBm, in a network
    char ip[16] = "";    // the robot's address in the network or on its own access point
    char hostname[33] = "";
};

struct BatteryStatus {
    bool measured = false; // a power sensor is active and has been read
    float volts = 0;
    int percent = -1;      // -1: the number of cells is not set
    bool low = false;      // under the cut-off voltage, which holds the robot deactivated
};

inline const char *modeLabel(socket_message_ModesEnum mode) {
    switch (mode) {
        case socket_message_ModesEnum_DEACTIVATED: return "Deactivated";
        case socket_message_ModesEnum_IDLE: return "Idle";
        case socket_message_ModesEnum_CALIBRATION: return "Calibration";
        case socket_message_ModesEnum_REST: return "Rest";
        case socket_message_ModesEnum_STAND: return "Stand";
        case socket_message_ModesEnum_WALK: return "Walk";
        case socket_message_ModesEnum_ANIMATE: return "Animation";
        case socket_message_ModesEnum_WALK_NN: return "Learned walk";
        default: return "Unknown";
    }
}

/**
 * The status screen: the battery large in the top two pages, which are the yellow band of a two-colour module, then
 * the mode, the network, the address and the hostname, over two lines when it is long.
 */
inline void drawStatus(Canvas &canvas, const RobotStatus &robot, const BatteryStatus &battery) {
    canvas.clear();
    char line[24];

    if (!battery.measured) {
        canvas.text(0, 0, "No power sensor");
    } else {
        int x = 0;
        if (battery.percent >= 0) {
            snprintf(line, sizeof(line), "%d%%", battery.percent);
            x = canvas.text(0, 0, line, 2);
        }
        snprintf(line, sizeof(line), "%.1fV", battery.volts);
        canvas.text(x ? Canvas::WIDTH - Canvas::textWidth(strlen(line), 2) : 0, 0, line, 2);
    }

    canvas.text(0, 2, battery.low ? "BATTERY LOW" : modeLabel(robot.mode));

    switch (robot.network) {
        case RobotStatus::Network::Station: snprintf(line, sizeof(line), "WiFi %d dBm", robot.rssi); break;
        case RobotStatus::Network::AccessPoint: snprintf(line, sizeof(line), "Access point"); break;
        default: snprintf(line, sizeof(line), "No WiFi"); break;
    }
    canvas.text(0, 4, line);
    canvas.text(0, 5, robot.ip);

    snprintf(line, sizeof(line), "%.*s", Canvas::TEXT_COLUMNS, robot.hostname);
    canvas.text(0, 6, line);
    if (strlen(robot.hostname) > static_cast<size_t>(Canvas::TEXT_COLUMNS))
        canvas.text(0, 7, robot.hostname + Canvas::TEXT_COLUMNS);
}
