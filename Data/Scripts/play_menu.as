//-----------------------------------------------------------------------------
//           Name: play_menu.as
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

#include "save/general.as"
#include "menu_common.as"
#include "music_load.as"

const bool menu_fits = MenuFits(1.09f);  // (its cards, side by side)

MusicLoad ml("Data/Music/menu.xml");

// Overgrowth Online: the Singleplayer screen, the main menu's Continue and Play in one: where you
// left off on the left (none yet: the campaigns alone), everything to play on the right
int item_per_screen = 4;  // (three beside Continue)
const int rows_per_screen = 3;
const float kGridWidth = 2000.0f;
const float kGridWidthBeside = 1290.0f;
const float kGridHeight = 900.0f;
const float kContinueWidth = 660.0f;

FontSetup continue_title_font("edosz", 60, HexColor("#E9E1D2"), true);
FontSetup continue_text_font("Lato-Regular", 36, HexColor("#CFC5B3"), false);
FontSetup continue_hint_font("Lato-Regular", 29, HexColor("#B9AD98"), false);

IMGUI@ imGUI;
array<LevelInfo@> play_menu = {};

bool HasFocus() {
    return false;
}

void Initialize() {
    @imGUI = CreateIMGUI();
    // Start playing some music
    PlaySong("overgrowth_main");
    play_menu.resize(0);

    // We're going to want a 100 'gui space' pixel header/footer
	imGUI.setHeaderHeight(200);
    imGUI.setFooterHeight(200);

	imGUI.setFooterPanels(200.0f, 1400.0f);
    // Actually setup the GUI -- must do this before we do anything
    imGUI.setup();
    SetPlayMenuList();
    BuildUI();
	setBackGround();
}

array<string> hard_order = {"com-wolfire-overgrowth-campaign","com-wolfire-lugaru-campaign","com-wolfire-timbles-therium","com-wolfire-drika"};

void SetPlayMenuList() {
    for( uint i = 0; i < hard_order.length(); i++ ) {
        Campaign camp = GetCampaign(hard_order[i]);
        array<ModLevel>@ campaign_levels = camp.GetLevels();

        int completed_levels = 0;

        for(uint j = 0; j < campaign_levels.size(); ++j) {
            if(!campaign_levels[j].CompletionOptional() && GetHighestDifficultyFinished(camp.GetID(), campaign_levels[j].GetID()) != 0) {
                completed_levels++;
            }
        }

        int total_levels = 0;

        for(uint j = 0; j < campaign_levels.size(); ++j) {
            if(!campaign_levels[j].CompletionOptional()) {
                total_levels++;
            }
        }

        string camp_thumbnail_path = camp.GetThumbnail();
 
        play_menu.insertLast(LevelInfo(camp.GetMenuScript(), camp.GetTitle(), camp_thumbnail_path, camp.GetID(), GetHighestDifficultyFinishedCampaign(camp.GetID()), GetLastLevelPlayed(camp.GetID()).length() > 0, true, IsLastCampaignPlayed(camp), completed_levels, total_levels));
        
    }

    array<Campaign>@ campaigns = GetCampaigns();
    for( uint i = 0; i < campaigns.length(); i++ ) {
        Campaign camp = campaigns[i];
        bool skip = false;
        for( uint k = 0; k < hard_order.length(); k++ ) {
            if( hard_order[k] == camp.GetID() ) {
                skip = true;
            }
        }

        if( skip == false ) {
            string camp_thumbnail_path = camp.GetThumbnail();
            if (!camp.GetRequiresOnline()) {
                play_menu.insertLast(
                    LevelInfo(  camp.GetMenuScript(),
                                camp.GetTitle(),
                                camp_thumbnail_path,
                                camp.GetID(),
                                0,
                                GetLastLevelPlayed(camp.GetID()).length() > 0,
                                true,
                                IsLastCampaignPlayed(camp),
                                -1,
                                -1
                    )
                );
            }
        }
    }

    AddCustomLevelsMenuItem();

    array<ModID>@ active_sids = GetActiveModSids();
    for( uint i = 0; i < active_sids.length(); i++ ) {
        array<MenuItem>@ menu_items = ModGetMenuItems(active_sids[i]);
        for( uint k = 0; k < menu_items.length(); k++ ) {
            if( menu_items[k].GetCategory() == "play" ) {
                string thumbnail_path = menu_items[k].GetThumbnail();
                if( thumbnail_path == "" ) {
                    thumbnail_path = "../" + ModGetThumbnail(active_sids[i]);
                }
                LevelInfo li(menu_items[k].GetPath(), menu_items[k].GetTitle(), thumbnail_path, true, false);
                li.hide_stars = true;
				play_menu.insertLast(li);
            }
        }
    }
}

