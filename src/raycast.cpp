#include "raycast.h"

#include "palette.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace {

// FOV = 66°, плоскость камеры = (-dirY, dirX) * tan(FOV/2).
constexpr float kFovRad = 66.0f * (float)(3.14159265358979323846 / 180.0);
const float kTanHalfFov = std::tanf(kFovRad / 2.0f); // tan(33°) ≈ 0.6494

// База рендера без текстур (TDD §2.2): стены рисуются палитрой Sweetie16
// по ID клетки (id & 15); Y-сторона затемняется (как в текстурированном
// пути) — даёт объём и помогает отладке.

// Камера на середине комнаты высотой 1: пол z=0, потолок z=1 — та же
// геометрия, что у lineHeight = height / perpDist.
constexpr float kCamHeight  = 0.5f;
constexpr float kRoomHeight = 1.0f;

// Мини-карта: стены красные, пол тёмно-синий, игрок жёлтый.
constexpr uint32_t kMinimapWall   = 0xFFFF0000;
constexpr uint32_t kMinimapFloor  = 0xFF000040;
constexpr uint32_t kMinimapPlayer = 0xFFFFFF00;


constexpr int kMinimapTargetPx = 64; // целевой размер большой стороны
constexpr int kDirLinePx       = 8;  // длина линии направления

// Защита от деления на ноль: игрок стоит в стене.
constexpr float kMinPerpDist = 0.001f;

} // namespace

