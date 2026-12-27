//-----------------------------------------------------------------------------
//           Name: controller.as
//      Developer: Wolfire Games LLC
//    Script Type:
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

// Common items for all menus in the system

#include "pad_menu.as"

bool list_created = false; // Backwards compat. Will keep old scripts compiling

float border_size = 4.0f;  // (Overgrowth Online: thin, in the menus' colours)
vec4 border_color = vec4(0.914f,0.882f,0.824f,0.5f);
vec4 border_color_locked = vec4(0.89f,0.706f,0.353f,1.0f);
bool controller_active = GetControllerActive();
bool controller_wraparound = false;
float input_interval_timer = 0.0f;
float input_longpress_timer = 0.0f;
float input_interval = 0.1f;
float input_longpress_threshold = 0.5f;
bool first_run = true;
int old_controller_index = -1;

// This has only been kept for backwards compatibility, since these are now
// found in IMElement::controllerItem
class ControllerItem
{
	IMElement@ element;
	IMMessage@ message = null;
	IMMessage@ message_left = null;
	IMMessage@ message_right = null;
	IMMessage@ message_up = null;
	IMMessage@ message_down = null;
	IMMessage@ message_on_select = null;

	bool execute_on_select = false; // Backwards compat

	ControllerItem(){}
};

// The GUI has 3 main areas, these are used to make it possible to switch between them
enum Area { HEADER, MAIN, FOOTER };
Area current_area = MAIN;

enum Direction {
	UP,
	DOWN,
	LEFT,
	RIGHT
};
enum FirstLast { FIRST, LAST };
enum Component { X, Y, XY };
enum CheckDirection { FORWARDS, BACKWARDS };

IMElement@ current_item = null;
bool current_item_locked = false; // If the user has pressed enter on a controller item without a message

// When removing elements, the last active controller is stored.
// Often, elements are removed and then added back (e.g. the settings menu).
// When this happens, we want the user's selection to be restored
bool controller_stored = false;
string last_active_controller;

// Mostly kept for backwards compat
const int kMainController = 1;
const int kSubmenuControllerItems = 2;
int current_controller_item_state = kMainController;

array<IMElement@> controller_items;
array<IMElement@> sub_controller_items;

bool controller_paused = false;

bool GetControllerActive() {
	return GetInterlevelData("controller_active") == "true";
}

int controller_player = 0;
void SetControllerPlayer(int player) {
	controller_player = player;
}

// Used for dropdown menus. Restricts the selectable controller items to
// anything added after this function has been called
void EnableControllerSubmenu() {
	StoreActiveController();
	current_controller_item_state = kSubmenuControllerItems;
}

void DisableControllerSubmenu() {
	//Log(info, "Disabling submenu");
	if(controller_stored) {
		//Log(info, "Disabling and restoring " + last_active_controller);
		SetCurrentControllerItem(last_active_controller);
	}
	controller_stored = false;
	current_controller_item_state = kMainController;
	sub_controller_items.resize(0);
}

void ResetController() {
	//Log(info, "ResetController");
	@current_item = null;
	current_item_locked = false;
	controller_active = false;
	controller_stored = false;
	controller_items.resize(0);
	sub_controller_items.resize(0);
	current_controller_item_state = kMainController;
	current_area = MAIN;
	first_run = true;
	PadForget();
}

// If "message" isn't given, message_<direction> can be used to control what
// message is sent when menu keys are pressed after the user has selected this
// controller item by pressing enter.
// Signature is kept for backwards compat
void AddControllerItem(IMElement@ element, IMMessage@ message, IMMessage@ message_left = null, IMMessage@ message_right = null, IMMessage@ message_up = null, IMMessage@ message_down = null){
	//Log(info, "Adding controller item");
	element.controllerItem.setMessages(message, null, message_left, message_right, message_up, message_down);
	if(current_controller_item_state == kMainController) {
		controller_items.insertLast(element);
	} else {
		sub_controller_items.insertLast(element);
	}
	// Restore last active element if it was stored
	if(controller_stored && last_active_controller == element.getName()) {
		//Log(info, "Restoring previous active controller");
		SetItemActive(element, false);
	} else {
		if(controller_stored) {
			//Log(info, element.getName() + " is not old stored element " + last_active_controller);
		}
	}
}

