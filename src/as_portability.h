#pragma once

// AngelScript portability helper (шаг 5c-7, TDD §9.2 / steps.md §11.3).
//
// Под AS_MAX_PORTABILITY (Emscripten/wasm, ARM без asm-функций CallX64 и т.п.)
// все host-функции обязаны регистрироваться с asCALL_GENERIC: движок передаёт
// аргументы и забирает возврат через интерфейс asIScriptGeneric, а не через
// нативное соглашение вызова. Вместо ручного написания ~58 generic-обёрток
// используется GenericThunk<&HostFn>: шаблон выводит типы аргументов и возврата
// из обычной функции HostFn и раскладывает их через asIScriptGeneric.
//
// Поддерживаются ровно те типы, которые встречаются в engine.cpp:
//   возврат: void, bool, int, unsigned (uint), float, std::string, T* (handle);
//   аргументы: int, unsigned, bool, float, const std::string&,
//              int& / float& (out-параметры).
//
// TS_REGISTER_GLOBAL(decl, fn) — регистрация в текущем хосте (m_engine);
// TS_REGISTER_GLOBAL_ON(engine, decl, fn) — для тестов и других движков.

#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>

#include <angelscript.h>

namespace as_portability
{

// ---------------------------------------------------------------------------
// Извлечение аргумента из asIScriptGeneric.
// ---------------------------------------------------------------------------
template <typename T>
struct ArgTraits;

template <>
struct ArgTraits<int>
{
    static int Get(asIScriptGeneric* g, asUINT i)
    {
        return static_cast<int>(g->GetArgDWord(i));
    }
};

template <>
struct ArgTraits<unsigned int>
{
    static unsigned int Get(asIScriptGeneric* g, asUINT i)
    {
        return static_cast<unsigned int>(g->GetArgDWord(i));
    }
};

template <>
struct ArgTraits<bool>
{
    static bool Get(asIScriptGeneric* g, asUINT i)
    {
        return g->GetArgByte(i) != 0;
    }
};

template <>
struct ArgTraits<float>
{
    static float Get(asIScriptGeneric* g, asUINT i)
    {
        return g->GetArgFloat(i);
    }
};

template <>
struct ArgTraits<const std::string&>
{
    static const std::string& Get(asIScriptGeneric* g, asUINT i)
    {
        return *static_cast<const std::string*>(g->GetArgObject(i));
    }
};

template <>
struct ArgTraits<int&>
{
    static int& Get(asIScriptGeneric* g, asUINT i)
    {
        return *static_cast<int*>(g->GetArgAddress(i));
    }
};

template <>
struct ArgTraits<float&>
{
    static float& Get(asIScriptGeneric* g, asUINT i)
    {
        return *static_cast<float*>(g->GetArgAddress(i));
    }
};

// ---------------------------------------------------------------------------
// Запись возврата в asIScriptGeneric.
// ---------------------------------------------------------------------------
template <typename T>
struct ReturnTraits;

template <>
struct ReturnTraits<bool>
{
    static void Set(asIScriptGeneric* g, bool v)
    {
        g->SetReturnByte(v ? 1 : 0);
    }
};

template <>
struct ReturnTraits<int>
{
    static void Set(asIScriptGeneric* g, int v)
    {
        g->SetReturnDWord(static_cast<asDWORD>(v));
    }
};

template <>
struct ReturnTraits<unsigned int>
{
    static void Set(asIScriptGeneric* g, unsigned int v)
    {
        g->SetReturnDWord(static_cast<asDWORD>(v));
    }
};

template <>
struct ReturnTraits<float>
{
    static void Set(asIScriptGeneric* g, float v)
    {
        g->SetReturnFloat(v);
    }
};

// string возвращается по значению: движок копирует объект в заранее
// выделенную память на стеке (asCGeneric::SetReturnObject; тип берётся из
// сигнатуры зарегистрированной функции). Локальная копия живёт до конца
// вызова — этого достаточно.
template <>
struct ReturnTraits<std::string>
{
    static void Set(asIScriptGeneric* g, const std::string& v)
    {
        std::string copy = v;
        g->SetReturnObject(&copy);
    }
};

// Object handle (CScriptArray* и т.п.): указатель кладётся в слот возврата
// без AddRef — ровно так движок ожидает handle от generic-функции
// (ср. scriptarray.cpp: *GetAddressOfReturnLocation() = ...).
template <typename T>
struct ReturnTraits<T*>
{
    static void Set(asIScriptGeneric* g, T* v)
    {
        g->SetReturnAddress(v);
    }
};

// ---------------------------------------------------------------------------
// Thunk: раскрывает R(*)(Args...) и вызывает Fn с аргументами из generic.
// ---------------------------------------------------------------------------
template <typename FnType, FnType Fn>
struct Thunk;

template <typename R, typename... Args, R (*Fn)(Args...)>
struct Thunk<R (*)(Args...), Fn>
{
    template <std::size_t... I>
    static void Invoke(asIScriptGeneric* g, std::index_sequence<I...>)
    {
        if constexpr (std::is_void<R>::value) {
            Fn(ArgTraits<Args>::Get(g, static_cast<asUINT>(I))...);
        } else {
            ReturnTraits<R>::Set(
                g, Fn(ArgTraits<Args>::Get(g, static_cast<asUINT>(I))...));
        }
    }

    static void Call(asIScriptGeneric* g)
    {
        Invoke(g, std::index_sequence_for<Args...>{});
    }
};

// Точка входа для asFUNCTION: asFunctionPtr<asGENFUNC_t> в angelscript.h
// помечает её как generic-функцию.
template <auto Fn>
void GenericThunk(asIScriptGeneric* g)
{
    Thunk<decltype(Fn), Fn>::Call(g);
}

} // namespace as_portability

#if defined(AS_MAX_PORTABILITY)

#define TS_CALL_CONV asCALL_GENERIC
#define TS_HOST_FUNCTION(fn) asFUNCTION(::as_portability::GenericThunk<&fn>)

#else

#define TS_CALL_CONV asCALL_CDECL
#define TS_HOST_FUNCTION(fn) asFUNCTION(fn)

#endif

#define TS_REGISTER_GLOBAL_ON(engine, decl, fn) \
    (engine)->RegisterGlobalFunction((decl), TS_HOST_FUNCTION(fn), TS_CALL_CONV)

// Основной путь engine.cpp: регистрация в m_engine текущего хоста.
#define TS_REGISTER_GLOBAL(decl, fn) \
    TS_REGISTER_GLOBAL_ON(m_engine, decl, fn)
