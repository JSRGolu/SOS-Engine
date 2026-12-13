#include "render/SeedEditor.hpp"
#include <charconv>
#include <cctype>
namespace sos {
void SeedEditor::toggle() {
    visible = !visible;
    draft.clear();
}
bool SeedEditor::edit(const sf::Event &e, Seeds &seeds) {
    if (e.type == sf::Event::TextEntered && e.text.unicode < 128 && draft.size() < 16) {
        auto ch = static_cast<unsigned char>(e.text.unicode);
        if (std::isxdigit(ch)) {
            draft.push_back(static_cast<char>(std::toupper(ch)));
        }
    }
    if (e.type != sf::Event::KeyPressed) {
        return false;
    }
    switch (e.key.code) {
    case sf::Keyboard::Escape:
        toggle();
        break;
    case sf::Keyboard::Up:
        selection = (selection + 5) % 6;
        draft.clear();
        break;
    case sf::Keyboard::Down:
        selection = (selection + 1) % 6;
        draft.clear();
        break;
    case sf::Keyboard::BackSpace:
        if (!draft.empty()) {
            draft.pop_back();
        }
        break;
    case sf::Keyboard::Enter: {
        if (draft.empty()) {
            break;
        }
        Seed value = 0;
        auto result = std::from_chars(draft.data(), draft.data() + draft.size(), value, 16);
        if (result.ec != std::errc{}) {
            break;
        }
        auto &target = selection ? seeds.algorithm[selection - 1] : seeds.world;
        bool changed = target != value;
        target = value;
        draft.clear();
        return changed;
    }
    default:
        break;
    }
    return false;
}
} // namespace sos
