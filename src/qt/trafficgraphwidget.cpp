// Copyright (c) 2011-2020 The Bitcoin Core developers
// Copyright (c) 2014-2026 The Reddcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <interfaces/node.h>
#include <qt/trafficgraphwidget.h>
#include <qt/clientmodel.h>
#include <qt/guiutil.h>

#include <QColor>
#include <QDateTime>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <cmath>

#define XMARGIN                 10
#define YMARGIN                 10

namespace TrafficGraph {
float TimeToX(qint64 time_ms, qint64 now_ms, int range_mins, int left, int width)
{
    const float right = static_cast<float>(left + width);
    if (range_mins <= 0) return right;
    const qint64 range_ms = qint64{range_mins} * 60 * 1000;
    return right - static_cast<float>(width) * static_cast<float>(now_ms - time_ms) / static_cast<float>(range_ms);
}

qint64 GridIntervalSecs(int range_mins)
{
    if (range_mins <= 15) return 1 * 60;
    if (range_mins <= 60) return 5 * 60;
    if (range_mins <= 180) return 10 * 60;
    if (range_mins <= 360) return 30 * 60;
    return 60 * 60;
}

std::vector<GridLine> GridLines(qint64 now_ms, qint64 utc_offset_secs, int range_mins, int left, int width, int label_width)
{
    std::vector<GridLine> lines;
    if (range_mins <= 0 || width <= 0) return lines;

    const qint64 interval = GridIntervalSecs(range_mins);
    // Work in local seconds, so a timezone that is not a whole number of
    // hours from UTC still gets lines on the hour.
    const qint64 local_now = now_ms / 1000 + utc_offset_secs;
    const qint64 first_local = local_now - (local_now % interval);

    // Label only every label_step-th line, so labels never overlap. Lines
    // are picked by their time, not their position, so a label stays on its
    // line as the graph scrolls.
    const double line_spacing = static_cast<double>(width) * interval / (qint64{range_mins} * 60);
    const qint64 label_step = std::max<qint64>(1, static_cast<qint64>(std::ceil((label_width + 10) / line_spacing)));

    for (qint64 local_t = first_local; ; local_t -= interval) {
        const qint64 t_ms = (local_t - utc_offset_secs) * 1000;
        const int x = static_cast<int>(std::lround(TimeToX(t_ms, now_ms, range_mins, left, width)));
        if (x < left) break;
        lines.push_back({t_ms, x, (local_t / interval) % label_step == 0});
    }
    return lines;
}

QString Label(qint64 time_ms, qint64 utc_offset_secs, int range_mins)
{
    // Ranges over 6 hours can cross midnight: name the day.
    const QString format = range_mins > 360 ? QStringLiteral("ddd hh:mm") : QStringLiteral("hh:mm");
    return QDateTime::fromMSecsSinceEpoch(time_ms, Qt::OffsetFromUTC, static_cast<int>(utc_offset_secs)).toString(format);
}

float Rate(quint64 bytes, qint64 elapsed_ms)
{
    if (elapsed_ms <= 0) return 0.0f;
    // bytes per millisecond is kB/s
    return static_cast<float>(bytes) / static_cast<float>(elapsed_ms);
}

QString FormatRate(float kilobytes_per_sec)
{
    if (kilobytes_per_sec >= 1000.0f) {
        return TrafficGraphWidget::tr("%1 MB/s").arg(kilobytes_per_sec / 1000.0f);
    }
    if (kilobytes_per_sec >= 1.0f) {
        return TrafficGraphWidget::tr("%1 kB/s").arg(kilobytes_per_sec);
    }
    return TrafficGraphWidget::tr("%1 B/s").arg(kilobytes_per_sec * 1000.0f);
}

void TrimSamples(QQueue<float>& in, QQueue<float>& out, QQueue<qint64>& times, qint64 now_ms, int range_mins)
{
    const qint64 range_ms = qint64{range_mins} * 60 * 1000;
    while (times.size() > 1 &&
           (times.size() > MAX_SAMPLES + 1 || now_ms - times.at(times.size() - 2) > range_ms)) {
        if (!in.empty()) in.pop_back();
        if (!out.empty()) out.pop_back();
        times.pop_back();
    }
}

float MaxRate(const QQueue<float>& in, const QQueue<float>& out)
{
    float max = 0.0f;
    for (const float f : in) max = std::max(max, f);
    for (const float f : out) max = std::max(max, f);
    return max;
}

int ScrollIntervalMs(int range_mins, int width)
{
    const qint64 range_ms = qint64{std::max(1, range_mins)} * 60 * 1000;
    // One repaint per pixel of movement, but no more than 20 a second.
    return static_cast<int>(std::max<qint64>(50, range_ms / std::max(1, width)));
}
} // namespace TrafficGraph

