// Песочница AngelScript (шаг 5c-7b, TDD §12.1):
//  - бюджет инструкций: бесконечный цикл в update() abortится в пределах
//    бюджета (asEXECUTION_ABORTED), а следующий кадр работает после
//    Unprepare();
//  - бюджет из __meta__ budget учитывается (малый бюджет abortит цикл,
//    который уложился бы в дефолтный);
//  - память: выделение больше пула (~4 МБ) падает чисто (скриптовый
//    exception, пойманный try/catch), движок продолжает работать;
//  - стек: глубокая рекурсия — VM-ошибка (stack overflow), движок жив;
//  - реальный картридж main.tsrc работает без изменений.
//
// Headless: FrameBuffer без Init() (окно SDL не нужно), картриджи
// пишутся рядом с exe (каталог сборки). Реальный картридж приходит
// как argv[1] (путь к main.tsrc исходников).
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

bool CallBool(const ScriptEngineHost& host, const char* fnName)
{
    return CallScript<bool>(host, fnName, false);
}

// Есть ли функция в модуле картриджа (проверка, что скрипт скомпилирован
// и хост не откатился на демо-карту).
bool HasFn(const ScriptEngineHost& host, const char* fnName)
{
    asIScriptModule* m = host.Module();
    return m && m->GetFunctionByName(fnName) != nullptr;
}

// Вызвать void-функцию на своём контексте; возвращает результат
// выполнения (asEXECUTION_FINISHED = 0).
int CallVoid(const ScriptEngineHost& host, const char* fnName)
{
    asIScriptModule* m = host.Module();
    if (!m)
        return -1;
    asIScriptFunction* fn = m->GetFunctionByName(fnName);
    if (!fn)
        return -1;
    asIScriptContext* ctx = fn->GetEngine()->CreateContext();
    if (!ctx)
        return -1;
    int res = -1;
    if (ctx->Prepare(fn) == 0) {
        res = ctx->Execute();
        ctx->Unprepare();
    } else {
        ctx->Unprepare();
    }
    ctx->Release();
    return res;
}

// S1: бесконечный цикл в update(). Первый кадр abortится бюджетом,
// второй — работает (флаг tripped уже выставлен).
const char* kCartridgeLoop =
    "__meta__\n"
    "title: sandbox-loop\n"
    "api: 1\n"
    "\n"
    "__code__\n"
    "bool tripped = false;\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "    if (!tripped)\n"
    "    {\n"
    "        tripped = true;\n"
    "        while (true)\n"
    "        {\n"
    "        }\n"
    "    }\n"
    "}\n"
    "\n"
    "void GetTripped(bool &out v)\n"
    "{\n"
    "    v = tripped;\n"
    "}\n";

// S2: малый бюджет из __meta__ — цикл, укладывающийся в дефолтный
// бюджет (100 000 итераций < 1 000 000), abortится при budget: 1000.
const char* kCartridgeSmallBudget =
    "__meta__\n"
    "title: sandbox-small\n"
    "api: 1\n"
    "budget: 1000\n"
    "\n"
    "__code__\n"
    "void update(float dt)\n"
    "{\n"
    "    int i = 0;\n"
    "    while (i < 100000)\n"
    "    {\n"
    "        i = i + 1;\n"
    "    }\n"
    "}\n";

// S3: выделение больше пула (~4 МБ) — 3 млн int = 12 МБ. Падает чисто
// (скриптовый exception из host-функции, пойманный try/catch).
const char* kCartridgeMem =
    "__meta__\n"
    "title: sandbox-mem\n"
    "api: 1\n"
    "\n"
    "__code__\n"
    "bool allocFailed = false;\n"
    "\n"
    "void TryAlloc()\n"
    "{\n"
    "    try\n"
    "    {\n"
    "        int[] big;\n"
    "        big.resize(3000000);\n"
    "    }\n"
    "    catch\n"
    "    {\n"
    "        allocFailed = true;\n"
    "    }\n"
    "}\n"
    "\n"
    "void GetAllocFailed(bool &out v)\n"
    "{\n"
    "    v = allocFailed;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

// S4: глубокая рекурсия — VM-ошибка (stack overflow), поймана try/catch.
const char* kCartridgeRec =
    "__meta__\n"
    "title: sandbox-rec\n"
    "api: 1\n"
    "\n"
    "__code__\n"
    "bool recFailed = false;\n"
    "\n"
    "void Rec(int n)\n"
    "{\n"
    "    if (n < 1)\n"
    "        return;\n"
    "    Rec(n - 1);\n"
    "}\n"
    "\n"
    "void TryRecurse()\n"
    "{\n"
    "    try\n"
    "    {\n"
    "        Rec(100000);\n"
    "    }\n"
    "    catch\n"
    "    {\n"
    "        recFailed = true;\n"
    "    }\n"
    "}\n"
    "\n"
    "void GetRecFailed(bool &out v)\n"
    "{\n"
    "    v = recFailed;\n"
    "}\n"
    "\n"
    "void update(float dt)\n"
    "{\n"
    "}\n";

} // namespace