void AddControllerItem(ControllerItem @item){
	AddControllerItem(item.element, item.message, item.message_left, item.message_right, item.message_up, item.message_down);
	item.element.controllerItem.setMessageOnSelect(item.message_on_select);
}

// Also stores the currently active controller item if it is removed
void ClearControllerItems(int start_at = 0){
	//Log(info, "Clearing controller items starting at " + start_at);
	if(current_item !is null && current_controller_item_state == kMainController) {
		bool store_active = true;
		for(int i = 0; i < start_at; ++i) {
			if(controller_items[i].getName() == current_item.getName()) {
				//Log(info, "NOT storing currently active item");
				store_active = false;
			}
		}

		if(store_active) {
			StoreActiveController();
		} else {
			controller_stored = false;
		}
	} else {
		controller_stored = false;
	}
	if(start_at < int(controller_items.size())) {
		controller_items.removeRange(start_at, controller_items.size());
	} else {
		Log(warning, "Tried clearing controller items starting at index " + start_at + ", but there are only " + controller_items.size() + " controller items available");
	}
}

void StoreActiveController() {
	if(controller_active && current_item !is null) {
		last_active_controller = current_item.getName();
		if(last_active_controller.length() > 0) {
			controller_stored = true;
			//Log(info, "Storing last active controller \"" + last_active_controller + "\"");
		} else {
			controller_stored = false;
			//Log(info, "Was going to store active controller, but its name is empty");
		}

		@current_item = null;
	}
}

// Kept for backwards compat
void SetControllerItemBeforeShift(){
    ClearControllerItems();
}

// Kept for backwards compat. Not needed since this is now handled automatically
void SetControllerItemAfterShift(int direction){ }

void SetCurrentControllerItem(uint index){
	if(controller_active) {
		current_item_locked = false;
		if(current_controller_item_state == kMainController) {
			//Log(info, "Setting current controller item to index " + index + " in main items");
			SetItemActive(controller_items[index], false);
		} else {
			//Log(info, "Setting current controller item to index " + index + " in sub items");
			SetItemActive(sub_controller_items[index], false);
		}
	}
}

void SetCurrentControllerItem(string name){
	if(controller_active) {
		for(uint i = 0; i < controller_items.size(); ++i) {
			if(controller_items[i].getName() == name) {
				SetItemActive(controller_items[i], false);
				break;
			}
		}
	}
}

// Kept for backwards compat
int GetCurrentControllerItemIndex(){
	return current_controller_item_state;
}

// Kept for backwards compat. This seems to be seldom used
string GetCurrentControllerItemName(){
	if(current_item !is null) {
		return current_item.getName();
	} else {
		return "";
	}
}

void SetItemActive(IMElement@ element, bool trigger_on_select = true){
	@current_item = @element;
	current_item.setMouseOver(true);
	if(current_item_locked) {
		element.setBorderColor(border_color_locked);
	} else {
		element.setBorderColor(border_color);
	}
	element.setBorderSize(border_size);
	if(!element.controllerItem.skip_show_border) {
		element.showBorder(true);
	}
	if(trigger_on_select && element.controllerItem.getMessageOnSelect() !is null) {
		//Log(info, "Message on select");
		element.sendMessage(element.controllerItem.getMessageOnSelect());
	}
}

// Note that this does not set current_item to null
void DeactivateCurrentItem(){
	if(current_item !is null) {
		current_item.setMouseOver(false);
		if(!current_item.controllerItem.skip_show_border){
			current_item.showBorder(false);
		}
	}
}

