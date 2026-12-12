// AIVerse InputFlow — game-independent, action-driven input for native C++ games.
//
// Canonical public header and namespace for the successor to Enhanced Input.
// Old includes, namespaces and InputSystem remain compatible.
// This is presentation-only; deterministic ECS receives validated Commands.
#pragma once

#include "EnhancedInputCore.h"
#include "VoiceInput.h"
#include "XrInput.h"

namespace aiverse::lib::gameplay::inputflow {
using enhanced::Action;
using enhanced::ActionEvent;
using enhanced::ActionState;
using enhanced::BindingConflict;
using enhanced::Control;
using enhanced::Device;
using enhanced::InputFlow;
using enhanced::InputSystem;  // compatibility name
using enhanced::Mapping;
using enhanced::MappingContext;
using enhanced::Modifier;
using enhanced::ModifierKind;
using enhanced::Phase;
using enhanced::RebindPolicy;
using enhanced::Trigger;
using enhanced::TriggerKind;
using enhanced::Value;
using enhanced::ValueType;
using enhanced::applyModifiers;
using enhanced::VoiceCommand;
using enhanced::VoiceGrammar;
using enhanced::VoiceInput;
using enhanced::VoiceMatch;
using enhanced::VoiceStatus;
using enhanced::normalizeSpeech;
using enhanced::XrAxis;
using enhanced::XrButton;
using enhanced::XrControllerSample;
using enhanced::XrFrame;
using enhanced::XrGestureConfig;
using enhanced::XrGestureState;
using enhanced::XrHand;
using enhanced::XrHandJoint;
using enhanced::XrHandSkeleton;
using enhanced::XrInput;
using enhanced::XrInputOptions;
using enhanced::XrJoint;
using enhanced::XrPose;
using enhanced::XrQuat;
using enhanced::XrVec3;
using enhanced::evaluateHandGestures;
using enhanced::kXrAxisNames;
using enhanced::kXrButtonNames;
using enhanced::xrAxis;
using enhanced::xrButton;
using enhanced::xrDistance;
using enhanced::xrRotate;

// More descriptive type names for newly generated game and tool code.
using InputAction = enhanced::Action;
using InputContext = enhanced::MappingContext;
using InputValue = enhanced::Value;
using InputActionEvent = enhanced::ActionEvent;
using InputActionState = enhanced::ActionState;
} // namespace aiverse::lib::gameplay::inputflow