TrafficGraphWidget::TrafficGraphWidget(QWidget *parent) :
    QWidget(parent),
    timer(nullptr),
    scrollTimer(nullptr),
    clock([] { return QDateTime::currentMSecsSinceEpoch(); }),
    fMax(0.0f),
    nMins(0),
    vSamplesIn(),
    vSamplesOut(),
    vSampleTimes(),
    nAnchorMs(QDateTime::currentMSecsSinceEpoch()),
    nLastBytesIn(0),
    nLastBytesOut(0),
    clientModel(nullptr)
{
    timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &TrafficGraphWidget::updateRates);
    scrollTimer = new QTimer(this);
    scrollTimer->setTimerType(Qt::PreciseTimer);
    connect(scrollTimer, &QTimer::timeout, this, QOverload<>::of(&QWidget::update));
    sampleClock.start();
}

void TrafficGraphWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    scrollTimer->start(TrafficGraph::ScrollIntervalMs(nMins, width() - XMARGIN * 2));
}

void TrafficGraphWidget::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // Nothing to scroll while hidden; the samples are still taken.
    scrollTimer->stop();
}

void TrafficGraphWidget::setClientModel(ClientModel *model)
{
    clientModel = model;
    if(model) {
        nLastBytesIn = model->node().getTotalBytesRecv();
        nLastBytesOut = model->node().getTotalBytesSent();
        sampleClock.restart();
    }
}

int TrafficGraphWidget::getGraphRangeMins() const
{
    return nMins;
}

float TrafficGraphWidget::timeToX(qint64 time_ms) const
{
    return TrafficGraph::TimeToX(time_ms, nAnchorMs, nMins, XMARGIN, width() - XMARGIN * 2);
}

void TrafficGraphWidget::paintPath(QPainterPath &path, const QQueue<float> &samples) const
{
    const int sampleCount = std::min(samples.size(), vSampleTimes.size());
    if(sampleCount > 0) {
        const int h = height() - YMARGIN * 2;
        float x = timeToX(vSampleTimes.at(0));
        path.moveTo(x, YMARGIN + h);
        for(int i = 0; i < sampleCount; ++i) {
            // Each sample is drawn at the time it was taken, so a late
            // timer or a stalled GUI leaves a gap of the right width
            // instead of shifting older samples out of place.
            x = std::max<float>(timeToX(vSampleTimes.at(i)), XMARGIN);
            const float y = YMARGIN + h - h * samples.at(i) / fMax;
            path.lineTo(x, y);
            if (x <= XMARGIN) break;
        }
        path.lineTo(x, YMARGIN + h);
    }
}

