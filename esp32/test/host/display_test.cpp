// Host test of the SSD1306 driver (peripherals/drivers/ssd1306.h) against the I2C fake, of the status screen and the
// battery gauge (peripherals/display/) and of the display settings. With the argument --show it prints the screens.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <peripherals/drivers/ssd1306.h>
#include <peripherals/display/battery_gauge.h>
#include <peripherals/display/status_screen.h>
#include <settings/peripherals_settings.h>

static int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

constexpr uint8_t ADDR = 0x3C;

// The panel's memory and whether it is lit, from the transfers it was sent, decoded as the datasheet has it (8.1.5.2).
struct Panel {
    uint8_t memory[8][128];
    bool lit = false;
    int page = 0, column = 0;

    Panel() { memset(memory, 0xA5, sizeof(memory)); } // random after power-on

    void command(uint8_t c) {
        if (c >= 0xB0 && c <= 0xB7) page = c & 7;
        else if (c <= 0x0F) column = (column & 0xF0) | c;
        else if (c <= 0x1F) column = (column & 0x0F) | (c & 0xF) << 4;
        else if (c == 0xAE || c == 0xAF) lit = c == 0xAF;
    }

    void receive(const std::vector<uint8_t> &bytes) {
        size_t i = 0;
        while (i < bytes.size() && bytes[i] == 0x80) {
            command(bytes[i + 1]);
            i += 2;
        }
        if (i >= bytes.size()) return;
        if (bytes[i] == 0x40)
            for (i++; i < bytes.size(); i++) memory[page][column++ & 127] = bytes[i];
        else if (bytes.size() == 2) command(bytes[1]); // the setup's operands are not single commands
        else lit = false;                              // the setup, which starts with display off
    }

    // Takes what was written since the last call.
    void receiveAll() {
        for (const auto &bytes : fake_i2c::written) receive(bytes);
        fake_i2c::written.clear();
    }

    bool shows(const Canvas &canvas) const { return memcmp(memory, canvas.pages, sizeof(memory)) == 0; }
};

static void powerOn() {
    fake_i2c::reset();
    I2CBus::instance().begin(21, 22);
}

static void anAbsentDisplayIsNotStarted() {
    powerOn();
    fake_i2c::absent.insert(ADDR);
    Ssd1306 display;
    CHECK(!display.begin(ADDR, false));
    CHECK(!display.active());
    CHECK(!display.flush());
    display.stop();
    CHECK(fake_i2c::written.empty());
    I2CBus::instance().end();
}

static void itLightsOnceTheWholePictureIsSent() {
    powerOn();
    Ssd1306 display;
    Panel panel;
    CHECK(display.begin(ADDR, false));
    display.frame().text(0, 0, "Leika", 2);
    for (int i = 0; i < Ssd1306::CHUNKS; i++) {
        CHECK(display.flush());
        panel.receiveAll();
        CHECK(!panel.lit);
    }
    CHECK(panel.shows(display.frame()));
    CHECK(display.flush());
    panel.receiveAll();
    CHECK(panel.lit);

    CHECK(display.flush()); // nothing changed, so nothing is sent
    CHECK(fake_i2c::written.empty());

    display.stop();
    panel.receiveAll();
    CHECK(!panel.lit);
    I2CBus::instance().end();
}

static void onlyWhatChangedIsSentInSmallPieces() {
    powerOn();
    Ssd1306 display;
    Panel panel;
    CHECK(display.begin(ADDR, false));
    for (int i = 0; i <= Ssd1306::CHUNKS; i++) display.flush();
    panel.receiveAll();

    display.frame().pages[7][127] = 0x81;
    display.frame().pages[3][16] = 0x42;
    int transfers = 0;
    for (int i = 0; i < 5; i++) {
        CHECK(display.flush());
        CHECK(fake_i2c::written.size() <= 1);
        // With the address, 24 bytes: 0.54 ms at 400 kHz, half of what the servo burst takes.
        for (const auto &bytes : fake_i2c::written) CHECK(bytes.size() <= 23);
        transfers += fake_i2c::written.size();
        panel.receiveAll();
    }
    CHECK(transfers == 2);
    CHECK(panel.shows(display.frame()));
    I2CBus::instance().end();
}