// ---- Continue ------------------------------------------------------------------------------

// The level played last, while its campaign still has it ("" none)
bool LastPlayed(string &out campaign_id, string &out level_id) {
    campaign_id = GetGlobalSave().GetValue("last_campaign_played");
    level_id = GetGlobalSave().GetValue("last_level_played");
    if(campaign_id == "" || level_id == "" || GetConfigValueInt("difficulty_preset_value") == 0) return false;
    Campaign camp = GetCampaign(campaign_id);
    if(camp.GetRequiresOnline()) return false;
    array<ModLevel>@ camp_levels = camp.GetLevels();
    for(uint i = 0; i < camp_levels.length(); ++i) {
        if(camp_levels[i].GetID() == level_id) return true;
    }
    return false;
}

string CutText(const string &in text, uint most) {
    if(text.length() <= most) return text;
    uint end = most - 2;
    while(end > 0 && (text[end] & 0xC0) == 0x80) --end;  // (not inside a UTF-8 letter)
    return text.substr(0, end) + "..";
}

FontSetup FontFor(const string &in text, FontSetup base) {
    for(uint i = 0; i < text.length(); ++i) {
        if(text[i] >= 128) return FontSetup("Lato-Regular", base.size, base.color, true);  // (no Cyrillic in the game's)
    }
    return base;
}

void AddContinue(IMDivider@ parent, const string &in campaign_id_in, const string &in level_id) {
    string campaign_id = campaign_id_in;  // (GetCampaign takes a string it may change)
    Campaign camp = GetCampaign(campaign_id);
    array<ModLevel>@ camp_levels = camp.GetLevels();
    uint at = 0;
    int done = 0, total = 0;
    for(uint i = 0; i < camp_levels.length(); ++i) {
        if(camp_levels[i].GetID() == level_id) at = i;
        if(camp_levels[i].CompletionOptional()) continue;
        ++total;
        if(GetHighestDifficultyFinished(campaign_id, camp_levels[i].GetID()) != 0) ++done;
    }
    IMDivider column("continue", DOVertical);
    column.setAlignment(CALeft, CACenter);

    // Its picture: a click continues too
    float picture_height = 360.0f;
    IMContainer frame(kContinueWidth, picture_height + 20.0f);
    frame.sendMouseOverToChildren(true);
    IMImage back(kInkPlate);
    back.setSize(vec2(kContinueWidth, picture_height + 20.0f));
    back.setColor(InkAlpha(kInkDark, 0.85f));
    back.addMouseOverBehavior(ink_plate_solid, "");
    frame.addFloatingElement(back, "back", vec2(0.0f), 1);
    string thumb = camp_levels[at].GetThumbnail();
    if(thumb == "" || !FileExists("Data/" + thumb)) thumb = camp.GetThumbnail();
    if(thumb != "" && FileExists("Data/" + thumb)) {
        IMImage picture(thumb);
        picture.setSize(vec2(kContinueWidth - 20.0f, picture_height));
        frame.addFloatingElement(picture, "picture", vec2(10.0f), 3);
    }
    frame.addLeftMouseClickBehavior(IMFixedMessageOnClick("continue_last"), "");
    frame.addLeftMouseClickBehavior(button_press_sound, "");
    frame.addMouseOverBehavior(button_hover_sound, "");
    column.append(frame);

    // (a dark backing: the menu's backgrounds can be bright snow)
    IMContainer words(kContinueWidth, 190.0f);
    words.setAlignment(CALeft, CATop);
    IMImage backing(kInkPlate);
    backing.setSize(vec2(kContinueWidth, 190.0f));
    backing.setColor(InkAlpha(kInkDark, 0.72f));
    words.addFloatingElement(backing, "backing", vec2(0.0f), 1);
    array<string> lines = {CutText(camp_levels[at].GetTitle(), 26), CutText(camp.GetTitle(), 34),
        (total > 0 ? done + " of " + total + " finished, " : "") + GetConfigValueString("difficulty_preset")};
    array<float> line_at = {12.0f, 86.0f, 140.0f};
    for(uint i = 0; i < lines.length(); ++i) {
        IMText text(lines[i], FontFor(lines[i], i == 0 ? continue_title_font : i == 1 ? continue_text_font : continue_hint_font));
        words.addFloatingElement(text, "line" + i, vec2(25.0f, line_at[i]), 4);
    }
    column.append(words);
    AddButton("Continue", column, forward_chevron, button_background_diamond, true, kContinueWidth - 60.0f, text_trailing_space,
              move_button_background, IMMessage("continue_last"));
    parent.append(column);
}

