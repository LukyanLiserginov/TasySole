// Хост-тест хука onLevelLoaded() (Phase 5c-6a, TDD §8.1/§8.9/§10.2):
//  - хук вызывается при первой загрузке стартового уровня и после
//    каждого успешного LoadLevel();
//  - без функции onLevelLoaded() ошибок нет;
//  - неверная сигнатура — предупреждение в as_log.txt, функция игнорируется;
//  - рекурсивный LoadLevel() внутри хука — ошибка, уровень не меняется.
//
// Headless: FrameBuffer без Init() (окно SDL не нужно), картриджи
// пишутся рядом с exe (каталог сборки).
//
// SDL_MAIN_HANDLED обязателен: иначе SDL_main.h на Win32 переименовывает
// main в SDL_main (LNK2019) — см. src/main.cpp.
#define SDL_MAIN_HANDLED

#include "engine.h"
#include "framebuffer.h"

#include <angelscript.h>

#include <fstream>
#include <sstream>
#include <string>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    if (ok) {
        std::printf("PASS: %s\n", what);
    } else {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

bool WriteFile(const std::string& path, const std::string& text)
{
    std::ofstream f(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!f)
        return false;
    f.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(f);
}

std::string ReadFile(const std::string& path)
{
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f)
        return std::string();
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Глобалы модуля из C++ в AngelScript 2.38 не читаются напрямую
// (нет API доступа к переменным модуля): состояние считываем через
// getter-функции скрипта с out-параметром (паттерн test_script_types).
// Контекст создаём от движка функции (fn->GetEngine()) — свой, отдельно
// от контекстов хоста; между кадрами контексты хоста свободны.
template <typename T>
T CallScript(const ScriptEngineHost& host, const char* fnName, T fallback)
{
    asIScriptModule* m = host.Module();
    if (!m)
        return fallback;
    asIScriptFunction* fn = m->GetFunctionByName(fnName);
    if (!fn)
        return fallback;
    asIScriptContext* ctx = fn->GetEngine()->CreateContext();
    if (!ctx)
        return fallback;
    T value = fallback;
    if (ctx->Prepare(fn) == 0) {
        ctx->SetArgAddress(0, &value);
        const int res = ctx->Execute();
        ctx->Unprepare();
        if (res != asEXECUTION_FINISHED)
            value = fallback;
    } else {
        ctx->Unprepare();
    }
    ctx->Release();
    return value;
}

int CallInt(const ScriptEngineHost& host, const char* fnName)
{
    return CallScript<int>(host, fnName, -999999);
}

bool CallBool(const ScriptEngineHost& host, const char* fnName)
{
    return CallScript<bool>(host, fnName, false);
}

const char* kLevelFile =
    "__map__\n"
    "111\n"
    "1.1\n"
    "111\n";

// Картридж с хуком: считает вызовы и запоминает generation.
const char* kCartridgeWithHook =
    "__meta__\n"
    "title: t\n"
    "api: 1\n"
    "\n"
    "__levels__\n"
    "start = a\n"
    "a = onlevel_a.tslvl\n"
    "b = onlevel_b.tslvl\n"
    "\n"
    "__code__\n"
    "int hookCalls = 0;\n"
    "int lastGen = -1;\n"
    "\n"
    "void onLevelLoaded()\n"
    "{\n"
    "    hookCalls = hookCalls + 1;\n"
    "    lastGen = GetLevelGeneration();\n"
    "}\n"
    "\n"
    "void GetHookCalls(int &out v)\n"
    "{\n"
    "    v = hookCalls;\n"
    "}\n"
    "\n"
    "void GetLastGen(int &out v)\n"
    "{\n"
    "    v = lastGen;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

// Картридж БЕЗ хука.
const char* kCartridgeNoHook =
    "__meta__\n"
    "title: t\n"
    "api: 1\n"
    "\n"
    "__levels__\n"
    "start = a\n"
    "a = onlevel_nohook_a.tslvl\n"
    "b = onlevel_nohook_b.tslvl\n"
    "\n"
    "__code__\n"
    "int hookCalls = 0;\n"
    "\n"
    "void GetHookCalls(int &out v)\n"
    "{\n"
    "    v = hookCalls;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

// Неверная сигнатура: параметр — предупреждение и игнор.
const char* kCartridgeBadSig =
    "__meta__\n"
    "title: t\n"
    "api: 1\n"
    "\n"
    "__levels__\n"
    "start = a\n"
    "a = onlevel_bad_a.tslvl\n"
    "b = onlevel_bad_b.tslvl\n"
    "\n"
    "__code__\n"
    "int hookCalls = 0;\n"
    "\n"
    "void onLevelLoaded(int x)\n"
    "{\n"
    "    hookCalls = hookCalls + 1;\n"
    "}\n"
    "\n"
    "void GetHookCalls(int &out v)\n"
    "{\n"
    "    v = hookCalls;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

// Рекурсия: хук сам вызывает LoadLevel — движок должен отклонить.
const char* kCartridgeRecursive =
    "__meta__\n"
    "title: t\n"
    "api: 1\n"
    "\n"
    "__levels__\n"
    "start = a\n"
    "a = onlevel_rec_a.tslvl\n"
    "b = onlevel_rec_b.tslvl\n"
    "\n"
    "__code__\n"
    "bool recOk = true;\n"
    "int hookCalls = 0;\n"
    "\n"
    "void onLevelLoaded()\n"
    "{\n"
    "    hookCalls = hookCalls + 1;\n"
    "    recOk = LoadLevel(\"b\");\n"
    "}\n"
    "\n"
    "void GetHookCalls(int &out v)\n"
    "{\n"
    "    v = hookCalls;\n"
    "}\n"
    "\n"
    "void GetRecOk(bool &out v)\n"
    "{\n"
    "    v = recOk;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

} // namespace

