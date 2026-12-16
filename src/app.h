#pragma once

#include "engine.h"
#include "framebuffer.h"

// Платформенно-нейтральное ядро приложения (TDD §9.1, шаг 5c-7):
// картридж + движок + буфер кадра. Backend (десктопный main.cpp сегодня,
// web/libretro позже) управляет Tick/Render и сам показывает кадр.
// App не знает ни про окно, ни про SDL, ни про libretro.
class App
{
public:
    // Загрузить картридж: путь к main.tsrc в каталоге или .tsol (ZIP,
    // TDD §4). false — не прочитать картридж (демо-карта подхватится
    // хостом при старте).
    bool Start(const char* cartridgePath);

    // Кадр: проверка hot-reload (пока no-op, TDD §10.2) + update(dt).
    void Tick(float dt);

    // Кадр: очистка + мир + скриптовая draw() + пост-проход эффектов.
    void Render();

    void Stop();

    FrameBuffer& Buffer() { return m_buffer; }
    ScriptEngineHost& Engine() { return m_engine; }

    // Логические кнопки (12) от backend'а; движок сам ведёт фронты/нажатия.
    void SetInput(const bool down[input_layout::kButtonCount]);

    // Hot-reload отсутствует (TDD §10.2): флаг храним, TryReload — no-op.
    // Шов оставлен для будущего шага; .tsol читается только-чтение.
    void SetHotReload(bool on) { m_hotReload = on; }

private:
    ScriptEngineHost m_engine;
    FrameBuffer m_buffer;
    bool m_hotReload = false;
};
