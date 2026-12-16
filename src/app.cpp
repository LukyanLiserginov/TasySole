#include "app.h"

#include "vfs.h"

#include <cstdio>
#include <string>

bool App::Start(const char* cartridgePath)
{
    if (!cartridgePath || !*cartridgePath)
        return false;

    const std::string path(cartridgePath);
    std::string tsrcPath;
    // .tsol (TDD §4): ZIP-картридж — монтируем в VFS и читаем main.tsrc
    // изнутри. Каталожный картридж — как раньше (main.tsrc рядом с exe).
    if (path.size() >= 5 && path.compare(path.size() - 5, 5, ".tsol") == 0) {
        std::string error;
        if (!vfs::MountCartridge(path, error)) {
            std::fprintf(stderr, "Cannot mount .tsol cartridge: %s\n",
                         error.c_str());
            return false;
        }
        tsrcPath = "main.tsrc";
    } else {
        tsrcPath = path;
    }

    return m_engine.Init(tsrcPath.c_str(), m_buffer);
}

void App::Tick(float dt)
{
    if (m_hotReload)
        m_engine.TryReload(); // no-op пока (TDD §10.2)
    m_engine.RunUpdate(dt);
}

void App::Render()
{
    m_buffer.ClearFrame();
    // Карта/полы/потолки — активного уровня (или fallback-карта корня).
    m_buffer.RenderWorld(m_engine.Player(), m_engine.Map(),
                         m_engine.Entities(), m_engine.Floors(),
                         m_engine.Ceilings(),
                         m_engine.CartridgeData().sprites,
                         m_engine.MinimapVisible());
    // HUD: скриптовая draw() рисует поверх мира в тот же буфер.
    m_engine.RunDraw();
    // Пост-проход (тряска/виньетка/тинт) — после мира и HUD.
    m_buffer.ApplyFrameFx();
}

void App::Stop()
{
    m_engine.Shutdown();
    vfs::Unmount();
}

void App::SetInput(const bool down[input_layout::kButtonCount])
{
    m_engine.SetInput(down);
}
