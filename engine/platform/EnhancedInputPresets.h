// Built-in, editable Enhanced Input examples. Do not duplicate the default key layout in clients.
// Use this as a starting project asset; gameplay rules remain in Commands/ECS systems.
#pragma once
#include "EnhancedInputConfig.h"
#include "input/InputFlowCore.h"
#include <cstdint>
#include <utility>

namespace aiverse::platform::enhanced_presets {
namespace ei = aiverse::lib::gameplay::inputflow;
namespace ecfg = aiverse::platform::enhanced_config;

inline ecfg::Asset characterReference() {
    ecfg::Asset result;
        using namespace ei;
        using K=platform::Key;
        auto key=[](K k){return Control{Device::Keyboard,int(k)};};
        auto pad=[](platform::PadButton b){return Control{Device::GamepadButton,int(b)};};
        auto axis=[](platform::PadAxis a){return Control{Device::GamepadAxis,int(a)};};
        auto define=[&](const char* name,ValueType type=ValueType::Boolean) {
            result.actions.push_back({name,type});
        };
        define("Move",ValueType::Axis2D);
        define("Look",ValueType::Axis2D);
        define("LookStick",ValueType::Axis2D);
        for(const char* name : {"Fire","Aim","Jump","Sprint","Crouch","Reload","Melee","Block",
                                 "LockOn","Prone","ShowInventory","Frag","Smoke","Flash","Heal",
                                 "Interact","Drop","Plant","Vault","Buy","Weapon1","Weapon2",
                                 "Weapon3","Weapon4","Attach1","Attach2","Attach3","Dash","Grapple","Glide"}) define(name);
        MappingContext fpsContext{"Character"};
        fpsContext.bind("Move",key(K::W),{Modifier::swapXY()});
        fpsContext.bind("Move",key(K::S),{Modifier::swapXY(),Modifier::negate()});
        fpsContext.bind("Move",key(K::A),{Modifier::negate()});
        fpsContext.bind("Move",key(K::D));
        fpsContext.bind("Move",axis(platform::PadAxis::LX),{Modifier::deadZone(0.13f)});
        fpsContext.bind("Move",axis(platform::PadAxis::LY),{Modifier::deadZone(0.13f),Modifier::swapXY(),Modifier::negate()});
        fpsContext.bind("Look",{Device::MouseAxis,0});
        fpsContext.bind("Look",{Device::MouseAxis,1},{Modifier::swapXY()});
        fpsContext.bind("LookStick",axis(platform::PadAxis::RX),{Modifier::deadZone(0.13f)});
        fpsContext.bind("LookStick",axis(platform::PadAxis::RY),{Modifier::deadZone(0.13f),Modifier::swapXY()});
        fpsContext.bind("Fire",{Device::MouseButton,0});
        fpsContext.bind("Fire",axis(platform::PadAxis::RT),{Modifier::deadZone(0.1f)});
        fpsContext.bind("Aim",{Device::MouseButton,1});
        fpsContext.bind("Aim",axis(platform::PadAxis::LT),{Modifier::deadZone(0.1f)});
        fpsContext.bind("Jump",key(K::Space),{},{Trigger::pressed()});
        fpsContext.bind("Jump",pad(platform::PadButton::A),{},{Trigger::pressed()});
        fpsContext.bind("Sprint",key(K::LeftShift));
        fpsContext.bind("Sprint",pad(platform::PadButton::LStick));
        fpsContext.bind("Crouch",key(K::LeftCtrl));
        fpsContext.bind("Crouch",pad(platform::PadButton::B));
        fpsContext.bind("Reload",key(K::R));
        fpsContext.bind("Reload",pad(platform::PadButton::X));
        fpsContext.bind("Melee",key(K::Z));
        fpsContext.bind("Block",key(K::LeftAlt));
        fpsContext.bind("LockOn",key(K::T));
        fpsContext.bind("ShowInventory",key(K::Tab));
        const std::pair<const char*,K> oneShots[]={
            {"Prone",K::V},{"Frag",K::G},{"Smoke",K::X},{"Flash",K::C},{"Heal",K::H},
            {"Interact",K::E},{"Drop",K::Q},{"Plant",K::P},{"Vault",K::F},{"Buy",K::B},
            {"Weapon1",K::Num1},{"Weapon2",K::Num2},{"Weapon3",K::Num3},{"Weapon4",K::Num4},
            {"Attach1",K::F1},{"Attach2",K::F2},{"Attach3",K::F3}
        };
        for(const auto& [name,button]:oneShots)
            fpsContext.bind(name,key(button),{},{Trigger::pressed()});
        fpsContext.bind("Interact",pad(platform::PadButton::Y),{},{Trigger::pressed()});
        // Locomotion modes (rules `locomotion`): held buttons, the simulation takes the edges.
        fpsContext.bind("Dash",key(K::K));
        fpsContext.bind("Dash",pad(platform::PadButton::RB));
        fpsContext.bind("Grapple",pad(platform::PadButton::LB));
        fpsContext.bind("Glide",key(K::Space));
        fpsContext.bind("Glide",pad(platform::PadButton::A));
        fpsContext.bind("Grapple",{Device::MouseButton,2});
        fpsContext.bind("Grapple",key(K::J));
        std::uint64_t id=1;
        for(auto& mapping:fpsContext.mappings) mapping.id=id++;
        result.contexts.push_back({std::move(fpsContext),0,true});
    return result;
}

inline ecfg::Asset unitsReference() {
    ecfg::Asset result;
    for(const char* action: {"AttackMove","Patrol","Repair","Reclaim","Stop","Hold","FocusCamera","Move"})
        result.actions.push_back({action,ei::ValueType::Boolean});
    ei::MappingContext gameplay{"Units.Gameplay"};
    const auto bind=[&](const char* action,Key key) {
        gameplay.bind(action,{ei::Device::Keyboard,int(key)},{},{ei::Trigger::pressed()});
    };
    bind("AttackMove",Key::A);
    bind("Patrol",Key::P);
    bind("Repair",Key::R);
    bind("Reclaim",Key::E);
    bind("Stop",Key::S);
    bind("Hold",Key::H);
    bind("FocusCamera",Key::Space);
    bind("Move",Key::M);
    std::uint64_t id=1;
    for(auto& mapping:gameplay.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(gameplay),0,true});
    // Keep published Units.Gameplay mapping IDs unchanged. Non-consuming camera
    // bindings live in their own higher-ordered context so A/P/R/E/S/H hotkeys
    // still fire, while WASD/arrows can be rebound independently.
    result.actions.push_back({"CameraPan",ei::ValueType::Axis2D});
    result.actions.push_back({"IdleCameraPan",ei::ValueType::Axis2D});
    ei::MappingContext camera{"Units.Camera"};
    const auto cameraBind=[&](const char* action,Key key,
                              std::vector<ei::Modifier> mods={}) {
        camera.bind(action,{ei::Device::Keyboard,int(key)},std::move(mods),{},false);
    };
    cameraBind("CameraPan",Key::Up,{ei::Modifier::swapXY()});
    cameraBind("CameraPan",Key::Down,{ei::Modifier::swapXY(),ei::Modifier::negate()});
    cameraBind("CameraPan",Key::Left,{ei::Modifier::negate()});
    cameraBind("CameraPan",Key::Right);
    cameraBind("IdleCameraPan",Key::W,{ei::Modifier::swapXY()});
    cameraBind("IdleCameraPan",Key::S,{ei::Modifier::swapXY(),ei::Modifier::negate()});
    cameraBind("IdleCameraPan",Key::A,{ei::Modifier::negate()});
    cameraBind("IdleCameraPan",Key::D);
    id=1;
    for(auto& mapping:camera.mappings)mapping.id=id++;
    result.contexts.push_back({std::move(camera),0,true});
    result.actions.push_back({"Select",ei::ValueType::Boolean});
    result.actions.push_back({"Command",ei::ValueType::Boolean});
    result.actions.push_back({"CameraZoom",ei::ValueType::Axis1D});
    ei::MappingContext pointer{"Units.Pointer"};
    pointer.bind("Select",{ei::Device::MouseButton,0},{},{ei::Trigger::pressed()},false);
    pointer.bind("Command",{ei::Device::MouseButton,1},{},{ei::Trigger::pressed()},false);
    pointer.bind("CameraZoom",{ei::Device::MouseWheel,1},{},{},false);
    result.actions.push_back({"CameraDragHold",ei::ValueType::Boolean});
    result.actions.push_back({"CameraDrag",ei::ValueType::Axis2D});
    pointer.bind("CameraDragHold",{ei::Device::MouseButton,2},{},{},false);
    pointer.bind("CameraDrag",{ei::Device::MouseAxis,0},{},{ei::Trigger::chord("CameraDragHold")},false);
    pointer.bind("CameraDrag",{ei::Device::MouseAxis,1},{ei::Modifier::swapXY()},
                 {ei::Trigger::chord("CameraDragHold")},false);
    id=1;
    for(auto& mapping:pointer.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(pointer),0,true});

    // Disabled in regular unit control. The client enables this context only for
    // top-down possession, keeping every existing mapping ID stable.
    result.actions.push_back({"TopDownMove",ei::ValueType::Axis2D});
    result.actions.push_back({"TopDownFire",ei::ValueType::Boolean});
    result.actions.push_back({"TopDownAim",ei::ValueType::Boolean});
    result.actions.push_back({"TopDownEnter",ei::ValueType::Boolean});
    result.actions.push_back({"TopDownWeaponNext",ei::ValueType::Boolean});
    result.actions.push_back({"TopDownWeaponPrev",ei::ValueType::Boolean});
    for(int slot=1;slot<=9;++slot)
        result.actions.push_back({"TopDownWeapon"+std::to_string(slot),ei::ValueType::Boolean});
    // camera orbit around the hero (game.json directControl.camera.orbit): mouse x while the hold button is down
    result.actions.push_back({"CameraOrbitHold",ei::ValueType::Boolean});
    result.actions.push_back({"CameraOrbit",ei::ValueType::Axis1D});
    result.actions.push_back({"CameraTilt",ei::ValueType::Axis1D});
    ei::MappingContext topdown{"Units.DirectControl"};
    const auto move=[&](Key key,std::vector<ei::Modifier> mods) {
        topdown.bind("TopDownMove",{ei::Device::Keyboard,int(key)},std::move(mods),{},false);
    };
    for(const auto key:{Key::W,Key::Up})move(key,{ei::Modifier::swapXY()});
    for(const auto key:{Key::S,Key::Down})move(key,{ei::Modifier::swapXY(),ei::Modifier::negate()});
    for(const auto key:{Key::A,Key::Left})move(key,{ei::Modifier::negate()});
    for(const auto key:{Key::D,Key::Right})move(key,{});
    topdown.bind("TopDownFire",{ei::Device::Keyboard,int(Key::Space)},{},{},false);
    topdown.bind("TopDownFire",{ei::Device::MouseButton,1},{},{},false);
    topdown.bind("TopDownAim",{ei::Device::MouseButton,0},{},{},false);
    for(const auto key:{Key::F,Key::Enter})
        topdown.bind("TopDownEnter",{ei::Device::Keyboard,int(key)},{},
                     {ei::Trigger::pressed()},false);
    for(const auto key:{Key::X,Key::Tab})
        topdown.bind("TopDownWeaponNext",{ei::Device::Keyboard,int(key)},{},
                     {ei::Trigger::pressed()},false);
    topdown.bind("TopDownWeaponPrev",{ei::Device::Keyboard,int(Key::Z)},{},
                 {ei::Trigger::pressed()},false);
    for(int slot=1;slot<=9;++slot)
        topdown.bind("TopDownWeapon"+std::to_string(slot),
                     {ei::Device::Keyboard,int(Key::Num1)+slot-1},{},
                     {ei::Trigger::pressed()},false);
    // appended after the existing mappings: their ids stay stable for saved rebinding profiles
    topdown.bind("CameraOrbitHold",{ei::Device::MouseButton,2},{},{},false);
    topdown.bind("CameraOrbit",{ei::Device::MouseAxis,0},{},{ei::Trigger::chord("CameraOrbitHold")},false);
    topdown.bind("CameraTilt",{ei::Device::MouseAxis,1},{},{ei::Trigger::chord("CameraOrbitHold")},false);
    result.actions.push_back({"DirectControlInteract",ei::ValueType::Boolean});
    topdown.bind("DirectControlInteract",{ei::Device::Keyboard,int(Key::E)},{},{ei::Trigger::pressed()},false);
    for (int slot=1;slot<=9;++slot) {
        const auto choice="DirectControlChoice"+std::to_string(slot);
        result.actions.push_back({choice,ei::ValueType::Boolean});
        topdown.bind(choice,{ei::Device::Keyboard,int(Key::Num1)+slot-1},{},{ei::Trigger::pressed()},false);
    }
    id=1;
    for(auto& mapping:topdown.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(topdown),100,false});

    // Gesture signals are independent of touch picking and world coordinates.
    // Native clients still own their camera projection and target transforms.
    result.actions.push_back({"CameraTouchDrag",ei::ValueType::Axis2D});
    result.actions.push_back({"CameraTouchPan",ei::ValueType::Axis2D});
    result.actions.push_back({"CameraPinch",ei::ValueType::Axis1D});
    result.actions.push_back({"CameraTwist",ei::ValueType::Axis1D});
    ei::MappingContext gestures{"Units.Gestures"};
    gestures.bind("CameraTouchDrag",{ei::Device::Touch,1,0},{},{},false);
    gestures.bind("CameraTouchDrag",{ei::Device::Touch,2,0},
                  {ei::Modifier::swapXY()},{},false);
    gestures.bind("CameraTouchPan",{ei::Device::Touch,4,0},{},{},false);
    gestures.bind("CameraTouchPan",{ei::Device::Touch,5,0},
                  {ei::Modifier::swapXY()},{},false);
    gestures.bind("CameraPinch",{ei::Device::Touch,3,0},{},{},false);
    gestures.bind("CameraTwist",{ei::Device::Touch,6,0},{},{},false);
    id=1;
    for(auto& mapping:gestures.mappings)mapping.id=id++;
    result.contexts.push_back({std::move(gestures),0,true});

    // The orbital camera and directly controlled hero need distinct contexts,
    // not game-dependent branches in the Enhanced Input core.
    result.actions.push_back({"PlanetRotate",ei::ValueType::Axis1D});
    result.actions.push_back({"PlanetPitch",ei::ValueType::Axis1D});
    result.actions.push_back({"PlanetNextBody",ei::ValueType::Boolean});
    ei::MappingContext planet{"Units.Planet"};
    planet.bind("PlanetRotate",{ei::Device::Keyboard,int(Key::Q)},{},{},false);
    planet.bind("PlanetRotate",{ei::Device::Keyboard,int(Key::E)},
                {ei::Modifier::negate()},{},false);
    planet.bind("PlanetPitch",{ei::Device::Keyboard,int(Key::PageUp)},{},{},false);
    planet.bind("PlanetPitch",{ei::Device::Keyboard,int(Key::PageDown)},
                {ei::Modifier::negate()},{},false);
    planet.bind("PlanetNextBody",{ei::Device::Keyboard,int(Key::Tab)},{},
                {ei::Trigger::pressed()},false);
    id=1;
    for(auto& mapping:planet.mappings)mapping.id=id++;
    result.contexts.push_back({std::move(planet),80,false});

    result.actions.push_back({"PossessedMove",ei::ValueType::Axis2D});
    result.actions.push_back({"PossessedFire",ei::ValueType::Boolean});
    result.actions.push_back({"PossessedWalk",ei::ValueType::Boolean});
    ei::MappingContext possessed{"Units.Possession"};
    const auto steer=[&](Key key,std::vector<ei::Modifier> modifiers) {
        possessed.bind("PossessedMove",{ei::Device::Keyboard,int(key)},
                       std::move(modifiers),{},false);
    };
    for(const auto key:{Key::W,Key::Up})steer(key,{ei::Modifier::swapXY()});
    for(const auto key:{Key::S,Key::Down})
        steer(key,{ei::Modifier::swapXY(),ei::Modifier::negate()});
    for(const auto key:{Key::A,Key::Left})steer(key,{ei::Modifier::negate()});
    for(const auto key:{Key::D,Key::Right})steer(key,{});
    possessed.bind("PossessedFire",{ei::Device::MouseButton,0},{},{},false);
    possessed.bind("PossessedWalk",{ei::Device::MouseButton,1},{},{},false);
    result.actions.push_back({"PossessedCrouch",ei::ValueType::Boolean});
    for (const auto key:{Key::LeftCtrl,Key::RightCtrl})
        possessed.bind("PossessedCrouch",{ei::Device::Keyboard,int(key)},{},{},false);
    result.actions.push_back({"PossessedLook",ei::ValueType::Axis2D});
    possessed.bind("PossessedLook",{ei::Device::MouseAxis,0},{},{},false);
    possessed.bind("PossessedLook",{ei::Device::MouseAxis,1},{ei::Modifier::swapXY()},{},false);
    id=1;
    for(auto& mapping:possessed.mappings)mapping.id=id++;
    result.contexts.push_back({std::move(possessed),100,false});
    return result;
}
// XR reference layout (InputFlow Stage 68): controller and bare-hand bindings share the same actions. Pinch and
// grab come from tracked hands or from trigger/grip, so every binding works with both.
inline ecfg::Asset xrReference() {
    ecfg::Asset result;
    using namespace ei;
    const auto button=[](XrButton b,XrHand h){return xrButton(b,h);};
    const auto axis=[](XrAxis a,XrHand h){return xrAxis(a,h);};
    constexpr XrHand L=XrHand::Left, R=XrHand::Right;
    result.actions.push_back({"Move",ValueType::Axis2D});
    result.actions.push_back({"Turn",ValueType::Axis1D});
    result.actions.push_back({"TeleportAim",ValueType::Boolean});
    MappingContext locomotion{"XR.Locomotion"};
    locomotion.bind("Move",axis(XrAxis::ThumbstickX,L),{Modifier::deadZone(0.15f)});
    locomotion.bind("Move",axis(XrAxis::ThumbstickY,L),{Modifier::deadZone(0.15f),Modifier::swapXY()});
    locomotion.bind("Turn",axis(XrAxis::ThumbstickX,R),{Modifier::deadZone(0.5f)});
    locomotion.bind("TeleportAim",axis(XrAxis::ThumbstickY,R),{Modifier::deadZone(0.6f)});
    locomotion.bind("TeleportAim",button(XrButton::Point,R));
    std::uint64_t id=1;
    for(auto& mapping:locomotion.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(locomotion),0,true});

    for(const char* name : {"GrabLeft","GrabRight","UseLeft","UseRight","Menu","PrimaryRight","SecondaryRight","PrimaryLeft","SecondaryLeft"})
        result.actions.push_back({name,ValueType::Boolean});
    result.actions.push_back({"UseLeftAmount",ValueType::Axis1D});
    result.actions.push_back({"UseRightAmount",ValueType::Axis1D});
    MappingContext interaction{"XR.Interaction"};
    interaction.bind("GrabLeft",button(XrButton::Grab,L));
    interaction.bind("GrabRight",button(XrButton::Grab,R));
    interaction.bind("UseLeft",button(XrButton::Trigger,L),{},{Trigger::pressed()});
    interaction.bind("UseRight",button(XrButton::Trigger,R),{},{Trigger::pressed()});
    interaction.bind("UseLeftAmount",axis(XrAxis::Trigger,L),{},{},false);
    interaction.bind("UseRightAmount",axis(XrAxis::Trigger,R),{},{},false);
    interaction.bind("Menu",button(XrButton::Menu,L),{},{Trigger::pressed()});
    interaction.bind("PrimaryRight",button(XrButton::Primary,R),{},{Trigger::pressed()});
    interaction.bind("SecondaryRight",button(XrButton::Secondary,R),{},{Trigger::pressed()});
    interaction.bind("PrimaryLeft",button(XrButton::Primary,L),{},{Trigger::pressed()});
    interaction.bind("SecondaryLeft",button(XrButton::Secondary,L),{},{Trigger::pressed()});
    id=1;
    for(auto& mapping:interaction.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(interaction),0,true});

    // In-world UI: higher priority while a panel is pointed at; non-consuming pinch keeps grab/use readable.
    result.actions.push_back({"UiSelectLeft",ValueType::Boolean});
    result.actions.push_back({"UiSelectRight",ValueType::Boolean});
    MappingContext ui{"XR.UI"};
    ui.bind("UiSelectLeft",button(XrButton::Pinch,L),{},{},false);
    ui.bind("UiSelectRight",button(XrButton::Pinch,R),{},{},false);
    id=1;
    for(auto& mapping:ui.mappings) mapping.id=id++;
    result.contexts.push_back({std::move(ui),10,false});
    return result;
}

} // namespace aiverse::platform::enhanced_presets