static void aPartThatKeepsChangingDoesNotHoldUpTheRest() {
    powerOn();
    Ssd1306 display;
    Panel panel;
    CHECK(display.begin(ADDR, false));
    for (int i = 0; i <= Ssd1306::CHUNKS; i++) display.flush();
    panel.receiveAll();
    display.frame().pages[5][40] = 0xFF;
    for (int i = 0; i < 3; i++) {
        display.frame().pages[0][0]++;
        display.flush();
        panel.receiveAll();
    }
    CHECK(panel.memory[5][40] == 0xFF);
    I2CBus::instance().end();
}

static void aDisplayThatStopsAnsweringEndsAndComesBackWhole() {
    powerOn();
    Ssd1306 display;
    CHECK(display.begin(ADDR, false));
    display.frame().text(0, 2, "Stand");
    for (int i = 0; i <= Ssd1306::CHUNKS; i++) display.flush();
    fake_i2c::absent.insert(ADDR);
    display.frame().text(0, 3, "x");
    CHECK(!display.flush());
    CHECK(!display.active());

    // It lost its memory with its power, so all of the picture is sent again, though none of it changed.
    fake_i2c::absent.clear();
    fake_i2c::written.clear();
    Panel panel;
    CHECK(display.begin(ADDR, false));
    for (int i = 0; i <= Ssd1306::CHUNKS; i++) CHECK(display.flush());
    panel.receiveAll();
    CHECK(panel.lit && panel.shows(display.frame()));
    I2CBus::instance().end();
}

static void flippingTurnsRowsAndColumns() {
    for (const bool flipped : {false, true}) {
        powerOn();
        Ssd1306 display;
        CHECK(display.begin(ADDR, flipped));
        const auto &setup = fake_i2c::written.at(0);
        const auto has = [&](uint8_t c) { return std::find(setup.begin(), setup.end(), c) != setup.end(); };
        CHECK(has(0xA0) == flipped && has(0xC0) == flipped);
        CHECK(has(0xA1) == !flipped && has(0xC8) == !flipped);
        I2CBus::instance().end();
    }
}

// The text a page shows, read back through the font; '~' for a cell that is no character.
static std::string readPage(const Canvas &canvas, int page) {
    std::string text;
    for (int cell = 0; cell < Canvas::TEXT_COLUMNS; cell++) {
        char found = '~';
        for (char c = ' '; c < '~'; c++)
            if (memcmp(&canvas.pages[page][cell * Canvas::CELL_WIDTH], FONT_5X7[c - ' '], 5) == 0) found = c;
        text += found;
    }
    return text.substr(0, text.find_last_not_of(' ') + 1);
}

static void show(const char *title, const Canvas &canvas) {
    std::printf("%s\n", title);
    for (int y = 0; y < 64; y += 2) { // two rows a line
        for (int x = 0; x < Canvas::WIDTH; x++) {
            const bool top = canvas.pages[y / 8][x] >> (y % 8) & 1, bottom = canvas.pages[y / 8][x] >> (y % 8 + 1) & 1;
            std::printf("%s", top && bottom ? "█" : top ? "▀" : bottom ? "▄" : " ");
        }
        std::printf("|\n");
    }
}

static void theStatusScreenReads(bool print) {
    Canvas canvas;
    RobotStatus robot;
    robot.mode = socket_message_ModesEnum_WALK;
    robot.network = RobotStatus::Network::Station;
    robot.rssi = -61;
    snprintf(robot.ip, sizeof(robot.ip), "192.168.100.139");
    snprintf(robot.hostname, sizeof(robot.hostname), "spot-micro-a1b2c3d4e5f6");
    drawStatus(canvas, robot, {true, 15.42f, 82, false});
    CHECK(readPage(canvas, 2) == "Walk");
    CHECK(readPage(canvas, 4) == "WiFi -61 dBm");
    CHECK(readPage(canvas, 5) == "192.168.100.139");
    CHECK(readPage(canvas, 6) == "spot-micro-a1b2c3d4e5");
    CHECK(readPage(canvas, 7) == "f6");
    if (print) show("in a network", canvas);

    robot.network = RobotStatus::Network::AccessPoint;
    snprintf(robot.hostname, sizeof(robot.hostname), "leika");
    drawStatus(canvas, robot, {true, 12.8f, 100, true});
    CHECK(readPage(canvas, 2) == "BATTERY LOW");
    CHECK(readPage(canvas, 4) == "Access point");
    CHECK(readPage(canvas, 6) == "leika");
    CHECK(readPage(canvas, 7).empty()); // the last picture is gone
    if (print) show("on its access point, battery low", canvas);

    drawStatus(canvas, RobotStatus {}, {});
    CHECK(readPage(canvas, 0) == "No power sensor");
    CHECK(readPage(canvas, 2) == "Deactivated");
    CHECK(readPage(canvas, 4) == "No WiFi");
    if (print) show("just booted", canvas);

    // Without the number of cells there is a voltage and no charge; the widest pair leaves a gap between them.
    drawStatus(canvas, robot, {true, 6.0f, -1, false});
    CHECK(canvas.pages[0][0] != 0 || canvas.pages[0][2] != 0);
    drawStatus(canvas, robot, {true, 16.8f, 100, false});
    for (int x = 48; x < 68; x++) CHECK(canvas.pages[0][x] == 0 && canvas.pages[1][x] == 0);
}

