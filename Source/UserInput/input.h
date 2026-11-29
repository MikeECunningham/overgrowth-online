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

#include <array>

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
    // Logical local player indices remain stable even when remote inputs occupy
    // physical slots in the same input table.
    void SetUpForXPlayers(unsigned num_players, bool preserve_remote = false);
    int GetLocalPlayerInputID(unsigned local_index) const;
    int LocalPlayerIndexForInputID(int input_id) const;
    void BindLocalJoystick(int instance_id, int local_index);
    void BindLocalKeyboard(int local_index);
    int LocalKeyboardPlayerIndex() const { return keyboard_local_player_; }
    void RemoveLocalPlayerInput(unsigned local_index);
    enum class MenuInputSource { Mouse, Keyboard, Controller };
    void RecordMenuPointerOrKey(const SDL_Event& event);
    MenuInputSource GetMenuInputSource(int input_id) const;
    uint64_t GetMenuInputSerial(int input_id) const;
    void RecordKeyboardJoinEvent(const SDL_Event& event);
    bool KeyboardJoinPressed();
    std::set<int> TakeControllerJoinPresses() { std::set<int> presses; presses.swap(controller_join_presses_); return presses; }
    void SetKeyboardMenuNavigationShared(bool shared) { keyboard_menu_shared_ = shared; }
    unsigned GetNumLocalPlayers() const { return num_players_; }
    void SetFromConfig(const Config& config);
    float mouse_sensitivity() { return mouse_sensitivity_; }
    void SetMouseSensitivity(float val) { mouse_sensitivity_ = val; }
    void UpdateGamepadLookSensitivity();
    void UpdateGamepadDeadzone();
    void ClearQuitRequested();
    int PlayerOpenedMenu();
    void AllowControllerInput(bool allow);

    int AllocateRemotePlayerInput();

    bool IsKeyDown(const char* name, uint32_t filter = KIMF_PLAYING);
    bool HasKeyboardBinding(SDL_Scancode code, bool debug_bindings_active) const;

    bool IsControllerConnected();

    bool live_updated;
    bool debug_keys;

    float last_controller_event_time;
    float last_mouse_event_time;
    float last_keyboard_event_time;
    int LastControllerButtonInstance() const { return last_controller_button_instance_; }
    float LastControllerButtonTime() const { return last_controller_button_time_; }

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

    // Automated tests (Testing/test_bridge): bindings held for one controller,
    // applied on every step after the real devices. depth >= 0.5 behaves like
    // a key press; steps_left < 0 means until released.
    struct InjectedKey {
        float depth = 1.0f;
        int steps_left = -1;
    };
    std::map<std::string, InjectedKey> injected_keys_;
    float injected_look_[2] = {0.0f, 0.0f};  // added once, on the next step
    std::map<std::string, InjectedKey>& InjectedKeysForController(int controller_id);
    float* InjectedLookForController(int controller_id);

   private:
    void ApplyInjectedInput(PlayerInput& control, int controller_id);
    std::map<int, std::map<std::string, InjectedKey> > injected_player_keys_;
    std::map<int, std::array<float, 2> > injected_player_look_;

    struct MenuActivity {
        MenuInputSource source = MenuInputSource::Mouse;
        uint64_t serial = 0;
    };
    MenuActivity MenuActivityForPlayer(int input_id) const;
    uint64_t LastMenuControllerPress(int input_id) const;
    std::map<int, MenuInputSource> polled_menu_sources_;
    std::array<uint64_t, SDL_NUM_SCANCODES> menu_key_presses_{};
    uint64_t last_menu_pointer_activity_ = 0;
    uint64_t menu_input_sequence_ = 0;
    MenuActivity mouse_keyboard_menu_activity_;
    unsigned num_players_;
    int keyboard_local_player_ = 0;
    bool keyboard_join_pressed_ = false;
    std::set<int> controller_join_presses_;
    bool keyboard_menu_shared_ = true;
    int last_controller_button_instance_ = -1;
    float last_controller_button_time_ = 0.0f;
    bool preserve_remote_inputs_ = false;
    std::vector<int> local_player_inputs_ = {0};
    BindMap bindings_;
    std::vector<PlayerInput> player_inputs_;
    bool quit_requested_;
    JoystickMap open_joysticks_;
    Keyboard keyboard_;
    Mouse mouse_;

    bool allow_controller_input_;
    bool use_controller_input_;

    bool in_focus_;
    bool grab_requested_ = false;
    bool grab_mouse_;
    bool invert_x_mouse_look_;
    bool invert_y_mouse_look_;
    float mouse_sensitivity_;

    bool use_raw_input;
    uint32_t joystick_sequence_id;

    void HandleMouseButtonDown(int the_button, int clicks);
    void HandleMouseButtonUp(int the_button);
    void ProcessBindings();
    void AssignLocalJoysticks(bool reset);
    void OpenJoystick(int which);
    void CloseJoystick(int instance_id);
    bool joystick_assignment_dirty_;
};

void UIShowCursor(bool show);
bool UICursorVisible();
