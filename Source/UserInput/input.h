//-----------------------------------------------------------------------------
//           Name: input.h
//      Developer: Wolfire Games LLC
//    Modified By: Overgrowth Online (crxhvrd)
//    Description:
//        License: Read below
//-----------------------------------------------------------------------------
//
//   Copyright 2022 Wolfire Games LLC
//
//   Licensed under the Apache License, Version 2.0 (the "License");
//   you may not use this file except in compliance with the License.
//   You may obtain a copy of the License at
//
//       http://www.apache.org/licenses/LICENSE-2.0
//
//   Unless required by applicable law or agreed to in writing, software
//   distributed under the License is distributed on an "AS IS" BASIS,
//   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
//   See the License for the specific language governing permissions and
//   limitations under the License.
//
//-----------------------------------------------------------------------------
#pragma once

#include <UserInput/keyboard.h>
#include <UserInput/mouse.h>
#include <UserInput/joystick.h>
#include <UserInput/gamepad.h>

#include <Editors/editor_utilities.h>
#include <Internal/referencecounter.h>

#include <SDL_joystick.h>
#include <SDL_gamecontroller.h>
#include <SDL_haptic.h>
#include <SDL_events.h>

#include <vector>
#include <map>
#include <set>

class SceneGraph;
class Config;
struct SDL_Keysym;
class GameCursor;

typedef std::map<std::string, std::string> StrMap;
typedef std::map<std::string, StrMap> BindMap;  // Key binding map, e.g. bindings["gamepad"]["jump"] = "rightshoulder"

class Input {
   public:
    Input();
    void Initialize();
    void InitializeStringDescriptionMap();
    void Dispose();
    // take a control element and fill it based on the values we have.
    void ProcessController(int controller_id, float timestep);
    void UpdateKeyboardFocus();
    Keyboard& getKeyboard();
    Mouse& getMouse();
    bool GetGrabMouse();
    void SetGrabMouse(bool grab);
    void HandleEvent(const SDL_Event& event);
    void RequestQuit();
    bool WasQuitRequested();
    void SetInvertXMouseLook(bool val);
    void SetInvertYMouseLook(bool val);

    PlayerInput* GetController(int id);
    void ProcessControllers(float timestep);
    void SetUpForXPlayers(unsigned num_players);
    void SetFromConfig(const Config& config);
    float mouse_sensitivity() { return mouse_sensitivity_; }
    void SetMouseSensitivity(float val) { mouse_sensitivity_ = val; }
    void UpdateGamepadLookSensitivity();
    void UpdateGamepadDeadzone();
    void ClearQuitRequested();
    int PlayerOpenedMenu();
    // Overgrowth Online: the controller in use was pulled out or ran empty (once)
    bool TakeControllerLost();
    // Overgrowth Online: the player holds a controller now, not the mouse or the keyboard
    bool UsingController() const;
    bool UsingMenuPointer() const;
    static bool pretend_controller;  // (menus drawn without the game: Testing/script_check.cpp)
    int last_joystick = -1;
    // Overgrowth Online: something open in a menu script (a list, a question) closes with the back button itself
    int back_taken = 0;
    // Overgrowth Online: the buttons held now count for nothing until they are let go (a menu closed)
    void SwallowController();
    void UpgradeGamepadLayout();  // once, when the config is read
    std::set<std::string> swallowed;
    void AllowControllerInput(bool allow);

    int AllocateRemotePlayerInput();
    void FreeRemotePlayerInput(int id);
    // Pair by SDL instance, never enumeration order. Hot-plug alone adds no player.
    void BeginPairing();
    void CancelPairing();
    bool Pairing() const { return pairing_; }
    unsigned PartySize() const { return 1u + (unsigned)party_pads_.size(); }
    void TrimParty(unsigned seats);
    void ClearParty();

    bool IsKeyDown(const char* name);

    bool IsControllerConnected();

    bool live_updated;
    bool debug_keys;

