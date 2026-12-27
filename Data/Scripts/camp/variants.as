// SPDX-License-Identifier: Apache-2.0
// A map build changes the level file. A rule set changes only the rules of
// its mode. An expedition preset stores both, as in the original camp.

array<string> map_builds;
string map_original;
array<string> preset_files;
bool rules_only = false;
string confirm_file;
string confirm_op;

void ShowMapBuilds(JSONValue card) {
    string level = card["level"].asString();
    map_original = Online_MapOriginal(level);
    map_builds = Online_MapVariants(level);
    if(map_original == "" || map_builds.length() == 0) {
        Notice("This map is no longer available");
        return;
    }
    picker = "map_builds";
    picker_page = 0;
    ui_dirty = true;
}

void MapBuildPanel(float W, JSONValue card) {
    vec2 at(W * 0.5f - 800, 205);
    Panel(at, vec2(1600, 970), kPanel);
    Text("Map builds", board_head_font, at + vec2(60, 30));
    Text(CampShort(card["title"].asString(), 39), board_dim_font, at + vec2(560, 48));
    int pages = max(1, (int(map_builds.length()) + 9) / 10);
    picker_page = max(0, min(picker_page, pages - 1));
    for(int i = 0; i < 10; ++i) {
        int k = picker_page * 10 + i;
        if(k >= int(map_builds.length())) break;
        string path = map_builds[k];
        string label = path == map_original ? "Original" : LevelFileTitle(path);
        Button(CampShort(label, 30), "use_build " + k, at + vec2(55 + (i % 2) * 775, 145 + (i / 2) * 108),
               700, true, path == card["level"].asString());
    }
    Text("Use Save As in Build to add a new version of this map.", board_text_font, at + vec2(65, 722));
    Button("Prev", "pick_page -1", at + vec2(55, 835), 150, picker_page > 0);
    Text((picker_page + 1) + " / " + pages, board_text_font, at + vec2(240, 850));
    Button("Next", "pick_page 1", at + vec2(420, 835), 150, picker_page + 1 < pages);
    if(card["mode"].asString() != "build")
        Button("Edit in Build", "edit_build", at + vec2(665, 835), 435);
    Button("Close", "pick_close", at + vec2(1180, 835), 350);
}

void UseBuild(JSONValue card, int index) {
    if(index < 0 || index >= int(map_builds.length())) return;
    string path = map_builds[index];
    if(Online_MapOriginal(path) != map_original || Online_MapOriginal(card["level"].asString()) != map_original) {
        picker = "";
        Notice("The map changed. Choose a build again.");
        return;
    }
    card["level"] = JSONValue(path);
    card["variant_of"] = JSONValue(path == map_original ? "" : map_original);
    card["variant_name"] = JSONValue(path == map_original ? "" : LevelFileTitle(path));
    CommitCard(card);
    picker = "";
}

// Keep the names behind the buttons stable, even if the library changes
// while the page is open. Built-in presets never have a file operation.
string PresetOp(const string &in action) {
    return rules_only ? "rules_" + action : action;
}

void ShowPresets(bool rules) {
    rules_only = rules;
    preset_name.Deactivate();
    preset_name.ClearText();
    confirm_file = "";
    confirm_op = "";
    picker = "presets";
    picker_page = 0;
    preset_files.resize(0);
    array<string>@ list = Online_LobbyPreset(PresetOp("list"), "").split("|");
    for(uint i = 0; i < list.length(); ++i) {
        if(list[i] != "") preset_files.insertLast(list[i]);
    }
    ui_dirty = true;
}

void PresetPanel(float W, JSONValue card) {
    vec2 at(W * 0.5f - 800, 205);
    Panel(at, vec2(1600, 970), kPanel);
    if(confirm_op != "") {
        string verb = confirm_op == "delete" ? "Delete" : "Replace";
        Text(verb + (rules_only ? " rule set?" : " preset?"), board_head_font, at + vec2(75, 130));
        Text(confirm_file, board_name_font, at + vec2(75, 270));
        Text("This cannot be undone.", board_text_font, at + vec2(75, 410));
        Button("Cancel", "preset_cancel", at + vec2(75, 640), 625);
        Button(verb, "preset_confirm", at + vec2(860, 640), 625);
        return;
    }
    bool selected = card["mode"].asString() != "";
    Button("Expeditions", "presets", at + vec2(50, 30), 340, true, !rules_only);
    Button("Rule sets", "rule_sets", at + vec2(420, 30), 320, selected, rules_only);
    string mode = card["mode"].asString();
    string title = mode == "arena" ? "Arena" : mode == "story" ? "Story" : "Build";
    Text(rules_only ? title + " rules on any map" : "Map and rules together", board_dim_font, at + vec2(825, 54));

    IMDivider field(DOHorizontal);
    preset_name.text_font = board_text_font;
    preset_name.max_length = 24;
    preset_name.default_text = rules_only ? "Rule set name" : "Preset name";
    AddTextInput(field, preset_name, "preset_name");
    root.addFloatingElement(field, "preset_text", at + vec2(60, 158), 6);
    Button(rules_only ? "Save rules" : "Save preset", "preset_save", at + vec2(740, 150), 545, selected);

    array<string> builtins = {"Story night", "Arena brawl", "Build together"};
    int fixed = rules_only ? 0 : int(builtins.length());
    int count = fixed + int(preset_files.length());
    int pages = max(1, (count + 9) / 10);
    picker_page = max(0, min(picker_page, pages - 1));
    if(count == 0) Text("Save the current rules to use them on another map.", board_text_font, at + vec2(65, 410));
    for(int i = 0; i < 10; ++i) {
        int k = picker_page * 10 + i;
        if(k >= count) break;
        vec2 place = at + vec2(55 + (i % 2) * 775, 275 + (i / 2) * 103);
        if(k < fixed) {
            Button(builtins[k], "preset_load " + k, place, 705);
        } else {
            Button(preset_files[k - fixed], "preset_load " + k, place, 515);
            Button("Delete", "preset_delete " + (k - fixed), place + vec2(530, 0), 175);
        }
    }
    Button("Prev", "pick_page -1", at + vec2(55, 835), 150, picker_page > 0);
    Text((picker_page + 1) + " / " + pages, board_text_font, at + vec2(240, 850));
    Button("Next", "pick_page 1", at + vec2(420, 835), 150, picker_page + 1 < pages);
    Button("Close", "pick_close", at + vec2(1050, 835), 420);
}

void SavePreset(const string &in file, const string &in action) {
    string saved = Online_LobbyPreset(PresetOp(action), file);
    preset_name.Deactivate();
    picker = "";
    confirm_op = "";
    if(saved == "") Notice("Could not save. Use a name with letters, numbers, spaces or dashes.");
    else Notice("Saved " + saved);
}

void LoadPreset(int i) {
    if(i < 0) return;
    if(!rules_only && i < 3) CampBuiltin(i);
    else {
        int index = i - (rules_only ? 0 : 3);
        if(index < 0 || index >= int(preset_files.length())) return;
        if(Online_LobbyPreset(PresetOp("load"), preset_files[index]) == "") Notice("Could not load that preset");
    }
    preset_name.Deactivate();
    picker = "";
    ui_dirty = true;
}
