//-----------------------------------------------------------------------------
//           Name: test_bridge_tools.cpp
//      Developer: Overgrowth Online (crxhvrd)
//    Description: The test bridge's exact tools (Tools/ogmp/mcp_server.py uses
//                 them): the game's clock step by step, answers that wait for
//                 drawn frames or a written picture, frame times, camera
//                 paths, the mouse, ray casts, objects, settings, scripts.
//                 "wait_s": how long an answer may wait (30).
//        License: Apache-2.0, like the rest of the engine (see LICENSE)
//-----------------------------------------------------------------------------
#include "test_bridge.h"

#include <Editors/entity_type.h>
#include <Main/engine.h>
#include <Main/scenegraph.h>
#include <Game/level.h>
#include <GUI/scriptable_ui.h>
#include <Graphics/camera.h>
#include <Graphics/graphics.h>
#include <Graphics/shaders.h>
#include <Internal/config.h>
#include <Internal/timer.h>
#include <Objects/movementobject.h>
#include <Graphics/Vulkan/vk_backend.h>
#include <Physics/bulletobject.h>
#include <Physics/bulletworld.h>
#include <Scripting/angelscript/ascontext.h>
#include <JSON/json.h>

#include <btBulletDynamicsCommon.h>
#include <SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

extern Timer game_timer;
extern Config config;

TestMouse g_test_mouse;

// (Engine's friend: the menu on screen's script)
ASContext* TestBridgeMenuContext() {
    Engine* engine = Engine::Instance();
    return engine->scriptable_menu_ != nullptr ? engine->scriptable_menu_->as_context : nullptr;
}

// An answer held back until what was asked for has happened
struct TestWait {
    Json::Value out;
    enum Kind { kSteps,
                kFrames,
                kPicture,
                kRecord } kind = kFrames;
    uint64_t frame = 0;  // drawn frames to reach
    double deadline = 0.0;
};

struct TestMotion {
    std::vector<TestWait> waits;
    bool defer = false;  // the command just run answers later: `next`
    TestWait next;
    // frame times
    std::vector<float> frame_ms;
    size_t record = 0;
    double last_ms = 0.0;
    // the camera: a path over the game's time, or a character followed
    struct Key {
        float t;
        vec3 pos, target;
        float fov;
    };
    std::vector<Key> path;
    float path_start = 0.0f;
    bool path_loop = false;
    int follow = -1;
    bool follow_turn = false;
    vec3 follow_offset, follow_look;
    // the mouse: events with the frames to let pass before each
    std::deque<std::pair<int, SDL_Event>> events;
};

namespace {

std::string g_result;  // "eval"
bool g_has_result = false;

void Result(const std::string& v) {
    g_result = v;
    g_has_result = true;
}
void ResultFloat(float v) { Result(std::to_string(v)); }
void ResultInt(int v) { Result(std::to_string(v)); }
void ResultBool(bool v) { Result(v ? "true" : "false"); }
void ResultVec(const vec3& v) { Result(std::to_string(v[0]) + " " + std::to_string(v[1]) + " " + std::to_string(v[2])); }

double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

Json::Value Vec(const vec3& v) {
    Json::Value a(Json::arrayValue);
    for (int i = 0; i < 3; ++i) {
        a.append(v[i]);
    }
    return a;
}

vec3 ReadVec(const Json::Value& v, const char* what) {
    if (!v.isArray() || v.size() != 3) {
        throw std::runtime_error(std::string(what) + ": [x, y, z]");
    }
    return vec3(v[0].asFloat(), v[1].asFloat(), v[2].asFloat());
}

vec3 Between(const vec3& a, const vec3& b, float f) { return a * (1.0f - f) + b * f; }

MovementObject* FindMovement(SceneGraph* sg, int id) {
    for (Object* obj : sg->movement_objects_) {
        if (obj->GetID() == id) {
            return static_cast<MovementObject*>(obj);
        }
    }
    return nullptr;
}

void HoldView(Engine* engine, const Json::Value& req) {
    engine->view_override_ = true;
    engine->view_override_gui_ = req.get("gui", false).asBool();
    engine->user_paused = false;
    game_timer.render_time_frozen = false;
}

}  // namespace

