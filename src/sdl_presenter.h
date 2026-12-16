#pragma once

#include <SDL.h>

#include "framebuffer.h"

// SDL-backend для десктопа (шаг 5c-7): единственный файл ядра, который
// включает <SDL.h>. Окно + стриминг-текстура + Present; события
// (F11/Alt+Enter, SDL_QUIT) и часы. Кадры рисует ядро в FrameBuffer —
// здесь только загрузка готового кадра в окно.
class SdlPresenter
{
public:
    bool Init(const char* title);

    // Загрузить кадр в окно и показать его.
    void Present(const FrameBuffer& frame);

    // Снять события; false — SDL_QUIT (выход). F11/Alt+Enter — полноэкранный
    // режим (borderless, разрешение рабочего стола не меняется).
    bool PollEvents();

    // Миллисекундные часы (SDL_GetTicks).
    uint32_t Now() const;

    bool IsFullscreen() const { return m_fullscreen; }

    void Shutdown();

private:
    void ToggleFullscreen();

    SDL_Window* m_window = nullptr;
    SDL_Renderer* m_renderer = nullptr;
    SDL_Texture* m_texture = nullptr;
    bool m_fullscreen = false;
};
