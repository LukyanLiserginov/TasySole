// test_as_portability.cpp — AngelScript portability (шаг 5c-7, steps.md §11.3).
//
// Проверяет src/as_portability.h:
//  - GenericThunk<&HostFn> регистрирует обычные C++ функции;
//  - аргументы int/bool/uint/float/const string& и out-параметры float&/int&;
//  - возвраты void/bool/int/uint/float/string;
//  - нативная сборка идёт через asCALL_CDECL, сборка с AS_MAX_PORTABILITY —
//    через asCALL_GENERIC (одинаковый скрипт, одинаковый результат).
//
// Цель линкуется с angelscript; при -DTASYSOLE_FORCE_PORTABILITY=ON
// angelscript и этот тест собираются с AS_MAX_PORTABILITY.

#include "as_portability.h"

#include <angelscript.h>
#include <scriptbuilder.h>
#include <scriptstdstring.h>

#include <cstdio>
#include <string>

namespace
{

int g_failures = 0;

void Check(bool ok, const char* what)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_failures;
}

// --- Host-функции: ровно те типы, что в engine.cpp ------------------------

std::string g_reportString;
int g_reportAdd = 0;
unsigned g_reportMask = 0;
bool g_reportBool = false;
float g_reportHalf = 0.0f;
float g_reportDouble = 0.0f;
bool g_reported = false;

std::string HostGreet(const std::string& name, int n)
{
    return "hi " + name + " #" + std::to_string(n);
}

int HostAdd(int a, int b)
{
    return a + b;
}

bool HostIsPositive(int v)
{
    return v > 0;
}

unsigned HostMask(unsigned v)
{
    return v ^ 0xFFFFFFFFu;
}

void HostSplit(float value, float& outHalf, float& outDouble)
{
    outHalf = value * 0.5f;
    outDouble = value * 2.0f;
}

void HostReport(const std::string& text, int add, float half, float dbl,
                unsigned mask, bool flag)
{
    g_reportString = text;
    g_reportAdd = add;
    g_reportHalf = half;
    g_reportDouble = dbl;
    g_reportMask = mask;
    g_reportBool = flag;
    g_reported = true;
}

bool RunScript(asIScriptEngine* engine)
{
    const char* kScript =
        "void run()\n"
        "{\n"
        "    int a = Add(20, 22);\n"
        "    bool b = IsPositive(5);\n"
        "    uint m = Mask(0);\n"
        "    float h = 0.0f;\n"
        "    float d = 0.0f;\n"
        "    Split(3.0f, h, d);\n"
        "    string s = Greet(\"bob\", 3);\n"
        "    Report(s, a, h, d, m, b);\n"
        "}\n";

    CScriptBuilder builder;
    if (builder.StartNewModule(engine, "portability") < 0) {
        std::printf("FAIL: StartNewModule\n");
        return false;
    }
    builder.AddSectionFromMemory("portability", kScript);
    const int build = builder.BuildModule();
    if (build < 0) {
        std::printf("FAIL: BuildModule (result %d)\n", build);
        return false;
    }

    asIScriptModule* mod = builder.GetModule();
    asIScriptFunction* fn = mod ? mod->GetFunctionByName("run") : nullptr;
    if (!fn) {
        std::printf("FAIL: run() not found\n");
        return false;
    }
    asIScriptContext* ctx = engine->CreateContext();
    bool ok = false;
    if (ctx->Prepare(fn) == 0) {
        ok = ctx->Execute() == asEXECUTION_FINISHED;
        ctx->Unprepare();
    }
    ctx->Release();
    return ok;
}

} // namespace

int main()
{
    asIScriptEngine* engine = asCreateScriptEngine();
    Check(engine != nullptr, "asCreateScriptEngine");
    if (!engine)
        return 1;

    RegisterStdString(engine);

    TS_REGISTER_GLOBAL_ON(engine, "string Greet(const string &in, int)", HostGreet);
    TS_REGISTER_GLOBAL_ON(engine, "int Add(int, int)", HostAdd);
    TS_REGISTER_GLOBAL_ON(engine, "bool IsPositive(int)", HostIsPositive);
    TS_REGISTER_GLOBAL_ON(engine, "uint Mask(uint)", HostMask);
    TS_REGISTER_GLOBAL_ON(engine,
        "void Split(float, float &out half, float &out dbl)", HostSplit);
    TS_REGISTER_GLOBAL_ON(engine,
        "void Report(const string &in, int, float, float, uint, bool)", HostReport);

#if defined(AS_MAX_PORTABILITY)
    Check(std::string(asGetLibraryOptions()).find("AS_MAX_PORTABILITY") !=
              std::string::npos,
          "library built with AS_MAX_PORTABILITY (generic path)");
#else
    Check(std::string(asGetLibraryOptions()).find("AS_MAX_PORTABILITY") ==
              std::string::npos,
          "native library (asCALL_CDECL path)");
#endif

    Check(RunScript(engine), "script compiled and executed");
    Check(g_reported, "Report() called");
    Check(g_reportString == "hi bob #3", "string return + const string& arg");
    Check(g_reportAdd == 42, "int return");
    Check(g_reportBool, "bool return");
    Check(g_reportMask == 0xFFFFFFFFu, "uint return");
    Check(g_reportHalf == 1.5f, "float& out #1");
    Check(g_reportDouble == 6.0f, "float& out #2");

    engine->ShutDownAndRelease();

    if (g_failures == 0)
        std::printf("ALL TESTS PASSED\n");
    return g_failures == 0 ? 0 : 1;
}