static void textIsCutAtTheEdges() {
    struct {
        Canvas canvas;
        uint8_t after[64] {};
    } guarded;
    guarded.canvas.text(120, 7, "WWWW", 2);
    guarded.canvas.text(0, 0, "\xD0\xAF"); // not ASCII: a question mark a byte
    for (const uint8_t byte : guarded.after) CHECK(byte == 0);
    CHECK(readPage(guarded.canvas, 0) == "??");
}

static void theChargeFollowsTheCurve() {
    CHECK(cellCharge(4.2f) == 100 && cellCharge(4.3f) == 100);
    CHECK(cellCharge(3.2f) == 0 && cellCharge(0) == 0);
    CHECK(std::fabs(cellCharge(3.75f) - 47.5f) < 0.1f);
    for (float volts = 3.0f; volts < 4.3f; volts += 0.01f) CHECK(cellCharge(volts + 0.01f) >= cellCharge(volts));

    BatteryGauge gauge;
    gauge.update(16.8f); // the first reading counts in full
    CHECK(gauge.percent(4) == 100);
    for (int i = 0; i < 5; i++) gauge.update(14.0f); // half a second's sag
    CHECK(gauge.percent(4) >= 95);
    for (int i = 0; i < 1000; i++) gauge.update(14.8f);
    CHECK(gauge.percent(4) == 40);
    gauge.reset();
    gauge.update(12.8f);
    CHECK(gauge.percent(4) == 0);
}

static void settingsAreCheckedAndKept() {
    CHECK(validDisplaySettings(displayDefaults()));
    CHECK(!displayDefaults().enabled);
    CHECK(validDisplaySettings({.enabled = true, .address = 0x3D, .flipped = true, .battery_cells = 6}));
    CHECK(!validDisplaySettings({.enabled = true, .address = 0x40, .flipped = false, .battery_cells = 0}));
    CHECK(!validDisplaySettings({.enabled = true, .address = 0x3C, .flipped = false, .battery_cells = 7}));

    PeripheralsConfiguration stored = PeripheralsConfiguration_defaults();
    stored.display = {.enabled = true, .address = 0x3D, .flipped = true, .battery_cells = 4};
    PeripheralsConfiguration pinsOnly = api_PeripheralSettings_init_zero;
    pinsOnly.sda = stored.sda;
    pinsOnly.scl = stored.scl;
    CHECK(PeripheralsConfiguration_save(pinsOnly, stored) == StateUpdateResult::CHANGED);
    CHECK(stored.has_display && stored.display.enabled && stored.display.battery_cells == 4);

    PeripheralsConfiguration bad = stored;
    bad.display.address = 0x40;
    CHECK(PeripheralsConfiguration_save(bad, stored) == StateUpdateResult::ERROR);
    CHECK(stored.display.address == 0x3D);

    // A file from before the display reads as the defaults.
    PeripheralsConfiguration old = api_PeripheralSettings_init_zero, read = api_PeripheralSettings_init_zero;
    PeripheralsConfiguration_read(old, read);
    CHECK(read.has_display && !read.display.enabled && read.display.address == 0x3C);
}

int main(int argc, char **argv) {
    anAbsentDisplayIsNotStarted();
    itLightsOnceTheWholePictureIsSent();
    onlyWhatChangedIsSentInSmallPieces();
    aPartThatKeepsChangingDoesNotHoldUpTheRest();
    aDisplayThatStopsAnsweringEndsAndComesBackWhole();
    flippingTurnsRowsAndColumns();
    theStatusScreenReads(argc > 1 && !strcmp(argv[1], "--show"));
    textIsCutAtTheEdges();
    theChargeFollowsTheCurve();
    settingsAreCheckedAndKept();
    if (failures == 0) std::printf("display tests passed\n");
    return failures == 0 ? 0 : 1;
}