namespace raycast {

void RenderWorld(uint32_t* pixels, int width, int height,
                 const PlayerState& p, const WorldMap& map,
                 const TextureTable& textures,
                  const std::vector<Entity>& entities,
                  const std::vector<uint8_t>& floors,
                  const std::vector<uint8_t>& ceilings,
                  const std::vector<SpriteDecl>& sprites,
                   bool drawMinimap,
                 const fx::WorldFx& worldFx)
{
    const float dirX   = std::cosf(p.angle);
    const float dirY   = std::sinf(p.angle);
    const float planeX = -dirY * kTanHalfFov;
    const float planeY =  dirX * kTanHalfFov;

    // Лимит шагов DDA зависит от размера карты: заведомо больше, чем
    // максимальное число границ по X/Y (2*(w+h)).
    const int maxSteps = std::max(2, 2 * (map.w + map.h));

    // Стены (declarative presets): пер-кадровые сетки клеток для всех
    // сущностей kind==wall. wallGrid: 0 — нет, 1 — открытая дверь (проходима),
    // 2 — блокирующая стена/закрытая дверь. Plain wall всегда блокирует;
    // door — пока state < 0.5. Блокирующая стена выигрывает в одной клетке.
    std::vector<uint8_t> wallGrid(static_cast<size_t>(map.w) * map.h, 0);
    std::vector<int> wallSpriteGrid(static_cast<size_t>(map.w) * map.h, 0);
    std::vector<uint8_t> wallColorGrid(static_cast<size_t>(map.w) * map.h, 0);
    if (map.w > 0 && map.h > 0) {
        for (const Entity& e : entities) {
            if (e.kind != kEntityWall)
                continue;
            const int cx = (int)std::floorf(e.x);
            const int cy = (int)std::floorf(e.y);
            if (!map.InBounds(cx, cy))
                continue;
            const size_t idx = (size_t)cy * map.w + cx;
            const bool blocks = (e.type != "door") || (e.state < 0.5f);
            const uint8_t v = blocks ? 2 : 1;
            if (wallGrid[idx] == 2)
                continue;
            wallGrid[idx] = v;
            // Спрайт стены по типу (__sprites__) или спрайт экземпляра; цвет
            // мини-карты — minimapColor декларации.
            int sid = 0;
            for (const SpriteDecl& s : sprites) {
                if (s.type == e.type) { sid = s.textureId; break; }
            }
            if (sid == 0 && e.spriteId != 0)
                sid = e.spriteId;
            wallSpriteGrid[idx] = sid;
            wallColorGrid[idx] = e.minimapColor;
        }
    }

    // Z-буфер по колоннам: perpDist DDA — для спрайтов-биллбордов.
    std::vector<float> zbuffer(width, 0.0f);

    for (int x = 0; x < width; ++x) {
        // Нормализованная координата луча: от -1 до +1 по экрану.
        const float cameraX = 2.0f * (float)x / (float)width - 1.0f;
        const float rayDirX = dirX + planeX * cameraX;
        const float rayDirY = dirY + planeY * cameraX;
        // Длина (нормированная) направления луча: для перевода параметра t
        // сэмплирования пола/потолка в истинное евклидово расстояние.
        const float rayLen = std::sqrtf(rayDirX * rayDirX + rayDirY * rayDirY);

        int mapX = (int)std::floorf(p.x);
        int mapY = (int)std::floorf(p.y);

        float perpDist = 0.0f;
        int side = 0;

        // Игрок в стене / блокирующей стене-двери (или за пределами карты) —
        // стена во весь экран.
        const bool playerInWall = map.InBounds(mapX, mapY) &&
                                  wallGrid[(size_t)mapY * map.w + mapX] == 2;
        if (!map.InBounds(mapX, mapY) || map.At(mapX, mapY) != 0 ||
            playerInWall) {
            perpDist = 0.0f;
        } else {
            // DDA по LodeV: шаг по сетке, пока не попадём в клетку-стену.
            const float kInf = std::numeric_limits<float>::infinity();
            const float deltaDistX = (rayDirX == 0.0f) ? kInf : std::fabsf(1.0f / rayDirX);
            const float deltaDistY = (rayDirY == 0.0f) ? kInf : std::fabsf(1.0f / rayDirY);

            int stepX, stepY;
            float sideDistX, sideDistY;
            if (rayDirX < 0.0f) {
                stepX = -1;
                sideDistX = (p.x - (float)mapX) * deltaDistX;
            } else {
                stepX = 1;
                sideDistX = ((float)mapX + 1.0f - p.x) * deltaDistX;
            }
            if (rayDirY < 0.0f) {
                stepY = -1;
                sideDistY = (p.y - (float)mapY) * deltaDistY;
            } else {
                stepY = 1;
                sideDistY = ((float)mapY + 1.0f - p.y) * deltaDistY;
            }

            bool hit = false;
            for (int i = 0; i < maxSteps && !hit; ++i) {
                if (sideDistX < sideDistY) {
                    sideDistX += deltaDistX;
                    mapX += stepX;
                    side = 0;
                } else {
                    sideDistY += deltaDistY;
                    mapY += stepY;
                    side = 1;
                }
                // Выход за карту считаем стеной (защита от ухода в никуда).
                if (!map.InBounds(mapX, mapY)) {
                    hit = true;
                    break;
                }
                // Стена или блокирующая стена-дверь (declarative presets).
                hit = (map.At(mapX, mapY) != 0) ||
                      (wallGrid[(size_t)mapY * map.w + mapX] == 2);
            }

            // Перпендикулярное расстояние (проекция на направление взгляда),
            // НЕ euclidean: euclidean дал бы fish-eye — стены «выпуклые».
            perpDist = (side == 0) ? (sideDistX - deltaDistX)
                                   : (sideDistY - deltaDistY);
        }

        // Высота колонны и границы с клиппингом в [0, height).
        int lineHeight;
        int drawStart, drawEnd;
        if (perpDist < kMinPerpDist) {
            // Игрок стоит в стене: стена во весь экран.
            drawStart = 0;
            drawEnd   = height;
            lineHeight = height; // fallback: без деления на ноль, текстура
                                  // занимает экран один раз
        } else {
            lineHeight = (int)(height / perpDist);
            drawStart = height / 2 - lineHeight / 2;
            drawEnd   = height / 2 + lineHeight / 2;
            if (drawStart < 0)
                drawStart = 0;
            if (drawEnd > height)
                drawEnd = height;
        }

        // ID текстуры попавшего блока: значение клетки карты как есть;
        // блокирующая стена-дверь — спрайт стены (__sprites__) по её клетке.
        const bool wallHit = map.InBounds(mapX, mapY) &&
                             wallGrid[(size_t)mapY * map.w + mapX] == 2;
        const int wallId = wallHit ? wallSpriteGrid[(size_t)mapY * map.w + mapX]
                                   : map.At(mapX, mapY);
        const Texture* wallTex = textures.Get(wallId);

        // Z-буфер колонны для спрайтов-биллбордов (ниже).
        zbuffer[x] = perpDist;

        // Шаг 5c-6c: туман и верхний свет. Туман на стенах — по perpDist
        // колонны (один коэффициент); на полу/потолке — по собственному
        // расстоянию каждого ряда (t * rayLen из samplePlane): дальние ряды
        // дымчатее ближних. Верхний свет — градиент по высоте колонны.
        const float fogF = fx::FogFactor(perpDist, worldFx.fogMaxDist);
        const bool hasFog = fogF > 0.0f;
        const bool hasTopLight = worldFx.topLightK > 0.0f;
        const float colTop = (float)drawStart;
        const float colH = (float)(drawEnd - drawStart);

        // Сэмплирование пола/потолка (TDD §5.4): точка пересечения луча с
        // плоскостью z=targetZ (0 — пол, 1 — потолок). Клетка карты в этой
        // точке даёт ID из сетки floors/ceilings (легенда символ -> ID,
        // до 255); сетка отсутствует — палитровый default (palette[0] пол /
        // palette[8] потолок). Нет текстуры для ID — однотонный
        // kSweetie16[id & 15] (палитра из 16 цветов, ID > 15 заворачиваются).
        auto samplePlane = [&](int y, float targetZ,
                               const std::vector<uint8_t>& grid,
                               uint32_t defaultColor,
                               float& outDist) -> uint32_t {
            // camY: +1 — верх экрана, -1 — низ (горизонт на y = height/2).
            const float camY = ((float)height / 2.0f - (float)(y + 0.5f)) /
                              ((float)height / 2.0f);
            const float dirZ = camY * 0.5f;
            if (dirZ == 0.0f) {
                outDist = 0.0f;
                return defaultColor;
            }
            const float t = (targetZ - kCamHeight) / dirZ;
            // Истинное расстояние до точки плоскости (для тумана ряда):
            // t — параметр луча, rayLen нормирует его.
            outDist = t * rayLen;
            const float wx = p.x + t * rayDirX;
            const float wy = p.y + t * rayDirY;
            if (grid.empty())
                return defaultColor;
            const int cx = (int)std::floorf(wx);
            const int cy = (int)std::floorf(wy);
            if (!map.InBounds(cx, cy))
                return defaultColor;
            const int id = grid[(size_t)cy * map.w + cx];
            const Texture* tex = textures.Get(id);
            if (!tex)
                return kSweetie16[id & 15];
            float fx = std::fmodf(wx, 1.0f);
            if (fx < 0.0f)
                fx += 1.0f;
            float fy = std::fmodf(wy, 1.0f);
            if (fy < 0.0f)
                fy += 1.0f;
            int tx = (int)(fx * (float)tex->w);
            int ty = (int)(fy * (float)tex->h);
            if (tx >= tex->w)
                tx = tex->w - 1;
            if (ty >= tex->h)
                ty = tex->h - 1;
            return tex->rgba[(size_t)ty * tex->w + tx];
        };

        // Вертикальная линия: потолок / стена / пол.
        // Потолок: сетка __ceilings__ или палитровый default palette[8].
        for (int y = 0; y < drawStart; ++y) {
            float rowDist = 0.0f;
            uint32_t c = samplePlane(y, kRoomHeight, ceilings, kSweetie16[8],
                                    rowDist);
            if (hasFog)
                c = fx::Lerp(c, worldFx.fogColor,
                             fx::FogFactor(rowDist, worldFx.fogMaxDist));
            pixels[y * width + x] = c;
        }

        if (wallTex) {
            const int texW = wallTex->w;
            const int texH = wallTex->h;

            // LodeV: wallX — точка попадания на плоскости стены (дробная часть).
            float wallX = (side == 0) ? (p.y + perpDist * rayDirY)
                                      : (p.x + perpDist * rayDirX);
            wallX -= std::floorf(wallX);
            int texX = (int)(wallX * (float)texW);
            if (texX >= texW)
                texX = texW - 1;
            // Зеркало: экранный правый край соответствует миру вдоль вектора
            // plane = (-dirY, dirX). Текстура читается нормально, если колонки
            // растут в направлении экранного правого края; иначе зеркалим.
            // side==0 (тангенс стены = Y): нужно зеркалить при dirX < 0.
            // side==1 (тангенс стены = X): нужно зеркалить при dirY > 0.
            if (side == 0 && rayDirX < 0.0f)
                texX = texW - texX - 1;
            if (side == 1 && rayDirY > 0.0f)
                texX = texW - texX - 1;

            const float step   = (float)texH / (float)lineHeight;
            float texPos = (drawStart - height / 2.0f + lineHeight / 2.0f) * step;

            for (int y = drawStart; y < drawEnd; ++y) {
                int texY = (int)texPos % texH;
                if (texY < 0)
                    texY += texH;
                texPos += step;
                uint32_t c = wallTex->rgba[(size_t)texY * texW + texX];
                // Непрозрачный пиксель текстуры стены (alpha < FF, напр.
                // ASCII 'T') — закрашиваем непрозрачным чёрным: Present()
                // не смешивает альфу, «прозрачные окна» в стенах не
                // поддерживаются.
                if ((c & 0xFF000000u) != 0xFF000000u)
                    c = 0xFF000000u;
                if (side == 1) {
                    // Side==1 — затемняем пиксель: R,G,B пополам, alpha не трогать.
                    c = (c & 0xFF000000u) |
                        ((((c >> 16) & 0xFFu) >> 1) << 16) |
                        ((((c >> 8)  & 0xFFu) >> 1) << 8) |
                        ((c & 0xFFu) >> 1);
                }
                if (hasTopLight)
                    c = fx::ScaleRGB(c, fx::TopLightFactor((float)y, colTop,
                                                            colH,
                                                            worldFx.topLightK));
                if (hasFog)
                    c = fx::Lerp(c, worldFx.fogColor, fogF);
                pixels[y * width + x] = c;
            }
        } else {
            // База без текстур (TDD §2.2): цвет стены — Sweetie16 по ID
            // клетки (id & 15), затемнение на Y-стороне (как в текстурах).
            // Стена-дверь без спрайта — Sweetie16 по minimapColor декларации.
            uint32_t wallColor =
                wallHit ? kSweetie16[wallColorGrid[(size_t)mapY * map.w + mapX]]
                        : kSweetie16[wallId & 15];
            if (side == 1)
                wallColor = (wallColor & 0xFF000000u) |
                           ((((wallColor >> 16) & 0xFFu) >> 1) << 16) |
                           ((((wallColor >> 8)  & 0xFFu) >> 1) << 8) |
                           ((wallColor & 0xFFu) >> 1);
            for (int y = drawStart; y < drawEnd; ++y) {
                uint32_t c = wallColor;
                if (hasTopLight)
                    c = fx::ScaleRGB(c, fx::TopLightFactor((float)y, colTop,
                                                            colH,
                                                            worldFx.topLightK));
                if (hasFog)
                    c = fx::Lerp(c, worldFx.fogColor, fogF);
                pixels[y * width + x] = c;
            }
        }

        // Пол: сетка __floors__ или палитровый default palette[0].
        for (int y = drawEnd; y < height; ++y) {
            float rowDist = 0.0f;
            uint32_t c = samplePlane(y, 0.0f, floors, kSweetie16[0], rowDist);
            if (hasFog)
                c = fx::Lerp(c, worldFx.fogColor,
                             fx::FogFactor(rowDist, worldFx.fogMaxDist));
            pixels[y * width + x] = c;
        }
    }

    // -----------------------------------------------------------------------
    // Спрайты-биллборды (declarative presets): все billboard-сущности
    // (кроме kind==wall) — стена уже нарисована колонной в DDA (закрытая)
    // или распахнута (открытая дверь).
    // Маппинг текстуры по типу (sprites), сортировка дальние -> ближние
    // (ближний рисуется поверх), Z-буфер по колоннам из DDA: спрайт
    // рисуется, пока его глубина меньше расстояния до стены в колонне.
    // Прозрачные пиксели спрайта (alpha < FF) пропускаются; непрозрачные
    // пишем напрямую (Present() не смешивает альфу), а при fade < 1 —
    // сначала смешиваем с фоном по эффективной альфе = 255 * fade
    // (шаг 5c-6d).
    // Ориентация спрайта (face, декларация типа): billboard — лицом к
    // камере; static-x — плоскость, перпендикулярная оси X (видимая
    // ширина |dirX|); static-y — перпендикулярная Y (ширина |dirY|);
    // two — два перекрещенных спрайта под 90° (static-x + static-y).
    // Вид с «за» (dot(n, dir) < 0) — текстура зеркалится по горизонтали.
    // -----------------------------------------------------------------------
    {
        struct Proj
        {
            const Entity* e;
            float depth;    // перпендикулярная глубина (как perpDist DDA)
            float lateral;  // смещение вдоль плоскости камеры
        };
        std::vector<Proj> projs;
        projs.reserve(entities.size());
        for (const Entity& e : entities) {
            if (e.kind == kEntityWall)
                continue;
            const float vx = e.x - p.x;
            const float vy = e.y - p.y;
            const float depth = dirX * vx + dirY * vy;
            if (depth <= kMinPerpDist)
                continue; // за спиной или слишком близко
            const float lateral = -dirY * vx + dirX * vy;
            projs.push_back(Proj{&e, depth, lateral});
        }
        // Дальние -> ближние: ближний спрайт рисуется поверх дальнего.
        std::sort(projs.begin(), projs.end(), [](const Proj& a, const Proj& b) {
            return a.depth > b.depth;
        });

        // transZ = 1/tan(FOV/2): проекция в тех же единицах, что DDA
        // (cameraX = lateral * transZ / depth, screenX = width/2 * (1 + cameraX)).
        const float transZ = 1.0f / kTanHalfFov;
        // Ориентация спрайта (face): factor = |dot(n, dir)| — видимая
        // ширина вертикальной плоскости с нормалью n при взгляде вдоль dir
        // (billboard — factor 1). Вид с «за» — текстура зеркалится.
        struct FaceDraw
        {
            float factor;
            bool mirror;
        };
        const FaceDraw kFaceDraws[3] = {
            {1.0f, false},
            {std::fabsf(dirX), dirX < 0.0f},
            {std::fabsf(dirY), dirY < 0.0f},
        };
        for (const Proj& pr : projs) {
            const Texture* tex = nullptr;
            // spriteId != 0 — конкретная текстура экземпляра (TDD §8.4);
            // иначе — текстура по типу из __sprites__.
            if (pr.e->spriteId != 0)
                tex = textures.Get(pr.e->spriteId);
            if (!tex) {
                for (const SpriteDecl& s : sprites) {
                    if (s.type == pr.e->type) {
                        tex = textures.Get(s.textureId);
                        break;
                    }
                }
            }

            const float screenCX =
                (float)width / 2.0f * (1.0f + pr.lateral * transZ / pr.depth);

            // Шаг 5c-6c: tint спрайта (статусы: заморозка/яд/огонь, вспышки
            // урона) — лерп непрозрачных пикселей к Entity::tint с весом
            // tintStrength (0 = выключен). Проверяется один раз на сущность.
            const bool hasTint = pr.e->tintStrength > 0.0f;
            const uint32_t tintColor = pr.e->tint;
            const float tintK = pr.e->tintStrength;
            // Шаг 5c-6d: fade — эффективная альфа непрозрачных пикселей
            // (1 = полностью непрозрачен). fade <= 0 — спрайт не рисуется.
            const float fadeK = pr.e->fade;
            if (fadeK <= 0.0f)
                continue;

            // Fallback без спрайта: один пиксель цвета mini-карты (minimapColor)
            // в центре проекции (если не за стеной).
            if (!tex) {
                const int sx = (int)std::lroundf(screenCX);
                const int sy = (int)std::lroundf((float)height / 2.0f);
                if (sx >= 0 && sx < width && sy >= 0 && sy < height &&
                    pr.depth < zbuffer[sx]) {
                    uint32_t c = kSweetie16[pr.e->minimapColor];
                    if (fadeK < 1.0f)
                        c = fx::Lerp(pixels[(size_t)sy * width + sx], c, fadeK);
                    pixels[(size_t)sy * width + sx] = c;
                }
                continue;
            }

            const int texW = tex->w;
            const int texH = tex->h;
            // Высота спрайта на экране: объект высотой 1 карта-единица на
            // расстоянии d занимает height/d пикселей (без transZ — он уже
            // учтён в DDA perpDist и нужен только для screenCX).
            const float spriteScreenHeight = (float)height / pr.depth;
            const float baseWidth =
                spriteScreenHeight * (float)texW / (float)texH;

            // face: billboard — один draw; static-x/static-y — draw с
            // сжатием ширины (factor |dirX|/|dirY|); two — два перекрещенных
            // draw (static-x + static-y).
            const int face = pr.e->face;
            const int first = (face == kFaceTwo) ? 1 : face;
            const int count = (face == kFaceTwo) ? 2 : 1;
            for (int i = 0; i < count; ++i) {
                const FaceDraw& fd = kFaceDraws[first + i];
                const float spriteScreenWidth = baseWidth * fd.factor;
                // Грани (factor ≈ 0) или суб-пиксель — draw пропускаем.
                if (face != kFaceBillboard && spriteScreenWidth < 1.0f)
                    continue;
                const float leftEdge = screenCX - spriteScreenWidth / 2.0f;
                const float topEdge =
                    (float)height / 2.0f - spriteScreenHeight / 2.0f;

                const int x0 = (int)std::floorf(leftEdge);
                const int x1 = (int)std::ceilf(leftEdge + spriteScreenWidth) - 1;
                const int y0 = (int)std::floorf(topEdge);
                const int y1 = (int)std::ceilf(topEdge + spriteScreenHeight) - 1;

                for (int x = x0; x <= x1; ++x) {
                    if (x < 0 || x >= width)
                        continue;
                    // Стена ближе — спрайт скрыт (Z-буфер).
                    if (pr.depth >= zbuffer[x])
                        continue;
                    const float txF =
                        ((float)x + 0.5f - leftEdge) / spriteScreenWidth * (float)texW;
                    int tx = (int)std::floorf(txF);
                    if (tx < 0 || tx >= texW)
                        continue;
                    // Вид с «за» (face static-x/static-y) или явное flip
                    // (SetEntitySpriteFlip) — текстура зеркалится по
                    // горизонтали; комбинируются по XOR.
                    if (fd.mirror != pr.e->flip)
                        tx = texW - 1 - tx;
                    for (int y = y0; y <= y1; ++y) {
                        if (y < 0 || y >= height)
                            continue;
                        const float tyF =
                            ((float)y + 0.5f - topEdge) / spriteScreenHeight * (float)texH;
                        const int ty = (int)std::floorf(tyF);
                        if (ty < 0 || ty >= texH)
                            continue;
                        uint32_t c = tex->rgba[(size_t)ty * texW + tx];
                        // Прозрачный пиксель спрайта — пропускаем.
                        if ((c & 0xFF000000u) != 0xFF000000u)
                            continue;
                        if (hasTint)
                            c = fx::Lerp(c, tintColor, tintK);
                        // Шаг 5c-6d: fade — смешивание с фоном по эффективной
                        // альфе (Present() сам не смешивает альфу).
                        if (fadeK < 1.0f)
                            c = fx::Lerp(pixels[(size_t)y * width + x], c, fadeK);
                        pixels[(size_t)y * width + x] = c;
                    }
                }
            }
        }
    }

    // -----------------------------------------------------------------------
    // Отладочная мини-карта: правый верхний угол. Масштаб подбирается так,
    // чтобы большая сторона карты занимала ~64 px (минимум 1 px на клетку);
    // для 8x8 это прежние 8 px/клетку. Рисуется только пересечение с экраном.
    // drawMinimap=false — мини-карта не рисуется (остальной кадр тот же).
    // -----------------------------------------------------------------------
    if (!drawMinimap)
        return;
    if (map.w <= 0 || map.h <= 0)
        return;

    const int maxDim = std::max(map.w, map.h);
    const int cellPx = std::max(1, kMinimapTargetPx / maxDim);
    const int mmW = map.w * cellPx;
    const int mmH = map.h * cellPx;
    const int mmX0 = width - mmW;
    const int mmY0 = 0;

    for (int cy = 0; cy < map.h; ++cy) {
        for (int cx = 0; cx < map.w; ++cx) {
            // Стена (включая закрытую дверь) на мини-карте — как стена.
            const uint32_t cellColor =
                (map.At(cx, cy) != 0 ||
                 wallGrid[(size_t)cy * map.w + cx] == 2)
                    ? kMinimapWall : kMinimapFloor;
            for (int dy = 0; dy < cellPx; ++dy) {
                const int y = mmY0 + cy * cellPx + dy;
                if (y < 0 || y >= height)
                    continue;
                uint32_t* row = pixels + (size_t)y * width;
                for (int dx = 0; dx < cellPx; ++dx) {
                    const int x = mmX0 + cx * cellPx + dx;
                    if (x < 0 || x >= width)
                        continue;
                    row[x] = cellColor;
                }
            }
        }
    }

    // Игрок: жёлтый пиксель + короткая линия в направлении angle.
    const int px = mmX0 + (int)(p.x * (float)cellPx);
    const int py = mmY0 + (int)(p.y * (float)cellPx);
    auto inMinimap = [&](int x, int y) {
        return x >= mmX0 && x < mmX0 + mmW &&
               y >= mmY0 && y < mmY0 + mmH &&
               x >= 0 && x < width && y >= 0 && y < height;
    };
    if (inMinimap(px, py))
        pixels[(size_t)py * width + px] = kMinimapPlayer;
    for (int t = 1; t <= kDirLinePx; ++t) {
        const int lx = px + (int)std::roundf(std::cosf(p.angle) * (float)t);
        const int ly = py + (int)std::roundf(std::sinf(p.angle) * (float)t);
        if (inMinimap(lx, ly))
            pixels[(size_t)ly * width + lx] = kMinimapPlayer;
    }

    // Сущности (declarative presets): точка 1-2 px, цвет minimapColor.
    // Стены (kind==wall) не рисуются точками — они уже клетки-стены на карте.
    const int dotSize = (cellPx >= 2) ? 2 : 1;
    for (const Entity& e : entities) {
        if (e.kind == kEntityWall)
            continue;
        const int ex = mmX0 + (int)(e.x * (float)cellPx);
        const int ey = mmY0 + (int)(e.y * (float)cellPx);
        const uint32_t color = kSweetie16[e.minimapColor];
        for (int dy = 0; dy < dotSize; ++dy) {
            for (int dx = 0; dx < dotSize; ++dx) {
                if (inMinimap(ex + dx, ey + dy))
                    pixels[(size_t)(ey + dy) * width + (ex + dx)] = color;
            }
        }
    }
}

} // namespace raycast