    float last_controller_event_time;
    float last_mouse_event_time;
    float last_keyboard_event_time;

    bool ignore_mouse_frame;
    GameCursor* cursor;

    static Input* Instance() {
        static Input instance;
        return &instance;
    }

    StrMap key_string_description_map;
    struct JoystickStruct {
        JoystickStruct();
        SDL_Joystick* sdl_joystick;
        SDL_Haptic* sdl_haptic;
        std::vector<SDL_GameControllerButtonBind> gamepad_bind;
        Joystick joystick;
        int player_input;
        Gamepad::Pad pad;
    };
    typedef ReferenceCounter<JoystickStruct> RC_JoystickStruct;
    typedef std::map<int, RC_JoystickStruct> JoystickMap;

    void UseRawInput(bool val);

    void StartTextInput();
    void StopTextInput();

    std::string GetStringDescriptionForBinding(const std::string& type, const std::string& name);

    std::vector<std::string> GetAvailableBindingCategories();
    std::vector<std::string> GetAvailableBindings(const std::string& binding_category);
    std::set<std::string> GetAllAvailableBindings();
    std::string GetBindingValue(const std::string& binding_category, const std::string& binding);
    void SetBindingValue(std::string binding_category, std::string binding, std::string value);
    void SetKeyboardBindingValue(std::string binding_category, std::string binding, SDL_Scancode value);
    void SetMouseBindingValue(std::string binding_category, std::string binding, uint32_t button);
    void SetMouseBindingValue(std::string binding_category, std::string binding, std::string value);
    void SetControllerBindingValue(std::string binding_category, std::string binding, ControllerInput::Input input);

    JoystickMap& GetOpenJoysticks();

    std::vector<Keyboard::KeyboardPress> GetKeyboardInputs();
    std::vector<Mouse::MousePress> GetMouseInputs();
    std::vector<Joystick::JoystickPress> GetJoystickInputs(int player_index);

    // Automated tests (Testing/test_bridge): bindings held for controller 0,
    // applied on every step after the real devices. depth >= 0.5 behaves like
    // a key press; steps_left < 0 means until released.
    struct InjectedKey {
        float depth = 1.0f;
        int steps_left = -1;
    };
    std::map<std::string, InjectedKey> injected_keys_;
    float injected_look_[2] = {0.0f, 0.0f};  // added once, on the next step

   private:
    void ApplyInjectedInput(PlayerInput& control);
    void MouseMoved(const SDL_Event& event);
    bool controller_lost_ = false;
    bool pairing_ = false;
    bool pads_changed_ = false;
    int leader_pad_ = -1;
    std::vector<int> party_pads_;
    bool PairPad(int id);
    bool IsPartyPad(int id) const;
    // A press, not a release from the previous device, hands over a menu.
    // Keep the old event timestamps for scripts, even on a timestamp tie.
    enum class MenuDevice { Pointer,
                            Keyboard,
                            Pad };
    MenuDevice menu_device_ = MenuDevice::Pointer;
    float mouse_moved_ = 0.0f;
    uint32_t mouse_moved_at_ = 0;

    unsigned num_players_;
    BindMap bindings_;
    std::vector<PlayerInput> player_inputs_;
    bool quit_requested_;
    JoystickMap open_joysticks_;
    Keyboard keyboard_;
    Mouse mouse_;

    bool allow_controller_input_;
    bool use_controller_input_;

    bool in_focus_;
    bool grab_mouse_;
    bool grab_requested_ = false;
    bool invert_x_mouse_look_;
    bool invert_y_mouse_look_;
    bool invert_y_gamepad_look_ = false;
    float mouse_sensitivity_;

    bool use_raw_input;
    uint32_t joystick_sequence_id;

    void HandleMouseButtonDown(int the_button, int clicks);
    void HandleMouseButtonUp(int the_button);
    void ProcessBindings();
    void OpenJoystick(int which);
    void CloseJoystick(int instance_id);
};

void UIShowCursor(bool show);