void TestBridgeAttach(ASContext* context) {
    if (!TestBridge::Instance()->Running()) {
        return;
    }
    context->RegisterGlobalFunction("void TestResult(const string &in)", asFUNCTION(Result), asCALL_CDECL);
    context->RegisterGlobalFunction("void TestResult(float)", asFUNCTION(ResultFloat), asCALL_CDECL);
    context->RegisterGlobalFunction("void TestResult(int)", asFUNCTION(ResultInt), asCALL_CDECL);
    context->RegisterGlobalFunction("void TestResult(bool)", asFUNCTION(ResultBool), asCALL_CDECL);
    context->RegisterGlobalFunction("void TestResult(const vec3 &in)", asFUNCTION(ResultVec), asCALL_CDECL);
}

TestBridge::TestBridge() : motion_(new TestMotion) {}
TestBridge::~TestBridge() = default;

void TestBridge::NoteFrame() {
    if (!running_) {
        return;
    }
    ++drawn_;
    TestMotion& m = *motion_;
    const double now = NowMs();
    if (m.frame_ms.size() < m.record && m.last_ms > 0.0) {
        m.frame_ms.push_back((float)(now - m.last_ms));
    }
    m.last_ms = now;
}

void TestBridge::ReleaseView() {
    motion_->path.clear();
    motion_->follow = -1;
}

bool TestBridge::Defer(Json::Value& out, double timeout_s) {
    TestMotion& m = *motion_;
    if (!m.defer) {
        return false;
    }
    m.defer = false;
    if (!out["ok"].asBool()) {
        return false;
    }
    m.next.out = out;
    m.next.deadline = NowMs() + timeout_s * 1000.0;
    m.waits.push_back(m.next);
    return true;
}

bool TestBridge::Ready(TestWait& w) {
    TestMotion& m = *motion_;
    bool done = false;
    switch (w.kind) {
        case TestWait::kSteps:
            if (game_timer.test_steps_left > 0) {
                break;
            }
            if (w.frame == 0) {
                w.frame = drawn_ + 1;  // (the last step drawn too)
            }
            done = drawn_ >= w.frame;
            break;
        case TestWait::kFrames:
            done = drawn_ >= w.frame;
            break;
        case TestWait::kPicture:
            done = Graphics::Instance()->queued_screenshot == 0;
            break;
        case TestWait::kRecord:
            done = m.frame_ms.size() >= m.record || NowMs() > w.deadline;
            if (done) {
                w.out["frame_ms"] = Json::Value(Json::arrayValue);
                for (float ms : m.frame_ms) {
                    w.out["frame_ms"].append(ms);
                }
                m.record = 0;
            }
            break;
    }
    if (!done && NowMs() > w.deadline) {
        w.out["ok"] = false;
        if (w.kind == TestWait::kSteps) {
            w.out["error"] = "steps not taken in time: paused, or a menu is open; left: " + std::to_string(game_timer.test_steps_left);
            game_timer.test_steps_left = 0;
        } else {
            w.out["error"] = "timed out: no frames drawn";
        }
        done = true;
    }
    w.out["game_time"] = game_timer.game_time;
    return done;
}