void TrafficGraphWidget::paintEvent(QPaintEvent *)
{
    // The right edge of the graph is now, so the time lines and the traffic
    // scroll together as the scroll timer repaints.
    nAnchorMs = clock();
    // The width or the range may have changed since the last paint.
    const int scroll_ms = TrafficGraph::ScrollIntervalMs(nMins, width() - XMARGIN * 2);
    if (scrollTimer->isActive() && scrollTimer->interval() != scroll_ms) {
        scrollTimer->setInterval(scroll_ms);
    }

    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);

    const QColor gridCol(Qt::gray);
    QColor axisCol(gridCol);
    int h = height() - YMARGIN * 2;
    int w = width() - XMARGIN * 2;
    const float yMarginText = 2.0;
    painter.setPen(axisCol);
    painter.drawLine(XMARGIN, YMARGIN + h, width() - XMARGIN, YMARGIN + h);

    if(fMax > 0.0f) {

        // decide what order of magnitude we are
        int base = floor(log10(fMax));
        float val = pow(10.0f, base);

        // draw lines
        painter.setPen(axisCol);
        painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax-yMarginText, TrafficGraph::FormatRate(val));
        for(float y = val; y < fMax; y += val) {
            int yy = YMARGIN + h - h * y / fMax;
            painter.drawLine(XMARGIN, yy, width() - XMARGIN, yy);
        }
        // if we drew 3 or fewer lines, break them up at the next lower order of magnitude
        if(fMax / val <= 3.0f) {
            axisCol = axisCol.darker();
            val = pow(10.0f, base - 1);
            painter.setPen(axisCol);
            painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax-yMarginText, TrafficGraph::FormatRate(val));
            int count = 1;
            for(float y = val; y < fMax; y += val, count++) {
                // don't overwrite lines drawn above
                if(count % 10 == 0)
                    continue;
                int yy = YMARGIN + h - h * y / fMax;
                painter.drawLine(XMARGIN, yy, width() - XMARGIN, yy);
            }
        }

        painter.setRenderHint(QPainter::Antialiasing);
        if(!vSamplesIn.empty()) {
            QPainterPath p;
            paintPath(p, vSamplesIn);
            painter.fillPath(p, QColor(0, 255, 0, 128));
            painter.setPen(Qt::green);
            painter.drawPath(p);
        }
        if(!vSamplesOut.empty()) {
            QPainterPath p;
            paintPath(p, vSamplesOut);
            painter.fillPath(p, QColor(255, 0, 0, 128));
            painter.setPen(Qt::red);
            painter.drawPath(p);
        }
        painter.setRenderHint(QPainter::Antialiasing, false);
    }

    // X axis and vertical time lines, drawn over the traffic
    painter.setPen(gridCol);
    painter.drawLine(XMARGIN, YMARGIN + h, width() - XMARGIN, YMARGIN + h);

    const qint64 utc_offset = QDateTime::fromMSecsSinceEpoch(nAnchorMs).offsetFromUtc();
    const QFontMetrics fm(font());
    const int label_width = GUIUtil::TextWidth(fm, TrafficGraph::Label(nAnchorMs, utc_offset, nMins));
    for (const TrafficGraph::GridLine& line : TrafficGraph::GridLines(nAnchorMs, utc_offset, nMins, XMARGIN, w, label_width)) {
        painter.setPen(gridCol);
        painter.drawLine(line.x, YMARGIN, line.x, YMARGIN + h);

        if (line.labelled) {
            const QString label = TrafficGraph::Label(line.time_ms, utc_offset, nMins);
            const int tw = GUIUtil::TextWidth(fm, label);
            const int lx = std::clamp(line.x - tw / 2, XMARGIN, std::max(XMARGIN, width() - XMARGIN - tw));
            painter.setPen(Qt::white);
            painter.drawText(lx, YMARGIN + h - yMarginText, label);
        }
    }
}

void TrafficGraphWidget::updateRates()
{
    if(!clientModel) return;

    // Divide by the time that really passed: the timer can fire late, and
    // after a GUI stall one sample covers many intervals.
    recordTotals(clientModel->node().getTotalBytesRecv(), clientModel->node().getTotalBytesSent(),
                 sampleClock.restart(), clock());
}

void TrafficGraphWidget::recordTotals(quint64 bytes_in, quint64 bytes_out, qint64 elapsed_ms, qint64 now_ms)
{
    // The bytes carry over to the next sample if no time passed.
    if (elapsed_ms <= 0) return;
    addSample(TrafficGraph::Rate(bytes_in - nLastBytesIn, elapsed_ms),
              TrafficGraph::Rate(bytes_out - nLastBytesOut, elapsed_ms),
              now_ms);
    nLastBytesIn = bytes_in;
    nLastBytesOut = bytes_out;
}

void TrafficGraphWidget::addSample(float in_rate, float out_rate, qint64 now_ms)
{
    vSamplesIn.push_front(in_rate);
    vSamplesOut.push_front(out_rate);
    vSampleTimes.push_front(now_ms);
    TrafficGraph::TrimSamples(vSamplesIn, vSamplesOut, vSampleTimes, now_ms, nMins);
    fMax = TrafficGraph::MaxRate(vSamplesIn, vSamplesOut);
    update();
}

void TrafficGraphWidget::setGraphRangeMins(int mins)
{
    nMins = mins;
    int msecsPerSample = nMins * 60 * 1000 / TrafficGraph::MAX_SAMPLES;
    timer->stop();
    timer->setInterval(msecsPerSample);

    clear();
}

void TrafficGraphWidget::clear()
{
    timer->stop();

    vSamplesOut.clear();
    vSamplesIn.clear();
    vSampleTimes.clear();
    fMax = 0.0f;

    if(clientModel) {
        nLastBytesIn = clientModel->node().getTotalBytesRecv();
        nLastBytesOut = clientModel->node().getTotalBytesSent();
    }
    sampleClock.restart();
    timer->start();
    update();
}
