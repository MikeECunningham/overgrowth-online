// Standalone ABI regression test. Link with the bundled AngelScript static
// library using the same optimization flags and architecture as the client.
#include <angelscript.h>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "Check failed at line %d: %s\n", __LINE__, #cond); std::abort(); } } while (0)

namespace {
struct Actor {
    unsigned id;
    float amount(float a, int b) const { return id + a * b; }
    virtual double measure(double a, asQWORD b, float c) const { return id + a + b + c; }
    virtual ~Actor() = default;
};
struct Vector {
    float x, y, z;
};
struct Values {
    asQWORD a, b, c;
};
float zero() { return 2.5f; }
float sum(float x, float y, float z) { return x + y + z; }
asQWORD wide(asQWORD x, const int& y, double scale) { return x + asQWORD(y * scale); }
double many(int a, double b, float c, int d, double e, asQWORD f, int g) { return a+b+c+d+e+f+g; }
Vector direction(float x, float y, float z) { return Vector{x, y, z}; }
Values values(int n, float x, asQWORD y) { return Values{asQWORD(n), asQWORD(x), y}; }
int first(const Actor* a, unsigned x) { return a->id + x; }
int last(float n, asQWORD x, const Actor* a) { return int(n * x) + a->id; }
void message(const asSMessageInfo* m, void*) { std::fprintf(stderr, "%d: %s\n", m->row, m->message); }
}

int main() {
    auto* e = asCreateScriptEngine();
    CHECK(e);
    CHECK(e->SetMessageCallback(asFUNCTION(message), nullptr, asCALL_CDECL) >= 0);
    CHECK(e->RegisterObjectType("Actor", 0, asOBJ_REF | asOBJ_NOCOUNT) >= 0);
    Actor actor;
    actor.id = 12;
    CHECK(e->RegisterGlobalProperty("Actor actor", &actor) >= 0);
    CHECK(e->RegisterObjectMethod("Actor", "float amount(float, int) const", asMETHOD(Actor, amount), asCALL_THISCALL) >= 0);
    CHECK(e->RegisterObjectMethod("Actor", "double measure(double, uint64, float) const", asMETHOD(Actor, measure), asCALL_THISCALL) >= 0);
    CHECK(e->RegisterObjectMethod("Actor", "int first(uint) const", asFUNCTION(first), asCALL_CDECL_OBJFIRST) >= 0);
    CHECK(e->RegisterObjectMethod("Actor", "int last(float, uint64) const", asFUNCTION(last), asCALL_CDECL_OBJLAST) >= 0);
    CHECK(e->RegisterObjectType("Vector", sizeof(Vector), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS | asOBJ_APP_CLASS_ALLFLOATS) >= 0);
    CHECK(e->RegisterObjectProperty("Vector", "float x", asOFFSET(Vector, x)) >= 0);
    CHECK(e->RegisterObjectProperty("Vector", "float y", asOFFSET(Vector, y)) >= 0);
    CHECK(e->RegisterObjectProperty("Vector", "float z", asOFFSET(Vector, z)) >= 0);
    CHECK(e->RegisterObjectType("Values", sizeof(Values), asOBJ_VALUE | asOBJ_POD | asOBJ_APP_CLASS | asOBJ_APP_CLASS_ALLINTS) >= 0);
    CHECK(e->RegisterObjectProperty("Values", "uint64 a", asOFFSET(Values, a)) >= 0);
    CHECK(e->RegisterObjectProperty("Values", "uint64 b", asOFFSET(Values, b)) >= 0);
    CHECK(e->RegisterObjectProperty("Values", "uint64 c", asOFFSET(Values, c)) >= 0);
    CHECK(e->RegisterGlobalFunction("float zero()", asFUNCTION(zero), asCALL_CDECL) >= 0);
    CHECK(e->RegisterGlobalFunction("float sum(float,float,float)", asFUNCTION(sum), asCALL_CDECL) >= 0);
    CHECK(e->RegisterGlobalFunction("uint64 wide(uint64,const int &in,double)", asFUNCTION(wide), asCALL_CDECL) >= 0);
    CHECK(e->RegisterGlobalFunction("double many(int,double,float,int,double,uint64,int)", asFUNCTION(many), asCALL_CDECL) >= 0);
    CHECK(e->RegisterGlobalFunction("Vector direction(float,float,float)", asFUNCTION(direction), asCALL_CDECL) >= 0);
    CHECK(e->RegisterGlobalFunction("Values values(int,float,uint64)", asFUNCTION(values), asCALL_CDECL) >= 0);
    auto* module = e->GetModule("test", asGM_ALWAYS_CREATE);
    CHECK(module->AddScriptSection("routes", R"AS(
        int check() {
            for (int i = 0; i < 400; ++i) {
                if (sum(1.25f, -0.5f, zero()) != 3.25f) return 1;
                if (wide(0x100000001, 6, 0.5) != 0x100000004) return 2;
                if (actor.first(5) != 17 || actor.last(2.5f, 8) != 32) return 3;
                if (actor.amount(1.5f, -2) != 9 || actor.measure(0.5, 18, 0.25f) != 30.75) return 4;
                if (many(1,2,3,4,5,6,7) != 28) return 5;
                Vector v = direction(i, -2, 0.5f);
                if (v.x != i || v.y != -2 || v.z != 0.5f) return 6;
                Values w = values(i, 3.5f, 0x76543210ABCDEF12);
                if (w.a != uint64(i) || w.b != 3 || w.c != 0x76543210ABCDEF12) return 7;
            }
            return 0;
        }
    )AS") >= 0);
    CHECK(module->Build() >= 0);
    auto* ctx = e->CreateContext();
    CHECK(ctx->Prepare(module->GetFunctionByDecl("int check()")) >= 0);
    CHECK(ctx->Execute() == asEXECUTION_FINISHED);
    int result = int(ctx->GetReturnDWord());
    ctx->Release();
    e->ShutDownAndRelease();
    std::printf("Native binding checks returned %d\n", result);
    return result;
}
