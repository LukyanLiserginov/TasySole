#include "sdl_presenter.h"

#include <cstdio>

bool SdlPresenter::Init(const char* title)
{
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

#if defined(__EMSCRIPTEN__) && defined(TASYSOLE_WEB_SDL)
    // Web: детерминированный 2D-канвас без GPU — software-рендерер SDL
    // blit'ит кадр прямо в canvas (fillCanvas2D); для фиксированного
    // 320x200 WebGL не нужен.
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
#endif

    // Пиксель-арт: при растяжении кадра не сглаживать пиксели.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

#if defined(__EMSCRIPTEN__) && defined(TASYSOLE_WEB_SDL)
    // Web: внутренний буфер = ровно 320x200; масштабирование делает CSS
    // (canvas { width:100%; height:auto; image-rendering:pixelated }).
    // SDL_WINDOW_RESIZABLE здесь НЕ используем: emscripten-драйвер читает
    // computed CSS-размер canvas и делает его внутренним буфером с произвольным
    // соотношением сторон (external_size path) → растяжение кадра. Без флага
    // buffer всегда равен window->w x window->h = 320x200.
    m_window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               FrameBuffer::kWidth, FrameBuffer::kHeight, 0);
#else
    m_window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               FrameBuffer::kWidth * FrameBuffer::kDefaultWindowScale,
                               FrameBuffer::kHeight * FrameBuffer::kDefaultWindowScale,
                               SDL_WINDOW_RESIZABLE);
#endif
    if (!m_window) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return false;
    }
#if !defined(__EMSCRIPTEN__) || !defined(TASYSOLE_WEB_SDL)
    SDL_SetWindowMinimumSize(m_window, FrameBuffer::kWidth, FrameBuffer::kHeight);
#endif

    m_renderer = SDL_CreateRenderer(m_window, -1, SDL_RENDERER_ACCELERATED);
    if (!m_renderer) {
        std::fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(m_window);
        SDL_Quit();
        return false;
    }

    // Логическое разрешение = 320x200 только на десктопе (окно точно кратно
    // масштабу): Present() копирует кадр без пересчёта координат, а SDL сам
    // вписывает его в окно с сохранением пропорций (чёрные поля по краям).
    // Integer scale держит пиксели ровными и резкими при любом размере окна.
#if !defined(__EMSCRIPTEN__) || !defined(TASYSOLE_WEB_SDL)
    SDL_RenderSetLogicalSize(m_renderer, FrameBuffer::kWidth, FrameBuffer::kHeight);
    SDL_RenderSetIntegerScale(m_renderer, SDL_TRUE);
#endif

    // Стриминг-текстура поверх буфера кадра.
    m_texture = SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_ARGB8888,
                                  SDL_TEXTUREACCESS_STREAMING,
                                  FrameBuffer::kWidth, FrameBuffer::kHeight);
    if (!m_texture) {
        std::fprintf(stderr, "SDL_CreateTexture failed: %s\n", SDL_GetError());
        SDL_DestroyRenderer(m_renderer);
        SDL_DestroyWindow(m_window);
        SDL_Quit();
        return false;
    }

    return true;
}

void SdlPresenter::Present(const FrameBuffer& frame)
{
    SDL_UpdateTexture(m_texture, nullptr, frame.Data(),
                      FrameBuffer::kWidth * sizeof(uint32_t));
    SDL_RenderClear(m_renderer);
    // nullptr = логический 320x200; SDL растягивает до окна сам.
    SDL_RenderCopy(m_renderer, m_texture, nullptr, nullptr);
    SDL_RenderPresent(m_renderer);
}

bool SdlPresenter::PollEvents()
{
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT)
            return false;
        if (event.type != SDL_KEYDOWN || event.key.repeat)
            continue;
        const bool altEnter = event.key.keysym.scancode == SDL_SCANCODE_RETURN &&
                              (SDL_GetModState() & KMOD_ALT) != 0;
        if (event.key.keysym.scancode == SDL_SCANCODE_F11 || altEnter)
            ToggleFullscreen();
    }
    return true;
}

uint32_t SdlPresenter::Now() const
{
    return SDL_GetTicks();
}

void SdlPresenter::ToggleFullscreen()
{
    m_fullscreen = !m_fullscreen;
    // FULLSCREEN_DESKTOP: «borderless», разрешение рабочего стола не меняем.
    SDL_SetWindowFullscreen(m_window, m_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

void SdlPresenter::Shutdown()
{
    if (m_texture)
        SDL_DestroyTexture(m_texture);
    if (m_renderer)
        SDL_DestroyRenderer(m_renderer);
    if (m_window)
        SDL_DestroyWindow(m_window);
    SDL_Quit();
}
