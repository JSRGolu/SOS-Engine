#include "input/InputHandler.hpp"
namespace sos {
void InputHandler::capture(bool value) {
    if (grabbed == value) return;
    keys.clear();
    grabbed = value;
    window.setMouseCursorVisible(!value);
    window.setMouseCursorGrabbed(value);
    mouse.capture(value);
}
bool InputHandler::poll(CommandReceiver &receiver, SeedEditor &editor, const Seeds &seeds) {
    using K = sf::Keyboard;
    sf::Event event{};
    while (window.pollEvent(event)) {
        if (event.type == sf::Event::Closed) {
            return false;
        }
        if (event.type == sf::Event::LostFocus) {
            capture(false);
            continue;
        }
        if (event.type == sf::Event::KeyPressed && event.key.code == K::Tab) {
            capture(false);
            editor.toggle();
            continue;
        }
        if (editor.open()) {
            auto draft = seeds;
            if (editor.edit(event, draft)) {
                receiver.applySeeds(draft);
            }
            continue;
        }
        if (event.type == sf::Event::MouseButtonPressed &&
            event.mouseButton.button == sf::Mouse::Left) {
            capture(true);
        }
        if (grabbed && (event.type == sf::Event::KeyPressed || event.type == sf::Event::KeyReleased)) {
            keys.set(event.key.scancode, event.type == sf::Event::KeyPressed);
        }
        if (event.type != sf::Event::KeyPressed) {
            continue;
        }
        switch (event.key.code) {
        case K::Escape:
            capture(false);
            break;
        case K::Space:
            if (grabbed) {
                JumpCommand{}.execute(receiver);
            }
            break;
        case K::F:
            ToggleFlyCommand{}.execute(receiver);
            break;
        case K::T:
            CycleEpochCommand{}.execute(receiver);
            break;
        case K::B:
            SpawnBodyCommand{}.execute(receiver);
            break;
        case K::R:
            RegenerateSeedsCommand{}.execute(receiver);
            break;
        case K::G:
            ToggleWireCommand{}.execute(receiver);
            break;
        default:
            break;
        }
    }
    Movement m;
    if (grabbed && window.hasFocus()) {
        const auto delta = mouse.consume();
        if (delta.x || delta.y) {
            LookCommand(delta.x, delta.y).execute(receiver);
        }
        m = keys.sample();
    }
    MoveCommand(m).execute(receiver);
    return true;
}
} // namespace sos
