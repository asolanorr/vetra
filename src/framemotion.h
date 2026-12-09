#pragma once

#include <QVideoFrame>

QVideoFrame interpolateFrame(QVideoFrame earlier, QVideoFrame later);
void sharpenFrame(QVideoFrame &frame, int strength);
