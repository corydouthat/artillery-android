// pixel_map.hpp
// 2D pixel-based terrain with destructible pixels
// Each pixel is either solid (with a color) or empty (transparent)

#ifndef PIXEL_MAP_HPP
#define PIXEL_MAP_HPP

#include <cstdint>
#include <cstring>
#include <cmath>
#include <vector>
#include "vec.hpp"

struct Pixel
{
    uint8_t r, g, b, a;
};

class PixelMap
{
public:
    int width;
    int height;
    std::vector<Pixel> pixels;

    PixelMap() : width(0), height(0) {}

    PixelMap(int w, int h) : width(w), height(h), pixels(w * h)
    {
        memset(pixels.data(), 0, pixels.size() * sizeof(Pixel));
    }

    bool inBounds(int x, int y) const
    {
        return x >= 0 && x < width && y >= 0 && y < height;
    }

    Pixel& at(int x, int y) { return pixels[y * width + x]; }
    const Pixel& at(int x, int y) const { return pixels[y * width + x]; }

    bool isSolid(int x, int y) const
    {
        if (!inBounds(x, y)) return false;
        return at(x, y).a > 0;
    }

    void setPixel(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
    {
        if (!inBounds(x, y)) return;
        at(x, y) = {r, g, b, a};
    }

    void clearPixel(int x, int y)
    {
        if (!inBounds(x, y)) return;
        at(x, y) = {0, 0, 0, 0};
    }

    // Destroy a circular area centered at (cx, cy) with given radius
    // Returns the number of pixels destroyed
    int destroyCircle(float cx, float cy, float radius)
    {
        int count = 0;
        int minX = (int)floorf(cx - radius);
        int maxX = (int)ceilf(cx + radius);
        int minY = (int)floorf(cy - radius);
        int maxY = (int)ceilf(cy + radius);

        float r2 = radius * radius;

        for (int y = minY; y <= maxY; y++)
        {
            for (int x = minX; x <= maxX; x++)
            {
                if (!inBounds(x, y)) continue;

                float dx = x - cx;
                float dy = y - cy;
                if (dx * dx + dy * dy <= r2)
                {
                    if (at(x, y).a > 0)
                    {
                        clearPixel(x, y);
                        count++;
                    }
                }
            }
        }
        return count;
    }

    // Generate simple terrain: flat ground with hills using sine waves
    void generateTerrain(int groundLevel, int hillHeight, int numHills)
    {
        for (int x = 0; x < width; x++)
        {
            // Composite sine wave for varied terrain
            float h = 0;
            for (int i = 1; i <= numHills; i++)
            {
                float freq = (float)i * 2.0f * M_PI / width;
                float phase = i * 1.7f; // offset each wave
                h += sinf(freq * x + phase) * hillHeight / i;
            }

            int surfaceY = groundLevel + (int)h;

            // Fill from bottom (y=0) up to surfaceY
            for (int y = 0; y < height; y++)
            {
                if (y <= surfaceY)
                {
                    // Color: brown/green gradient based on depth from surface
                    int depth = surfaceY - y;
                    if (depth < 3)
                    {
                        // Grass layer
                        setPixel(x, y, 60, 180, 60);
                    }
                    else if (depth < 20)
                    {
                        // Dirt layer
                        uint8_t shade = 100 + (depth * 2);
                        setPixel(x, y, shade, 80, 40);
                    }
                    else
                    {
                        // Rock layer
                        uint8_t shade = 80 + (depth % 20);
                        setPixel(x, y, shade, shade, shade - 10);
                    }
                }
            }
        }
    }

    // Find the highest solid pixel at column x (returns -1 if no solid pixel)
    int surfaceY(int x) const
    {
        if (x < 0 || x >= width) return -1;
        for (int y = height - 1; y >= 0; y--)
        {
            if (at(x, y).a > 0) return y;
        }
        return -1;
    }

    const uint8_t* rawData() const
    {
        return reinterpret_cast<const uint8_t*>(pixels.data());
    }
};

#endif