void TestBridge::PumpTools(Engine* engine) {
    TestMotion& m = *motion_;

    for (size_t i = 0; i < m.waits.size();) {
        if (!Ready(m.waits[i])) {
            ++i;
            continue;
        }
        Json::FastWriter writer;
        std::string response = writer.write(m.waits[i].out);
        m.waits.erase(m.waits.begin() + i);
        std::lock_guard<std::mutex> guard(lock_);
        outgoing_.push_back(response);
    }

    if (!m.events.empty() && m.events.front().first-- <= 0) {
        SDL_Event e = m.events.front().second;
        m.events.pop_front();
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP) {
            const int i = e.button.button == SDL_BUTTON_LEFT ? 0 : e.button.button == SDL_BUTTON_RIGHT ? 1 : 2;
            g_test_mouse.down[i] = e.type == SDL_MOUSEBUTTONDOWN;
        }
        SDL_PushEvent(&e);
    }

    if (!engine->IsLevelLoaded() || engine->GetSceneGraph() == nullptr) {  // (a level loading needs the clock)
        game_timer.test_held = false;
        game_timer.test_steps_left = 0;
        ReleaseView();
        return;
    }

    // (the game's time as it is drawn: between two steps)
    const float now = game_timer.game_time + game_timer.GetInterpWeight() * game_timer.timestep;
    if (!m.path.empty()) {
        const float end = m.path.back().t;
        float t = now - m.path_start;
        if (m.path_loop && end > 0.0f) {
            t = std::fmod(t, end);
        }
        size_t i = 0;
        while (i + 2 < m.path.size() && m.path[i + 1].t <= t) {
            ++i;
        }
        const TestMotion::Key& a = m.path[i];
        const TestMotion::Key& b = m.path[std::min(i + 1, m.path.size() - 1)];
        const float f = b.t > a.t ? std::min(1.0f, std::max(0.0f, (t - a.t) / (b.t - a.t))) : 0.0f;
        engine->view_override_pos_ = Between(a.pos, b.pos, f);
        engine->view_override_target_ = Between(a.target, b.target, f);
        engine->view_override_fov_ = a.fov + (b.fov - a.fov) * f;
    } else if (m.follow >= 0) {
        MovementObject* mo = FindMovement(engine->GetSceneGraph(), m.follow);
        if (mo != nullptr) {
            const vec3 at = mo->position - mo->velocity * (game_timer.timestep * (1.0f - game_timer.GetInterpWeight()));
            vec3 offset = m.follow_offset, look = m.follow_look;
            if (m.follow_turn) {  // x: to its right, z: ahead of it
                vec3 ahead = mo->GetFacing();
                ahead[1] = 0.0f;
                ahead = normalize(ahead);
                const vec3 right(-ahead[2], 0.0f, ahead[0]);
                offset = right * offset[0] + vec3(0.0f, offset[1], 0.0f) + ahead * offset[2];
                look = right * look[0] + vec3(0.0f, look[1], 0.0f) + ahead * look[2];
            }
            engine->view_override_pos_ = at + offset;
            engine->view_override_target_ = at + look;
        }
    }
}

