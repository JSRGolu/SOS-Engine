#include "editor/EditorState.hpp"
#include "mesh/PrimitiveFactory.hpp"

namespace sos::editor {

void EditorScene::build() { buildDefault(); }

void EditorScene::buildBlank() {
    clear();
    lighting = SceneLighting{};
    lighting.sunDirection = unit({-.55, .82, .38});
    lighting.sunIntensity = 1.05f;
    lighting.cloudCoverage = 0.22f;
    lighting.post.toneMap = ToneMap::AgX;
    lighting.post.exposure = 1.0f;
    lighting.post.bloom = true;
    lighting.post.bloomIntensity = 0.14f;
    lighting.post.ambientOcclusion = true;

    rig = CameraRig{};
    rig.mode = CameraMode::ThirdPerson;
    rig.camera.position = {0.0, 4.5, 9.5};
    rig.camera.yaw = 0.0;
    rig.camera.pitch = -0.35;
    rig.projection = Projection::perspective(Projection::focalFromFovDegrees(60.0), 0.08, 1000.0);
    rig.resetFollowState();
}

void EditorScene::buildDefault() {
    buildBlank();

    auto ground = spawn("Ground", {0.0, -0.1, 0.0});
    ground.transform().scale = {24.0, 1.0, 24.0};
    MeshComponent gm;
    gm.asset = PrimitiveFactory::createPlane();
    gm.sourceTag = "plane";
    auto groundMat = MaterialAsset::stone({.42, .45, .49});
    groundMat->uvScale = 12.0f;
    gm.material = std::move(groundMat);
    ground.emplace<MeshComponent>(std::move(gm));
    ground.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {12.0, 0.1, 12.0}, 0.5, 0.0,
                                                      false, PhysicsLayer::World, PhysicsLayer::All});

    auto hero = spawn("Hero Cube", {0.0, 1.8, 0.0});
    MeshComponent hm;
    hm.asset = PrimitiveFactory::createCube();
    hm.sourceTag = "cube";
    hm.material = MaterialAsset::metal({.92, .56, .28}, 0.24f);
    hero.emplace<MeshComponent>(std::move(hm));
    hero.emplace<ColliderComponent>(ColliderComponent{Shape::Box, {.5, .5, .5}, 0.5, 0.0, false,
                                                    PhysicsLayer::Default, PhysicsLayer::All});
    hero.emplace<RigidBodyComponent>(RigidBodyComponent{{}, 1.0, 1.0, 0.55, 0.25, false});

    auto orb = spawn("Glass Sphere", {2.6, 0.7, -1.2});
    orb.transform().scale = {0.8, 0.8, 0.8};
    MeshComponent om;
    om.asset = PrimitiveFactory::createSphere();
    om.sourceTag = "sphere";
    om.material = MaterialAsset::glass({.58, .86, .98}, 0.34f, 0.06f);
    orb.emplace<MeshComponent>(std::move(om));

    auto lamp = spawn("Warm Lamp", {-2.4, 2.5, 1.8});
    lamp.emplace<PointLightComponent>(PointLightComponent{{1.0, 0.78, 0.45}, 3.6f, 12.0f});
}

UiTheme EditorState::resolvedTheme() const {
    UiTheme th;
    switch (themePreset) {
    case ThemePreset::Light: th = UiTheme::light(); break;
    case ThemePreset::Minimal: th = UiTheme::minimal(); break;
    case ThemePreset::HighContrast: th = UiTheme::highContrast(); break;
    case ThemePreset::DarkGlass:
    default: th = UiTheme::darkGlass(); break;
    }
    if (uiFont)
        th.font = uiFont;
    return th;
}

void EditorState::applyLookPreset(SceneLighting &lighting, int presetIdx) {
    if (presetIdx == 1) {
        lighting.post = PostSettings::stylizedArcade();
        lighting.sunIntensity = 1.25f;
        lighting.shadowCascades = 2;
        lighting.contactShadows = false;
    } else if (presetIdx == 2) {
        lighting.post = PostSettings::realisticCinema();
        lighting.sunIntensity = 1.15f;
        lighting.shadowCascades = 4;
        lighting.contactShadows = true;
    } else {
        lighting.post = PostSettings::neutral();
        lighting.sunIntensity = 1.05f;
        lighting.shadowCascades = 4;
        lighting.contactShadows = true;
    }
}

} // namespace sos::editor