int main()
{
    // as_log.txt пересоздаётся при каждом Init — проверяем после каждого.
    const std::string logPath = "as_log.txt";

    // --- С1: хук вызывается при старте и после LoadLevel ---
    {
        const bool written = WriteFile("onlevel_hook.tsrc", kCartridgeWithHook)
            && WriteFile("onlevel_a.tslvl", kLevelFile)
            && WriteFile("onlevel_b.tslvl", kLevelFile);
        Check(written, "S1: запись картриджа и уровней");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("onlevel_hook.tsrc", buffer),
                  "S1: Init с хуком");
            if (host.HasModule()) {
                Check(host.GetLevelName() == "a", "S1: стартовый уровень 'a'");
                Check(CallInt(host, "GetHookCalls") == 1,
                      "S1: хук вызван при стартовой загрузке");
                Check(CallInt(host, "GetLastGen") == 1,
                      "S1: generation == 1 после старта");
                Check(host.LoadLevel("b"), "S1: LoadLevel('b')");
                Check(host.GetLevelName() == "b", "S1: активный уровень 'b'");
                Check(CallInt(host, "GetHookCalls") == 2,
                      "S1: хук вызван после LoadLevel");
                Check(CallInt(host, "GetLastGen") == 2,
                      "S1: generation == 2 после перехода");
            }
            host.Shutdown();
        }
    }

    // --- С2: без хука ошибок нет ---
    {
        const bool written = WriteFile("onlevel_nohook.tsrc", kCartridgeNoHook)
            && WriteFile("onlevel_nohook_a.tslvl", kLevelFile)
            && WriteFile("onlevel_nohook_b.tslvl", kLevelFile);
        Check(written, "S2: запись картриджа и уровней");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("onlevel_nohook.tsrc", buffer),
                  "S2: Init без хука");
            if (host.HasModule()) {
                Check(host.LoadLevel("b"), "S2: LoadLevel('b') без хука");
                Check(CallInt(host, "GetHookCalls") == 0,
                      "S2: счётчик не тронут");
            }
            host.Shutdown();
        }
        const std::string log = ReadFile(logPath);
        Check(log.find("onLevelLoaded") == std::string::npos,
              "S2: в as_log.txt нет упоминаний onLevelLoaded");
    }

    // --- С3: неверная сигнатура — предупреждение, игнор ---
    {
        const bool written = WriteFile("onlevel_bad.tsrc", kCartridgeBadSig)
            && WriteFile("onlevel_bad_a.tslvl", kLevelFile)
            && WriteFile("onlevel_bad_b.tslvl", kLevelFile);
        Check(written, "S3: запись картриджа и уровней");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("onlevel_bad.tsrc", buffer),
                  "S3: Init с неверной сигнатурой хука");
            if (host.HasModule()) {
                Check(host.LoadLevel("b"), "S3: LoadLevel работает");
                Check(CallInt(host, "GetHookCalls") == 0,
                      "S3: хук с параметром не вызывается");
            }
            host.Shutdown();
        }
        const std::string log = ReadFile(logPath);
        Check(log.find("onLevelLoaded() must be") != std::string::npos,
              "S3: предупреждение о сигнатуре в as_log.txt");
    }

    // --- С4: рекурсивный LoadLevel внутри хука — ошибка ---
    {
        const bool written = WriteFile("onlevel_rec.tsrc", kCartridgeRecursive)
            && WriteFile("onlevel_rec_a.tslvl", kLevelFile)
            && WriteFile("onlevel_rec_b.tslvl", kLevelFile);
        Check(written, "S4: запись картриджа и уровней");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("onlevel_rec.tsrc", buffer),
                  "S4: Init с рекурсивным хуком");
            if (host.HasModule()) {
                // Стартовая загрузка: хук вызвал LoadLevel('b') — отклонено,
                // уровень остаётся 'a'.
                Check(host.GetLevelName() == "a",
                      "S4: после стартового хука уровень не сменился");
                Check(CallBool(host, "GetRecOk") == false,
                      "S4: рекурсивный LoadLevel вернул false");
                Check(CallInt(host, "GetHookCalls") == 1,
                      "S4: хук вызван один раз при старте");
                Check(host.LoadLevel("b"), "S4: внешний LoadLevel('b') работает");
                Check(host.GetLevelName() == "b", "S4: активный уровень 'b'");
                Check(CallInt(host, "GetHookCalls") == 2,
                      "S4: хук вызван после внешнего перехода");
            }
            host.Shutdown();
        }
        const std::string log = ReadFile(logPath);
        Check(log.find("recursive LoadLevel") != std::string::npos,
              "S4: ошибка о рекурсии в as_log.txt");
    }

    // --- С5: картридж без уровней (fallback-карта) — хук тоже вызывается ---
    {
        const char* fallback =
            "__meta__\n"
            "title: t\n"
            "api: 1\n"
            "\n"
            "__map__\n"
            "111\n"
            "1.1\n"
            "111\n"
            "\n"
            "__code__\n"
            "int hookCalls = 0;\n"
            "\n"
            "void onLevelLoaded()\n"
            "{\n"
            "    hookCalls = hookCalls + 1;\n"
            "}\n"
            "\n"
            "void GetHookCalls(int &out v)\n"
            "{\n"
            "    v = hookCalls;\n"
            "}\n"
            "\n"
            "void update(float dt)\n"
            "{\n"
            "}\n";
        const bool written = WriteFile("onlevel_fb.tsrc", fallback);
        Check(written, "S5: запись fallback-картриджа");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("onlevel_fb.tsrc", buffer),
                  "S5: Init картриджа без уровней");
            if (host.HasModule()) {
                Check(CallInt(host, "GetHookCalls") == 1,
                      "S5: хук вызван при fallback-карте");
            }
            host.Shutdown();
        }
    }

    if (g_failures == 0)
        std::printf("ALL TESTS PASSED\n");
    return g_failures == 0 ? 0 : 1;
}

