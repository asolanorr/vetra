#include "framemotion.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
constexpr int scale = 4;
constexpr int block = 8;

struct Motion {
    int x = 0;
    int y = 0;
    int error = 0;
    int staticError = 0;
};

std::vector<uchar> reduceLuma(const QVideoFrame &frame) {
    const int width = frame.width() / scale;
    const int height = frame.height() / scale;
    const int stride = frame.bytesPerLine(0);
    const uchar *bits = frame.bits(0);
    std::vector<uchar> reduced(width * height);
    for (int y = 0; y < height; ++y) {
        const auto *top = bits + (y * scale + 1) * stride;
        const auto *bottom = top + stride;
        for (int x = 0; x < width; ++x) {
            const int p = x * scale + 1;
            reduced[y * width + x] = (top[p] + top[p + 1] + bottom[p] + bottom[p + 1] + 2) / 4;
        }
    }
    return reduced;
}

// Match symmetrically about the midpoint, so each output block has a
// source on both frames and the motion search leaves no holes to fill.
Motion match(const std::vector<uchar> &a, const std::vector<uchar> &b,
             int width, int height, int x, int y) {
    Motion best;
    const auto score = [&](int dx, int dy) {
        int error = 0;
        for (int j = 0; j < block; j += 2) {
            const auto *pa = a.data() + (y + j - dy) * width + x - dx;
            const auto *pb = b.data() + (y + j + dy) * width + x + dx;
            for (int i = 0; i < block; i += 2)
                error += std::abs(pa[i] - pb[i]);
        }
        return error;
    };
    best.error = best.staticError = score(0, 0);
    if (best.error <= 32 || x < 3 || y < 3 || x + block + 3 > width || y + block + 3 > height)
        return best;

    const auto check = [&](int dx, int dy) {
        const int error = score(dx, dy);
        const int penalized = error + 5 * (std::abs(dx) + std::abs(dy)) + 16;
        const int bestScore = best.error + 5 * (std::abs(best.x) + std::abs(best.y))
                            + (best.x || best.y ? 16 : 0);
        if (penalized < bestScore)
            best = {dx, dy, error, best.staticError};
    };
    for (int dy = -2; dy <= 2; dy += 2)
        for (int dx = -2; dx <= 2; dx += 2)
            if (dx || dy)
                check(dx, dy);

    const auto coarse = best;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy)
                check(coarse.x + dx, coarse.y + dy);
    return best;
}

void warpPlane(const QVideoFrame &a, const QVideoFrame &b, QVideoFrame &result,
               const std::vector<Motion> &motions, int columns, int plane) {
    const int tileWidth = block * scale;
    const int tileHeight = tileWidth >> plane;
    const int height = a.height() >> plane;
    const int aStride = a.bytesPerLine(plane);
    const int bStride = b.bytesPerLine(plane);
    const int stride = result.bytesPerLine(plane);
    const auto *aBits = a.bits(plane);
    const auto *bBits = b.bits(plane);
    auto *bits = result.bits(plane);
    for (int y = 0; y < height; y += tileHeight) {
        const int rows = std::min(tileHeight, height - y);
        for (int x = 0; x < a.width(); x += tileWidth) {
            const int bytes = std::min(tileWidth, a.width() - x);
            const auto motion = motions[(y / tileHeight) * columns + x / tileWidth];
            const int dx = motion.x * scale;
            const int dy = motion.y * (scale >> plane);
            for (int row = y; row < y + rows; ++row) {
                auto *to = bits + row * stride + x;
                if (motion.error > 16 * 22) {
                    std::memcpy(to, aBits + row * aStride + x, bytes);
                    continue;
                }
                const auto *left = aBits + (row - dy) * aStride + x - dx;
                const auto *right = bBits + (row + dy) * bStride + x + dx;
                for (int i = 0; i < bytes; ++i)
                    to[i] = (left[i] + right[i] + 1) >> 1;
            }
        }
    }
}
}

QVideoFrame interpolateFrame(QVideoFrame earlier, QVideoFrame later) {
    if (earlier.size() != later.size() || earlier.width() % scale || earlier.height() % scale
        || earlier.width() < block * scale || earlier.height() < block * scale
        || earlier.pixelFormat() != QVideoFrameFormat::Format_NV12
        || later.pixelFormat() != QVideoFrameFormat::Format_NV12
        || !earlier.map(QVideoFrame::ReadOnly))
        return {};
    if (!later.map(QVideoFrame::ReadOnly)) {
        earlier.unmap();
        return {};
    }

    const auto a = reduceLuma(earlier);
    const auto b = reduceLuma(later);
    const int width = earlier.width() / scale;
    const int height = earlier.height() / scale;
    const int columns = (width + block - 1) / block;
    const int rows = (height + block - 1) / block;
    std::vector<Motion> motions(columns * rows);
    int uncertain = 0;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            const auto motion = match(a, b, width, height, std::min(x * block, width - block),
                                      std::min(y * block, height - block));
            motions[y * columns + x] = motion;
            uncertain += motion.error > 16 * 30 && motion.error * 5 >= motion.staticError * 4;
        }
    }

    QVideoFrame midpoint;
    // Skip cuts and abrupt flashes. Mixing unrelated frames produces a visible ghost.
    if (uncertain * 5 < columns * rows * 2) {
        midpoint = QVideoFrame(earlier.surfaceFormat());
        if (midpoint.map(QVideoFrame::WriteOnly)) {
            for (int plane = 0; plane < 2; ++plane)
                warpPlane(earlier, later, midpoint, motions, columns, plane);
            midpoint.unmap();
            if (earlier.startTime() >= 0 && later.startTime() > earlier.startTime())
                midpoint.setStartTime(earlier.startTime() + (later.startTime() - earlier.startTime()) / 2);
        } else {
            midpoint = {};
        }
    }
    later.unmap();
    earlier.unmap();
    return midpoint;
}

void sharpenFrame(QVideoFrame &frame, int strength) {
    if (!frame.map(QVideoFrame::ReadWrite))
        return;
    const int gain = (strength * 256 + 25) / 50;
    const int stride = frame.bytesPerLine(0);
    const int width = frame.width();
    const int height = frame.height();
    auto *luma = frame.bits(0);
    std::vector<uchar> previous(luma, luma + width);
    std::vector<uchar> current(width);
    for (int y = 1; y + 1 < height; ++y) {
        auto *row = luma + y * stride;
        const auto *below = row + stride;
        std::memcpy(current.data(), row, width);
        for (int x = 1; x + 1 < width; ++x) {
            const int center = current[x];
            const int first = current[x - 1];
            const int last = current[x + 1];
            const int up = previous[x];
            const int down = below[x];
            const int detail = (4 * center - first - last - up - down) * gain / 1024;
            const int low = std::min({center, first, last, up, down});
            const int high = std::max({center, first, last, up, down});
            row[x] = std::clamp(center + detail, std::max(0, low - strength / 12),
                                std::min(255, high + strength / 12));
        }
        previous.swap(current);
    }
    frame.unmap();
}
