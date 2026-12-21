#pragma once

#include <cstddef>
#include <cmath>
#include <iterator>

/** The charge of one lithium-ion cell at rest, in percent, between the points of a typical discharge curve. */
inline float cellCharge(float volts) {
    constexpr struct {
        float volts, percent;
    } CURVE[] = {{3.20f, 0},  {3.30f, 3},  {3.40f, 7},  {3.50f, 14}, {3.60f, 25}, {3.70f, 40},
                 {3.80f, 55}, {3.90f, 68}, {4.00f, 80}, {4.10f, 90}, {4.20f, 100}};
    if (!(volts > CURVE[0].volts)) return 0;
    for (size_t i = 1; i < std::size(CURVE); i++) {
        const auto &low = CURVE[i - 1], &high = CURVE[i];
        if (volts < high.volts)
            return low.percent + (high.percent - low.percent) * (volts - low.volts) / (high.volts - low.volts);
    }
    return 100;
}

/**
 * The battery's charge from its voltage. The voltage sags with every step, so it is averaged over about 10 s; under a
 * steady load the charge still reads low, and rises again at rest.
 */
class BatteryGauge {
  public:
    static constexpr float SMOOTHING = 0.01f; // of a reading every 100 ms

    void reset() { _volts = 0; }

    void update(float volts) { _volts = _volts > 0 ? _volts + SMOOTHING * (volts - _volts) : volts; }

    /** 0 to 100, for a battery of `cells` in series. */
    int percent(int cells) const { return static_cast<int>(std::lround(cellCharge(_volts / cells))); }

  private:
    float _volts = 0;
};