// Draws boxes around controller items. Good for debugging
void DrawBoxes() {
    for(uint i = 0; i < controller_items.size(); i++){
        vec2 new_position = controller_items[i].getScreenPosition();
		float scaleX = screenMetrics.GUItoScreenXScale;
		float scaleY = screenMetrics.GUItoScreenYScale;
		vec2 size = controller_items[i].getSize();
		size.x *= scaleX;
		size.y *= scaleY;
        imGUI.drawBox(new_position, size, vec4(1,0,0,1), 9);
        //current_controller_items[i].position = vec2(new_position.x + (current_controller_items[i].element.getSizeX() / 2.0f), new_position.y + (current_controller_items[i].element.getSizeY() / 2.0f));
    }
}

// Called when the user has pressed enter on an IMElement without a message,
// "locking" it. Useful for sliders
void UpdateCurrentItem() {
	if(GetInputPressed(controller_player, "menu_return") || GetInputPressed(controller_player, "menu_back")) {
		//Log(info, "Return was pressed");
		current_item_locked = false;
		current_item.setBorderColor(border_color);
	} else {
		if(input_longpress_timer > input_longpress_threshold) {
			if(input_interval_timer > 0.0f) {
				input_interval_timer -= time_step;
				return;
			}
			
			if(GetInputDown(controller_player, "menu_up")) {
				if(current_item.controllerItem.getMessageUp() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageUp());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::UP);
				}
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_down")) {
				if(current_item.controllerItem.getMessageDown() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageDown());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::DOWN);
				}
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_left")) {
				if(current_item.controllerItem.getMessageLeft() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageLeft());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::LEFT);
				}
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_right")) {
				if(current_item.controllerItem.getMessageRight() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageRight());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::RIGHT);
				}
				input_interval_timer = input_interval;
			} else {
				input_longpress_timer = 0.0f;
			}
		} else {
			input_longpress_timer += time_step;
			if(GetInputPressed(controller_player, "menu_up")) {
				if(current_item.controllerItem.getMessageUp() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageUp());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::UP);
				}
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_down")) {
				if(current_item.controllerItem.getMessageDown() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageDown());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::DOWN);
				}
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_left")) {
				if(current_item.controllerItem.getMessageLeft() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageLeft());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::LEFT);
				}
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_right")) {
				if(current_item.controllerItem.getMessageRight() !is null) {
					current_item.sendMessage(current_item.controllerItem.getMessageRight());
				} else {
					current_item_locked = false;
					GetNextItem(Direction::RIGHT);
				}
				input_interval_timer = input_interval;
			} else if(!GetInputDown(controller_player, "menu_up") && !GetInputDown(controller_player, "menu_down") && !GetInputDown(controller_player, "menu_left") && !GetInputDown(controller_player, "menu_right")) {
				input_longpress_timer = 0.0f;
			}
		}
	}
}

// Overgrowth Online: with a controller, left and right change a slider at once
void SideStep(Direction direction) {
	if(UsingController() && current_item !is null) {
		IMMessage@ message = direction == Direction::LEFT ? current_item.controllerItem.getMessageLeft() : current_item.controllerItem.getMessageRight();
		if(message !is null) {
			current_item.sendMessage(message);
			return;
		}
	}
	GetNextItem(direction);
}

// General update function. Called when the user hasn't "locked in" an element
void UpdateInput() {
	if(GetInputPressed(controller_player, "menu_return")) {
		//Log(info, "Return was pressed");
		if(current_item !is null && current_item.controllerItem.isActive()) {
			if(current_item.controllerItem.getMessage() !is null) {
				//Log(info, "Sending message");
				current_item.sendMessage(current_item.controllerItem.getMessage());
			} else {
				//Log(info, "Locking item");
				current_item_locked = true;
				current_item.setBorderColor(border_color_locked);
			}
		}
	} else {
		if(input_longpress_timer > input_longpress_threshold) {
			if(input_interval_timer > 0.0f) {
				input_interval_timer -= time_step;
				return;
			}
			
			if(GetInputDown(controller_player, "menu_up")) {
				GetNextItem(Direction::UP);
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_down")) {
				GetNextItem(Direction::DOWN);
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_left")) {
				SideStep(Direction::LEFT);
				input_interval_timer = input_interval;
			} else if(GetInputDown(controller_player, "menu_right")) {
				SideStep(Direction::RIGHT);
				input_interval_timer = input_interval;
			} else {
				input_longpress_timer = 0.0f;
			}
		} else {
			input_longpress_timer += time_step;

			if(GetInputPressed(controller_player, "menu_up")) {
				GetNextItem(Direction::UP);
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_down")) {
				GetNextItem(Direction::DOWN);
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_left")) {
				SideStep(Direction::LEFT);
				input_interval_timer = input_interval;
			} else if(GetInputPressed(controller_player, "menu_right")) {
				SideStep(Direction::RIGHT);
				input_interval_timer = input_interval;
			} else if(!GetInputDown(controller_player, "menu_up") && !GetInputDown(controller_player, "menu_down") && !GetInputDown(controller_player, "menu_left") && !GetInputDown(controller_player, "menu_right")) {
				input_longpress_timer = 0.0f;
			}
		}
	}
}

