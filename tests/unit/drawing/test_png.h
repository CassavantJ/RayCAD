// A small PNG file made in code for the title block picture tests (titleblock_logo_test.cpp): RGB, 8 bits, the image
// data in stored (uncompressed) deflate blocks, so it needs no image library and is the same bytes every time. Any
// PNG reader decodes it (the UI tests draw it with Qt). `pixel(x, y)` gives each pixel's {r, g, b}, y = 0 the top row.
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace ray::drawtest {

inline std::uint32_t pngCrc(const std::string& bytes)
{
    std::uint32_t c = 0xFFFFFFFFu;
    for (const char ch : bytes) {
        c ^= static_cast<unsigned char>(ch);
        for (int k = 0; k < 8; ++k) {
            c = (c & 1u) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
    }
    return c ^ 0xFFFFFFFFu;
}

inline void pngPut32(std::string& out, std::uint32_t v)
{
    for (int k = 3; k >= 0; --k) {
        out += static_cast<char>((v >> (8 * k)) & 0xFF);
    }
}

inline std::string makePng(int width, int height, const std::function<std::array<std::uint8_t, 3>(int, int)>& pixel)
{
    std::string raw;
    for (int y = 0; y < height; ++y) {
        raw += '\0'; // filter: none
        for (int x = 0; x < width; ++x) {
            for (const std::uint8_t c : pixel(x, y)) {
                raw += static_cast<char>(c);
            }
        }
    }
    // zlib: header, stored blocks of at most 65535 bytes, Adler-32.
    std::string z("\x78\x01", 2);
    std::size_t at = 0;
    do {
        const std::size_t n = std::min<std::size_t>(65535, raw.size() - at);
        const bool last = at + n == raw.size();
        z += static_cast<char>(last ? 1 : 0);
        z += static_cast<char>(n & 0xFF);
        z += static_cast<char>((n >> 8) & 0xFF);
        z += static_cast<char>(~n & 0xFF);
        z += static_cast<char>((~n >> 8) & 0xFF);
        z += raw.substr(at, n);
        at += n;
    } while (at < raw.size());
    std::uint32_t a = 1, b = 0;
    for (const char ch : raw) {
        a = (a + static_cast<unsigned char>(ch)) % 65521;
        b = (b + a) % 65521;
    }
    pngPut32(z, (b << 16) | a);
    const auto chunk = [](std::string& out, const char* type, const std::string& data) {
        pngPut32(out, static_cast<std::uint32_t>(data.size()));
        const std::string body = std::string(type, 4) + data;
        out += body;
        pngPut32(out, pngCrc(body));
    };
    std::string png("\x89PNG\r\n\x1A\n", 8);
    std::string ihdr;
    pngPut32(ihdr, static_cast<std::uint32_t>(width));
    pngPut32(ihdr, static_cast<std::uint32_t>(height));
    ihdr += std::string("\x08\x02\x00\x00\x00", 5); // 8 bits, RGB, deflate, no filter method, not interlaced
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", "");
    return png;
}

// A 40 x 20 logo: a dark bar on the left, a red square on the right, white elsewhere.
inline std::string testLogoPng()
{
    return makePng(40, 20, [](int x, int y) -> std::array<std::uint8_t, 3> {
        if (x < 8) {
            return {20, 20, 60};
        }
        if (x >= 24 && x < 36 && y >= 4 && y < 16) {
            return {200, 30, 30};
        }
        return {255, 255, 255};
    });
}

} // namespace ray::drawtest