int main(int argc, char** argv)
{
    const char* realTsrc = argc > 1 ? argv[1] : nullptr;

    // S1: бесконечный цикл — abort в пределах бюджета, следующий кадр работает.
    {
        const bool written = WriteFile("sandbox_loop.tsrc", kCartridgeLoop);
        Check(written, "S1: запись картриджа с бесконечным циклом");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("sandbox_loop.tsrc", buffer), "S1: Init");
            Check(HasFn(host, "GetTripped"), "S1: картридж скомпилирован");
            if (host.HasModule()) {
                const bool first = host.RunUpdate(0.016f);
                Check(!first, "S1: первый кадр abortится (бюджет)");
                Check(host.BudgetTicks() >= 1000000,
                      "S1: abort произошёл в пределах бюджета");
                const bool second = host.RunUpdate(0.016f);
                Check(second, "S1: следующий кадр работает после Unprepare");
                Check(CallBool(host, "GetTripped"), "S1: флаг tripped выставлен");
            }
            host.Shutdown();
        }
    }

    // S2: бюджет из __meta__ budget учитывается.
    {
        const bool written = WriteFile("sandbox_small.tsrc", kCartridgeSmallBudget);
        Check(written, "S2: запись картриджа с budget: 1000");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("sandbox_small.tsrc", buffer), "S2: Init");
            Check(HasFn(host, "update"), "S2: картридж скомпилирован");
            if (host.HasModule()) {
                const bool aborted = !host.RunUpdate(0.016f);
                Check(aborted, "S2: цикл abortится при малом бюджете");
                Check(host.BudgetTicks() < 1000000,
                      "S2: abort раньше дефолтного бюджета");
            }
            host.Shutdown();
        }
    }

    // S3: выделение больше пула — чисто, движок жив.
    {
        const bool written = WriteFile("sandbox_mem.tsrc", kCartridgeMem);
        Check(written, "S3: запись картриджа с перебором пула");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("sandbox_mem.tsrc", buffer), "S3: Init");
            Check(HasFn(host, "TryAlloc"), "S3: картридж скомпилирован");
            if (host.HasModule()) {
                Check(CallVoid(host, "TryAlloc") == asEXECUTION_FINISHED,
                      "S3: TryAlloc завершается (exception пойман)");
                Check(CallBool(host, "GetAllocFailed"),
                      "S3: выделение больше пула упало в catch");
                Check(host.RunUpdate(0.016f), "S3: движок продолжает работать");
            }
            host.Shutdown();
        }
    }

    // S4: глубокая рекурсия — VM-ошибка, движок жив.
    {
        const bool written = WriteFile("sandbox_rec.tsrc", kCartridgeRec);
        Check(written, "S4: запись картриджа с глубокой рекурсией");
        if (written) {
            FrameBuffer buffer;
            ScriptEngineHost host;
            Check(host.Init("sandbox_rec.tsrc", buffer), "S4: Init");
            Check(HasFn(host, "TryRecurse"), "S4: картридж скомпилирован");
            if (host.HasModule()) {
                Check(CallVoid(host, "TryRecurse") == asEXECUTION_FINISHED,
                      "S4: TryRecurse завершается (exception пойман)");
                Check(CallBool(host, "GetRecFailed"),
                      "S4: рекурсия упала в catch (stack overflow)");
                Check(host.RunUpdate(0.016f), "S4: движок продолжает работать");
            }
            host.Shutdown();
        }
    }

    // S5: реальный картридж main.tsrc работает без изменений.
    if (realTsrc) {
        FrameBuffer buffer;
        ScriptEngineHost host;
        Check(host.Init(realTsrc, buffer), "S5: Init реального картриджа");
        Check(HasFn(host, "update"), "S5: картридж скомпилирован");
        if (host.HasModule()) {
            bool framesOk = true;
            for (int i = 0; i < 10; ++i)
                framesOk = framesOk && host.RunUpdate(0.016f);
            Check(framesOk, "S5: 10 кадров update() без abort");
            Check(host.RunDraw(), "S5: draw() работает");
        }
        host.Shutdown();
    }

    if (g_failures == 0)
        std::printf("ALL TESTS PASSED\n");
    return g_failures == 0 ? 0 : 1;
}