// Release the previously focused row before IMGUI handles the new press.
// A click at an unmoved pointer must work even if the pad was used last.
void ReleaseControllerFocus() {
    if(!UsingMenuPointer()) return;
    imGUI.guistate.hoverOff = false;
    if(!controller_active) return;
    DeactivateCurrentItem();
    if(current_controller_item_state != kMainController && controller_stored) {
        SetCurrentControllerItem(last_active_controller);
        DeactivateCurrentItem();
    }
    SetGrabMouse(false);
    SetInterlevelData("controller_active", "false");
    current_item_locked = false;
    controller_stored = false;
    @current_item = null;
    controller_active = false;
    input_interval_timer = 0.0f;
    input_longpress_timer = 0.0f;
}

void UpdateMenuGUI() {
    ReleaseControllerFocus();
    imGUI.update();
}

void UpdateController() {
	if(first_run) {
		controller_active = GetInterlevelData("controller_active") == "true";
		pad_wait = 1;
		pad_shown_kind = -1;
		first_run = false;
	}
	ReleaseControllerFocus();
	PadUpdateKeys();
	// (Overgrowth Online: B closes what is open over the menu first, a list or a question)
	bool popup = PadPopup() !is null;
	if(popup || current_controller_item_state == kSubmenuControllerItems || current_item_locked) {
		ControllerTakesBack();
		if(popup && (GetInputPressed(controller_player, "menu_back") || (controller_active && GetInputPressed(controller_player, "menu_return")))) {
			RemovePopup();
			return;
		} else if(!current_item_locked && GetInputPressed(controller_player, "menu_back")) {
			imGUI.receiveMessage(IMMessage("close_all_open_menus"));
			return;
		}
	}
	imGUI.guistate.hoverOff = controller_active;  // (Overgrowth Online: one thing lit, not the pointer's too)
	if(controller_paused) {
		return;
	}
	if(controller_active) {
		if(current_item is null || !PadAttached(current_item)) {
			@current_item = null;
			PadFind();
		} else if(current_item_locked) {
			UpdateCurrentItem();
		} else {
			UpdateInput();
		}
	} else if(UsingController() || GetInputPressed(controller_player, "menu_up") || GetInputPressed(controller_player, "menu_down") || GetInputPressed(controller_player, "menu_left") || GetInputPressed(controller_player, "menu_right")) {
		imGUI.receiveMessage(IMMessage("close_all_open_menus"));
		if(current_controller_item_state != kMainController) {
			DisableControllerSubmenu();
		}
		if(current_item !is null) {
			SetItemActive(current_item);
		}
		controller_active = true;
		SetInterlevelData("controller_active", "true");

		if(current_item is null || !PadAttached(current_item)) {
			@current_item = null;
			PadFind();
		} else if(current_item_locked) {
			UpdateCurrentItem();
		} else if(!UsingController()) {
			UpdateInput();
		}
	}
}

// Overgrowth Online: to what lies there on the screen (pad_menu.as), not to what is next in the menu's tree
void GetNextItem(Direction direction){
	if(current_item is null) {
		PadFind();
	} else {
		PadMove(direction);
	}
}

// Backwards compat, this is handled automatically now
void ExecuteOnSelect(){ }
