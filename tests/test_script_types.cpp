// Типы AngelScript в скрипте: массивы (int[], string[]) и словарь
// dictionary — headless, без SDL: движок + string + array + dictionary +
// CScriptBuilder. Проверяет, что эти типы компилируются и работают в
// скрипте картриджа. Массивы в AngelScript 2.38 — НЕ встроенный тип:
// шаблон array<T> регистрирует add-on scriptarray
// (RegisterScriptArray(engine, true)). Словарь — add-on scriptdictionary:
// обычный (не шаблонный) тип dictionary, ключ всегда string, значение
// любого типа; out-параметры пишутся как `int &out x`. Оба add-on'а —
// после scriptstdstring.
#include <angelscript.h>
#include <scriptbuilder.h>
#include <scriptarray.h>
#include <scriptdictionary.h>
#include <scriptstdstring.h>

#include "as_portability.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void Check(bool ok, const char* what)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

const char* kCode = R"as(
// Массивы: int[] и string[].
int SumArray(int[] a)
{
    int s = 0;
    for (uint i = 0; i < a.length(); i++)
        s += a[i];
    return s;
}

string JoinArr(string[] a, string sep)
{
    string r = "";
    for (uint i = 0; i < a.length(); i++) {
        if (i > 0)
            r += sep;
        r += a[i];
    }
    return r;
}

// Словарь: обычный тип dictionary (не шаблон), ключ всегда string,
// значение любого типа. getKeys() возвращает array<string>; значение
// достаём через get(key, v) — дик-тип ? принимает любой тип v.
int DictTotal(dictionary d)
{
    int s = 0;
    array<string> keys = d.getKeys();
    for (uint i = 0; i < keys.length(); i++)
    {
        int v = 0;
        if (d.get(keys[i], v))
            s += v;
    }
    return s;
}

void Run(int &out sumArr, int &out dictTotal, string &out joined,
         int &out idsLen, int &out idsSum)
{
    int[] arr = {10, 20, 30};
    arr.resize(4);
    arr[3] = 40;
    sumArr = SumArray(arr);

    dictionary d;
    d["hp"] = 5;
    d["ammo"] = 12;
    dictTotal = DictTotal(d);

    string[] names = {"a", "b", "c"};
    joined = JoinArr(names, "-");

    // Host-функция возвращает int array по значению (как
    // NearestEntities в движке): длина и сумма элементов.
    int[] ids = TestNearest("guard", 2.5, 1.5, 10.0);
    idsLen = ids.length();
    idsSum = SumArray(ids);
    int[] none = TestNearest("key", 0.0, 0.0, 0.0);
    if (none.length() != 0)
        idsSum = -1; // пустой массив от host-функции должен быть пустым
}
)as";

void AsMessageCb(void* ctx)
{
    const asSMessageInfo& m = *(const asSMessageInfo*)ctx;
    std::fprintf(stderr, "[as] %s:%d: %s\n",
                 m.section ? m.section : "?", m.row, m.message);
}

// Host-функция, возвращающая handle массива (паттерн NearestEntities):
// "guard" с maxDist >= 1.0 -> {1, 2}, иначе пустой массив.
// array<T> — референцируемый объект: host-функция возвращает CScriptArray*,
// refCount уже учтён конструктором.
static CScriptArray* HostTestNearest(const std::string& type, float,
                                      float, float maxDist)
{
    std::vector<int> r;
    if (type == "guard" && maxDist >= 1.0f) {
        r.push_back(1);
        r.push_back(2);
    }
    asIScriptContext* ctx = asGetActiveContext();
    if (!ctx)
        return nullptr;
    asIScriptEngine* engine = ctx->GetEngine();
    asITypeInfo* t = engine->GetTypeInfoByDecl("array<int>");
    CScriptArray* arr = CScriptArray::Create(t, (asUINT)r.size());
    for (asUINT i = 0; i < (asUINT)r.size(); ++i)
        arr->SetValue(i, &r[i]);
    return arr;
}

} // namespace

