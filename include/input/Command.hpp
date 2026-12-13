#pragma once
#include "core/SeedRouter.hpp"
namespace sos {
struct Movement {
    double forward = 0, right = 0, vertical = 0;
    bool sprint = false;
};
/// A receiver can be a live engine, a replay harness or a headless test.
struct CommandReceiver {
    virtual ~CommandReceiver() = default;
    virtual void move(Movement) = 0;
    virtual void look(double, double) = 0;
    virtual void jump() = 0;
    virtual void toggleFly() = 0;
    virtual void regenerateSeeds() = 0;
    virtual void cycleEpoch() = 0;
    virtual void spawnBody() = 0;
    virtual void toggleWire() = 0;
    virtual void applySeeds(Seeds) = 0;
};
struct Command {
    virtual ~Command() = default;
    virtual void execute(CommandReceiver &) const = 0;
};
struct MoveCommand final : Command {
    Movement input;
    explicit MoveCommand(Movement value) : input(value) {}
    void execute(CommandReceiver &r) const override {
        r.move(input);
    }
};
struct LookCommand final : Command {
    double x, y;
    LookCommand(double dx, double dy) : x(dx), y(dy) {}
    void execute(CommandReceiver &r) const override {
        r.look(x, y);
    }
};
template <auto method> struct ActionCommand final : Command {
    void execute(CommandReceiver &receiver) const override {
        (receiver.*method)();
    }
};
using JumpCommand = ActionCommand<&CommandReceiver::jump>;
using ToggleFlyCommand = ActionCommand<&CommandReceiver::toggleFly>;
using RegenerateSeedsCommand = ActionCommand<&CommandReceiver::regenerateSeeds>;
using CycleEpochCommand = ActionCommand<&CommandReceiver::cycleEpoch>;
using SpawnBodyCommand = ActionCommand<&CommandReceiver::spawnBody>;
using ToggleWireCommand = ActionCommand<&CommandReceiver::toggleWire>;
} // namespace sos