void BuildUI(){
    IMDivider mainDiv( "mainDiv", DOHorizontal );
	IMDivider header_divider( "header_div", DOHorizontal );
	header_divider.setAlignment(CACenter, CACenter);
	AddTitleHeader("Singleplayer", header_divider);
	imGUI.getHeader().setElement(header_divider);

    string last_campaign, last_level;
    bool can_continue = LastPlayed(last_campaign, last_level);
    item_per_screen = can_continue ? 3 : 4;
    if(can_continue) {
        mainDiv.setAlignment(CACenter, CACenter);
        mainDiv.appendSpacer(kInkLeft - 60.0f);
        AddContinue(mainDiv, last_campaign, last_level);
    }

    int initial_offset = 0;
    if( StorageHasInt32("play_menu-shift_offset") ) {
        initial_offset = StorageGetInt32("play_menu-shift_offset");
    }
    while( initial_offset >= int(play_menu.length()) ) {
        initial_offset -= item_per_screen;
        if( initial_offset < 0 ) {
            initial_offset = 0;
            break;
        }
    }
    initial_offset -= initial_offset % (item_per_screen * rows_per_screen);  // (a page's start, also when the page got smaller)
	CreateMenu(mainDiv, play_menu, "play_menu", initial_offset, item_per_screen, rows_per_screen, false, false,
               can_continue ? kGridWidthBeside : kGridWidth, kGridHeight, false,false,false,true);
    // Add it to the main panel of the GUI
    imGUI.getMain().setElement( @mainDiv );
	AddBackButton(true, true);
}

void AddCustomLevelsMenuItem() {
	if(NrCustomLevels() != 0) {
        LevelInfo li("custom_levels.as", "Custom Levels", "Textures/ui/menus/main/custom_level_thumbnail.jpg", true, false);
        li.hide_stars = true;
		play_menu.insertLast(li);
	}
}

void Dispose() {
    imGUI.clear();
}

bool CanGoBack() {
    return true;
}

void Update() {
	UpdateKeyboardMouse();
    // process any messages produced from the update
    while( imGUI.getMessageQueueSize() > 0 ) {
        IMMessage@ message = imGUI.getNextMessage();

        if( message.name == "continue_last" )
        {
            string campaign_id, level_id;
            if(LastPlayed(campaign_id, level_id)) {
                SetCampaignID(campaign_id);
                LoadLevelID(level_id);
            }
        }
        else if( message.name == "run_file" )
        {
			string campaign_id = play_menu[message.getInt(0)].campaign_id;
			if(campaign_id != "") {
                SetCampaignID(campaign_id);
			}
            this_ui.SendCallback(message.getString(0));
        }
        else if( message.name == "Tutorial" )
        {
            this_ui.SendCallback("tutorial.xml");
        }
        else if( message.name == "Main Campaign" )
        {
            this_ui.SendCallback("campaign_menu.as");
        }
        else if( message.name == "Lugaru" )
        {
            this_ui.SendCallback("lugaru_menu.as");
        }
        else if( message.name == "Arena" )
        {
            this_ui.SendCallback( "arena_menu.as" );
        }
        else if( message.name == "Play" )
        {
            this_ui.SendCallback(message.getString(0));
        }
        else if( message.name == "Versus" )
        {
            this_ui.SendCallback("Project60/22_grass_beach.xml");
        }
		else if( message.name == "Custom Levels" )
        {
			this_ui.SendCallback( "custom_levels.as" );
        }
        else if( message.name == "Back" )
        {
            this_ui.SendCallback( "back" );
        }
        else if( message.name == "change_difficulty" )
        {
            this_ui.SendCallback( "difficulty_menu.as" );
        }
		else if( message.name == "shift_menu" ){
            StorageSetInt32("play_menu-shift_offset", ShiftMenu(message.getInt(0)));
            SetControllerItemBeforeShift();
            BuildUI();
            SetControllerItemAfterShift(message.getInt(0));
		}
        else if( message.name == "refresh_menu_by_name" ){
			string current_controller_item_name = GetCurrentControllerItemName();
			BuildUI();
			SetCurrentControllerItem(current_controller_item_name);
		}
		else if( message.name == "refresh_menu_by_id" ){
			int index = GetCurrentControllerItemIndex();
			BuildUI();
			SetCurrentControllerItem(index);
		}
    }

	// Do the general GUI updating
    UpdateMenuGUI();
	UpdateController();
}

void Resize() {
    imGUI.doScreenResize(); // This must be called first
	setBackGround();
}

void ScriptReloaded() {
    // Clear the old GUI
    imGUI.clear();
    // Rebuild it
    Initialize();
}

void DrawGUI() {
    imGUI.render();
}

void Draw() {

}

void Init(string str) {

}