int main()
{
    asIScriptEngine* engine = asCreateScriptEngine();
    if (!engine) {
        std::fprintf(stderr, "asCreateScriptEngine failed\n");
        return 1;
    }
    RegisterStdString(engine);
    // Массивы: в 2.38 тип array<T> даёт add-on scriptarray; без него
    // int[]/string[] и array<string> (getKeys словаря) не парсятся.
    RegisterScriptArray(engine, true);
    RegisterScriptDictionary(engine);
    // Вывод ошибок компиляции в stderr.
    engine->SetMessageCallback(asFunctionPtr(&AsMessageCb), nullptr, asCALL_CDECL);
    // Handle массива как возвращаемый тип host-функции (паттерн
    // NearestEntities): array<int>@ (addon scriptarray). Через
    // TS_REGISTER_GLOBAL_ON — при AS_MAX_PORTABILITY уходит в generic-путь.
    TS_REGISTER_GLOBAL_ON(engine,
        "array<int>@ TestNearest(const string &in, float, float, float)",
        HostTestNearest);

    CScriptBuilder builder;
    if (builder.StartNewModule(engine, "types_test") < 0) {
        std::fprintf(stderr, "StartNewModule failed\n");
        engine->ShutDownAndRelease();
        return 1;
    }
    if (builder.AddSectionFromMemory("types.as", kCode,
                                   (unsigned)std::strlen(kCode)) < 0) {
        std::fprintf(stderr, "AddSectionFromMemory failed\n");
        engine->ShutDownAndRelease();
        return 1;
    }
    const int br = builder.BuildModule();
    if (br != 0) {
        std::fprintf(stderr, "BuildModule failed: %d\n", br);
        const char* names[] = {"dictionary", "dictionaryIter",
                              "dictionaryValue", "array<string>", "string"};
        for (const char* n : names) {
            asITypeInfo* t = engine->GetTypeInfoByDecl(n);
            std::fprintf(stderr, "  type %-16s: %s\n", n, t ? "ok" : "MISSING");
        }
        engine->ShutDownAndRelease();
        return 1;
    }

    asIScriptModule* module = builder.GetModule();
    asIScriptFunction* fn = module->GetFunctionByName("Run");
    if (!fn) {
        std::fprintf(stderr, "function Run not found\n");
        engine->ShutDownAndRelease();
        return 1;
    }

    asIScriptContext* ctx = engine->CreateContext();
    if (!ctx) {
        std::fprintf(stderr, "CreateContext failed\n");
        module->Discard();
        engine->ShutDownAndRelease();
        return 1;
    }
    int sumArr = -1;
    int dictTotal = -1;
    std::string joined; // C++-тип типа string — std::string
    int idsLen = -1;
    int idsSum = -1;
    if (ctx->Prepare(fn) != 0) {
        std::fprintf(stderr, "Prepare failed\n");
        ctx->Release();
        module->Discard();
        engine->ShutDownAndRelease();
        return 1;
    }
    // out-параметры: адрес C++-передаваемой переменной (для string —
    // std::string, C++-тип типа string в scriptstdstring).
    ctx->SetArgAddress(0, &sumArr);
    ctx->SetArgAddress(1, &dictTotal);
    ctx->SetArgAddress(2, &joined);
    ctx->SetArgAddress(3, &idsLen);
    ctx->SetArgAddress(4, &idsSum);
    const int r = ctx->Execute();
    ctx->Unprepare();
    ctx->Release();
    module->Discard();
    engine->ShutDownAndRelease();

    Check(r == asEXECUTION_FINISHED, "Run() executed");
    Check(sumArr == 100, "int[] sum == 100");
    Check(dictTotal == 17, "Dictionary total == 17");
    Check(joined == "a-b-c", "string[] join == a-b-c");
    // Host-функция вернула int array: {1, 2} -> длина 2, сумма 3;
    // пустой результат для "key" не сломал idsSum.
    Check(idsLen == 2, "int array from host: length == 2");
    Check(idsSum == 3, "int array from host: sum == 3");

    if (g_failures == 0)
        std::printf("test_script_types: all checks passed\n");
    return g_failures == 0 ? 0 : 1;
}