bool TestBridge::DispatchTools(const std::string& cmd, const Json::Value& req, Json::Value& out, Engine* engine) {
    TestMotion& m = *motion_;
    SceneGraph* sg = engine->GetSceneGraph();
    const bool loaded = engine->IsLevelLoaded() && sg != nullptr;
    auto need_level = [&]() {
        if (!loaded) {
            throw std::runtime_error("no level loaded");
        }
    };
    auto answer_when = [&](TestWait::Kind kind, uint64_t frame) {
        m.next = TestWait();
        m.next.kind = kind;
        m.next.frame = frame;
        m.defer = true;
    };

    if (cmd == "clock") {
        // The game's clock. {"hold": true}: it takes only the steps "step" asks for; false: real time again. "speed": the
        // game's in real time. "pause". "seed": rand()'s
        if (req.isMember("hold")) {
            game_timer.test_held = req["hold"].asBool();
            game_timer.test_steps_left = 0;
        }
        if (req.isMember("speed")) {
            game_timer.target_time_scale = std::min(4.0f, std::max(0.01f, req["speed"].asFloat()));
        }
        if (req.isMember("pause")) {
            engine->user_paused = req["pause"].asBool();
        }
        if (req.isMember("seed")) {
            srand(req["seed"].asUInt());
        }
        out["held"] = game_timer.test_held;
        out["speed"] = game_timer.target_time_scale;
        out["paused"] = engine->user_paused;
        out["steps_per_second"] = game_timer.simulations_per_second;
        out["game_time"] = game_timer.game_time;
    } else if (cmd == "step") {
        // {"steps": n, "per_frame": k}: n steps of the game, k a drawn frame, then answered; the clock held from here on
        need_level();
        game_timer.test_held = true;
        game_timer.test_per_frame = std::min(4, std::max(1, req.get("per_frame", 2).asInt()));  // (4: the engine's most)
        game_timer.test_steps_left = std::max(0, req.get("steps", 1).asInt());
        answer_when(TestWait::kSteps, 0);
    } else if (cmd == "frames") {
        // {"wait": n}: answered n drawn frames from now. {"record": n}: with the time of each (fewer after "wait_s" s)
        if (req.isMember("record")) {
            m.frame_ms.clear();
            m.last_ms = 0.0;
            m.record = (size_t)std::min(20000, std::max(1, req["record"].asInt()));
            answer_when(TestWait::kRecord, 0);
        } else {
            answer_when(TestWait::kFrames, drawn_ + (uint64_t)std::max(1, req.get("wait", 1).asInt()));
        }
    } else if (cmd == "picture") {
        // {"path": ....png | .jpg}: the next frame, answered once the file is written
        Graphics* g = Graphics::Instance();
        if (g->queued_screenshot != 0) {
            throw std::runtime_error("a screenshot is being taken already");
        }
        g->queued_screenshot_path = req.get("path", "").asString();
        g->screenshot_mode = Graphics::kGameplay;
        g->pre_screenshot_media_mode_state = g->media_mode();
        g->queued_screenshot = 1;
        answer_when(TestWait::kPicture, 0);
    } else if (cmd == "camera_path") {
        // {"keys": [{"t": s, "pos", "target", "fov"}, ...], "loop"}: the view along these over the game's time
        need_level();
        std::vector<TestMotion::Key> path;
        for (const Json::Value& k : req["keys"]) {
            TestMotion::Key key = {k.get("t", 0.0).asFloat(), ReadVec(k["pos"], "pos"), ReadVec(k["target"], "target"), k.get("fov", 75.0).asFloat()};
            if (!path.empty() && key.t < path.back().t) {
                throw std::runtime_error("camera_path: the keys' times must go up");
            }
            path.push_back(key);
        }
        if (path.empty()) {
            throw std::runtime_error("camera_path: no keys");
        }
        ReleaseView();
        m.path = path;
        m.path_start = game_timer.game_time;
        m.path_loop = req.get("loop", false).asBool();
        HoldView(engine, req);
    } else if (cmd == "camera_follow") {
        // {"obj": id, "offset", "look", "fov", "turn"}: the view tied to a character ("turn": by where it faces)
        need_level();
        const int id = req.get("obj", -1).asInt();
        if (FindMovement(sg, id) == nullptr) {
            throw std::runtime_error("no such character");
        }
        const vec3 offset = ReadVec(req["offset"], "offset"), look = ReadVec(req["look"], "look");
        ReleaseView();
        m.follow = id;
        m.follow_turn = req.get("turn", false).asBool();
        m.follow_offset = offset;
        m.follow_look = look;
        engine->view_override_fov_ = req.get("fov", 60.0).asFloat();
        HoldView(engine, req);
    } else if (cmd == "camera") {
        Camera* camera = ActiveCameras::Get();
        out["pos"] = Vec(camera->GetPos());
        out["facing"] = Vec(camera->GetFacing());
        out["fov"] = camera->GetFOV();
        out["held"] = engine->view_override_;
        out["window"].append(Graphics::Instance()->window_dims[0]);
        out["window"].append(Graphics::Instance()->window_dims[1]);
    } else if (cmd == "press") {
        // {"key": SDL's name, "frames": n}: held for n frames as the keyboard sends it ("key": down and up in one frame,
        // which what looks once a frame never sees)
        const SDL_Scancode code = SDL_GetScancodeFromName(req.get("key", "").asString().c_str());
        if (code == SDL_SCANCODE_UNKNOWN) {
            throw std::runtime_error("no key of that name (SDL's names: Escape, Return, F1, V, Left Shift ...)");
        }
        const int frames = std::min(600, std::max(1, req.get("frames", 4).asInt()));
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_KEYDOWN;
        e.key.windowID = SDL_GetWindowID(Graphics::Instance()->sdl_window_);
        e.key.state = SDL_PRESSED;
        e.key.keysym.scancode = code;
        e.key.keysym.sym = SDL_GetKeyFromScancode(code);
        m.events.push_back({0, e});
        e.type = SDL_KEYUP;
        e.key.state = SDL_RELEASED;
        m.events.push_back({frames, e});
        answer_when(TestWait::kFrames, drawn_ + frames + 6);
    } else if (cmd == "pad") {
        // A controller that isn't there: {"plug": true} | {"button": n, "frames": n} (SDL's order: 0 A, 1 B, 2 X, 3 Y, 4 back, 6 start,
        // 9 LB, 10 RB, 11 up, 12 down, 13 left, 14 right) | {"axis": n, "value": -1..1} | {"unplug": true}
        // A device index shifts on unplug, so keep only the open handle.
        static SDL_Joystick* pads[4] = {};
        const unsigned index = req.get("index", 0).asUInt();
        if (index >= 4) throw std::runtime_error("invalid pad index");
        SDL_Joystick*& pad = pads[index];
        if (req.get("plug", false).asBool() && !pad) {
            const int which = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 6, 15, 0);
            if (which < 0) throw std::runtime_error(SDL_GetError());
            pad = SDL_JoystickOpen(which);
            if (!pad) {
                SDL_JoystickDetachVirtual(which);
                throw std::runtime_error("failed to open virtual pad");
            }
            SDL_JoystickSetVirtualAxis(pad, 4, -32768);
            SDL_JoystickSetVirtualAxis(pad, 5, -32768);
        } else if (req.get("unplug", false).asBool() && pad) {
            const auto instance = SDL_JoystickInstanceID(pad);
            SDL_JoystickClose(pad);
            pad = nullptr;
            for (int i = 0; i < SDL_NumJoysticks(); ++i) {
                if (SDL_JoystickGetDeviceInstanceID(i) == instance) {
                    SDL_JoystickDetachVirtual(i);
                    break;
                }
            }
        } else if (!pad) {
            throw std::runtime_error("no pad: plug it first");
        }
        SDL_Event e;
        SDL_zero(e);
        if (pad && req.isMember("axis")) {
            e.type = SDL_JOYAXISMOTION;
            e.jaxis.which = SDL_JoystickInstanceID(pad);
            e.jaxis.axis = (Uint8)req["axis"].asInt();
            e.jaxis.value = (Sint16)(std::max(-1.0f, std::min(1.0f, req.get("value", 0.0).asFloat())) * 32767.0f);
            m.events.push_back({0, e});
        }
        if (pad && req.isMember("button")) {
            const int frames = std::min(600, std::max(1, req.get("frames", 4).asInt()));
            e.type = SDL_JOYBUTTONDOWN;
            e.jbutton.which = SDL_JoystickInstanceID(pad);
            e.jbutton.button = (Uint8)req["button"].asInt();
            e.jbutton.state = SDL_PRESSED;
            m.events.push_back({0, e});
            e.type = SDL_JOYBUTTONUP;
            e.jbutton.state = SDL_RELEASED;
            m.events.push_back({frames, e});
            answer_when(TestWait::kFrames, drawn_ + frames + 6);
        }
        out["using"] = Input::Instance()->UsingController();
        out["kind"] = (int)Gamepad::KindOf(-1);
    } else if (cmd == "mouse") {
        // {"pos": [x, y] in the window, from the top left; "click": 1 left, 2 middle, 3 right; "wheel": n} | {"off": true}
        if (req.get("off", false).asBool()) {
            g_test_mouse = TestMouse();
            return true;
        }
        SDL_Event e;
        const Uint32 window = SDL_GetWindowID(Graphics::Instance()->sdl_window_);
        if (req["pos"].isArray() && req["pos"].size() == 2) {
            const float x = req["pos"][0].asFloat(), y = req["pos"][1].asFloat();
            SDL_zero(e);
            e.type = SDL_MOUSEMOTION;
            e.motion.windowID = window;
            e.motion.x = (int)x;
            e.motion.y = (int)y;
            e.motion.xrel = (int)(x - g_test_mouse.x);
            e.motion.yrel = (int)(y - g_test_mouse.y);
            g_test_mouse.on = true;
            g_test_mouse.x = x;
            g_test_mouse.y = y;
            m.events.push_back({0, e});
        }
        if (req.isMember("wheel")) {
            SDL_zero(e);
            e.type = SDL_MOUSEWHEEL;
            e.wheel.windowID = window;
            e.wheel.y = req["wheel"].asInt();
            m.events.push_back({2, e});
        }
        // Separate down/up calls let the test move the pointer while holding a button.
        if (req.isMember("click") || req.isMember("down") || req.isMember("up")) {
            SDL_zero(e);
            const bool release = req.isMember("up");
            e.type = release ? SDL_MOUSEBUTTONUP : SDL_MOUSEBUTTONDOWN;
            e.button.windowID = window;
            e.button.button = (Uint8)req[release ? "up" : req.isMember("down") ? "down"
                                                                               : "click"]
                                  .asInt();
            e.button.state = release ? SDL_RELEASED : SDL_PRESSED;
            e.button.clicks = 1;
            e.button.x = (int)g_test_mouse.x;
            e.button.y = (int)g_test_mouse.y;
            m.events.push_back({3, e});
            if (req.isMember("click")) {
                e.type = SDL_MOUSEBUTTONUP;
                e.button.state = SDL_RELEASED;
                m.events.push_back({3, e});
            }
        }
        answer_when(TestWait::kFrames, drawn_ + 14);
    } else if (cmd == "raycast") {
        // {"from", "to"} | {"pixel": [x, y]}: what is seen there | {"ground": [x, z]}
        need_level();
        vec3 from, to;
        if (req["pixel"].isArray() && req["pixel"].size() == 2) {
            Camera* camera = ActiveCameras::Get();
            from = camera->GetPos();
            to = from + camera->GetRayThroughPixel(req["pixel"][0].asInt(), Graphics::Instance()->window_dims[1] - req["pixel"][1].asInt()) * 2000.0f;
        } else if (req["ground"].isArray() && req["ground"].size() == 2) {
            from = vec3(req["ground"][0].asFloat(), 2000.0f, req["ground"][1].asFloat());
            to = from - vec3(0.0f, 4000.0f, 0.0f);
        } else {
            from = ReadVec(req["from"], "from");
            to = ReadVec(req["to"], "to");
        }
        vec3 point, normal;
        const btCollisionObject* hit = sg->bullet_world_->CheckRayCollision(from, to, &point, &normal);
        out["hit"] = hit != nullptr;
        if (hit != nullptr) {
            out["pos"] = Vec(point);
            out["normal"] = Vec(normal);
            out["distance"] = distance(from, point);
            const BulletObject* body = static_cast<const BulletObject*>(hit->getUserPointer());
            if (body != nullptr && body->owner_object != nullptr) {
                out["obj"] = body->owner_object->GetID();
                out["file"] = body->owner_object->obj_file;
                out["type"] = CStringFromEntityType(body->owner_object->GetType());
            }
        }
        vec3 at, away;
        int bone = -1;
        const int who = sg->CheckRayCollisionCharacters(from, to, &at, &away, &bone);
        if (who >= 0 && (hit == nullptr || distance(from, at) < distance(from, point))) {
            out["character"] = who;
            out["character_pos"] = Vec(at);
        }
    } else if (cmd == "objects") {
        // {"pos", "radius", "match": part of the file's path, "type", "limit"}: the level's objects, the nearest first
        need_level();
        const bool around = req["pos"].isArray();
        const vec3 pos = around ? ReadVec(req["pos"], "pos") : vec3(0.0f);
        const float radius = req.get("radius", 1e9).asFloat();
        const std::string match = req.get("match", "").asString(), type = req.get("type", "").asString();
        std::vector<std::pair<float, Object*>> found;
        std::map<std::string, int> types;
        for (Object* obj : sg->objects_) {
            const float away = around ? distance(obj->GetTranslation(), pos) : 0.0f;
            const std::string kind = CStringFromEntityType(obj->GetType());
            if (away > radius || (!match.empty() && obj->obj_file.find(match) == std::string::npos) || (!type.empty() && type != kind)) {
                continue;
            }
            ++types[kind];
            found.push_back({away, obj});
        }
        std::stable_sort(found.begin(), found.end(), [](const std::pair<float, Object*>& a, const std::pair<float, Object*>& b) { return a.first < b.first; });
        out["count"] = (int)found.size();
        out["types"] = Json::Value(Json::objectValue);
        for (const auto& t : types) {
            out["types"][t.first] = t.second;
        }
        out["objects"] = Json::Value(Json::arrayValue);
        const size_t limit = (size_t)std::max(0, req.get("limit", 20).asInt());
        for (size_t i = 0; i < found.size() && i < limit; ++i) {
            Json::Value o;
            o["id"] = found[i].second->GetID();
            o["type"] = CStringFromEntityType(found[i].second->GetType());
            o["file"] = found[i].second->obj_file;
            o["pos"] = Vec(found[i].second->GetTranslation());
            if (around) {
                o["distance"] = found[i].first;
            }
            out["objects"].append(o);
        }
    } else if (cmd == "config") {
        // {"set": {key: value}} as the settings menu does; {"get": [keys]}
        if (req["set"].isObject()) {
            for (const std::string& key : req["set"].getMemberNames()) {
                config.GetRef(key) = req["set"][key].asString();
            }
            config.ReloadStaticSettings();
            config.ReloadDynamicSettings();
        }
        out["values"] = Json::Value(Json::objectValue);
        for (const Json::Value& key : req["get"]) {
            std::string name = key.asString();
            out["values"][name] = config.HasKey(name) ? Json::Value(config[name].str()) : Json::Value();
        }
    } else if (cmd == "gpu_memory") {
        // {"path": file}: every block of graphics memory (Vulkan), as VMA's JSON
        const std::string text = UseVulkan() ? VkBackend::MemoryBlocks() : std::string();
        out["summary"] = UseVulkan() ? VkBackend::MemoryDescription() : std::string();
        out["bytes"] = (Json::UInt64)text.size();
        if (FILE* f = fopen(req.get("path", "").asString().c_str(), "wb")) {
            fwrite(text.data(), 1, text.size(), f);
            fclose(f);
        }
    } else if (cmd == "reload") {
        // {"what": "shaders" | "scripts"}: the files changed since they were read ("force": every shader)
        const std::string what = req.get("what", "shaders").asString();
        if (what == "shaders") {
            Shaders::Instance()->Reload(req.get("force", false).asBool());
        } else if (what == "scripts") {
            need_level();
            sg->SendMessageToAllObjects(OBJECT_MSG::RELOAD);
            sg->level->LiveUpdateCheck();
        } else {
            throw std::runtime_error("reload: shaders or scripts");
        }
    } else if (cmd == "eval") {
        // {"target": "level" | a level script's name | "menu" | a character's id, "expr" | "code"}: a script's value (code
        // answers with TestResult(value)); a compile error or an exception is this command's error
        const Json::Value& target = req["target"];
        ASContext* context = nullptr;
        if (target.isInt()) {
            MovementObject* mo = loaded ? FindMovement(sg, target.asInt()) : nullptr;
            context = mo != nullptr ? mo->as_context.get() : nullptr;
        } else if (target.asString() == "menu") {
            context = TestBridgeMenuContext();
        } else if (loaded) {
            context = sg->level->TestContext(target.asString() == "level" ? "" : target.asString());
        }
        if (context == nullptr) {
            throw std::runtime_error("no such script running: level, level_specific, gameplay, mod_level_hook, menu or a character's id");
        }
        g_has_result = false;
        g_result.clear();
        context->angelscript_error_string.clear();
        const std::string code = req.isMember("expr") ? "TestResult(" + req["expr"].asString() + ");" : req.get("code", "").asString();
        const int r = context->Execute(code);
        if (r != asEXECUTION_FINISHED) {
            std::string why = context->angelscript_error_string;
            if (r == asEXECUTION_EXCEPTION && context->ctx->GetExceptionString() != nullptr) {
                const asIScriptFunction* in = context->ctx->GetExceptionFunction();
                why += std::string("exception: ") + context->ctx->GetExceptionString() + (in != nullptr ? std::string(" in ") + in->GetName() : "") +
                       ", line " + std::to_string(context->ctx->GetExceptionLineNumber());
            }
            throw std::runtime_error(why.empty() ? "the script stopped, code " + std::to_string(r) : why);
        }
        if (g_has_result) {
            out["value"] = g_result;
        }
    } else {
        return false;
    }
    return true;
}
