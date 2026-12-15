#pragma once
#include "scene/Behavior.hpp"
#include "scene/SceneLighting.hpp"
namespace sos {
/// Computes physically coherent 24-hour sun direction, sunlight, twilight/night ambient,
/// horizon/zenith sky colors, and valley height-fog tint for any hour in [0, 24).
struct TimeOfDay {
    /// Applies atmospheric lighting for `hourOfDay` (e.g. 6.0 = dawn, 12.0 = noon, 18.2 = sunset,
    /// 0.0 = starlit midnight) without overwriting shadow/post settings.
    static void apply(SceneLighting &lighting, double hourOfDay, double sunAzimuthTilt = 0.32,
                      bool autoEnableNightStars = true);
};

/// Optional Behavior that continuously advances a Scene's TimeOfDay.
class TimeOfDayController final : public Behavior {
  public:
    double hour = 17.5;           // Current hour in [0, 24)
    double hoursPerMinute = 1.5;  // Real-time progression rate (0 = paused)
    double azimuthTilt = 0.32;
    bool paused = false;

    TimeOfDayController() = default;
    explicit TimeOfDayController(double startHour, double rateHoursPerMin = 1.5)
        : hour(startHour), hoursPerMinute(rateHoursPerMin) {}

    void setHour(double h);
    void onStart() override;
    void onUpdate(double dt) override;
};
} // namespace sos
