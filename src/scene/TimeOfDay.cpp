#include "scene/TimeOfDay.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cmath>
namespace sos {
namespace {
Vec3 lerp3(Vec3 a, Vec3 b, double t) {
    const float ft = float(std::clamp(t, 0.0, 1.0));
    return a * (1.0f - ft) + b * ft;
}
} // namespace

void TimeOfDay::apply(SceneLighting &l, double hourOfDay, double sunAzimuthTilt,
                      bool autoEnableNightStars) {
    double h = std::fmod(hourOfDay, 24.0);
    if (h < 0.)
        h += 24.0;

    // 6:00 = sunrise (angle 0), 12:00 = zenith (pi/2), 18:00 = sunset (pi), 24:00 = nadir (3pi/2)
    double angle = (h - 6.0) * (pi / 12.0);
    double elev = std::sin(angle);
    double horiz = std::cos(angle);
    Vec3 sunDir = unit({horiz, elev, sunAzimuthTilt});
    l.sunDirection = sunDir;

    // Smooth day/twilight/night weights
    double dayW = smooth(-0.04, 0.30, elev);
    double goldenW = std::exp(-std::pow((elev - 0.06) / 0.14, 2.0));
    double nightW = 1.0 - smooth(-0.14, 0.08, elev);

    // Sun color & intensity (warm golden near horizon, crisp white at noon, gentle cool moonlight
    // fill via ambient at night)
    Vec3 noonSun{1.00, 0.96, 0.90};
    Vec3 goldenSun{1.00, 0.56, 0.24};
    l.sunColor = lerp3(noonSun, goldenSun, goldenW * 0.88);
    l.sunIntensity = float(std::max(0.0, dayW * 1.18 + goldenW * 0.25));

    // Sky horizon & zenith colors (keep bright enough for Renderer's daylightFactor)
    Vec3 dayHorizon{0.56, 0.68, 0.78};
    Vec3 goldenHorizon{0.96, 0.44, 0.20};
    Vec3 nightHorizon{0.18, 0.24, 0.42};

    Vec3 dayZenith{0.13, 0.32, 0.62};
    Vec3 goldenZenith{0.20, 0.22, 0.44};
    Vec3 nightZenith{0.05, 0.08, 0.18};

    l.horizonColor = lerp3(lerp3(nightHorizon, dayHorizon, dayW), goldenHorizon, goldenW * 0.85);
    l.zenithColor = lerp3(lerp3(nightZenith, dayZenith, dayW), goldenZenith, goldenW * 0.65);

    // Ambient & ground fill
    Vec3 dayAmb{0.26, 0.32, 0.40};
    Vec3 goldenAmb{0.34, 0.24, 0.24};
    Vec3 nightAmb{0.14, 0.18, 0.30};
    l.ambient = lerp3(lerp3(nightAmb, dayAmb, dayW), goldenAmb, goldenW * 0.70);

    Vec3 dayGround{0.11, 0.09, 0.075};
    Vec3 nightGround{0.05, 0.06, 0.10};
    l.groundFill = lerp3(nightGround, dayGround, dayW);

    // Matching height-fog tint
    Vec3 dayMist{0.62, 0.72, 0.80};
    Vec3 goldenMist{0.82, 0.48, 0.30};
    Vec3 nightMist{0.04, 0.06, 0.11};
    l.heightFogColor = lerp3(lerp3(nightMist, dayMist, dayW), goldenMist, goldenW * 0.80);
    if (autoEnableNightStars)
        l.nightStars = true;
    (void)nightW;
}

void TimeOfDayController::setHour(double h) {
    hour = std::fmod(h, 24.0);
    if (hour < 0.)
        hour += 24.0;
    if (hasOwner())
        TimeOfDay::apply(scene().lighting, hour, azimuthTilt);
}

void TimeOfDayController::onStart() { TimeOfDay::apply(scene().lighting, hour, azimuthTilt); }

void TimeOfDayController::onUpdate(double dt) {
    if (!paused && hoursPerMinute != 0.) {
        hour = std::fmod(hour + (hoursPerMinute / 60.0) * dt, 24.0);
        if (hour < 0.)
            hour += 24.0;
    }
    TimeOfDay::apply(scene().lighting, hour, azimuthTilt);
}
} // namespace sos
