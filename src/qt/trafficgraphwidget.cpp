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

#define DESIRED_SAMPLES         800

#define XMARGIN                 10
#define YMARGIN                 10

namespace {
/** Format a rate given in kB/s with a unit that suits its size. */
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
} // namespace

TrafficGraphWidget::TrafficGraphWidget(QWidget *parent) :
    QWidget(parent),
    timer(nullptr),
    scrollTimer(nullptr),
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

int TrafficGraphWidget::scrollIntervalMs() const
{
    const int w = std::max(1, width() - XMARGIN * 2);
    const qint64 range_ms = qint64{std::max(1, nMins)} * 60 * 1000;
    // One repaint per pixel of movement, but no more than 20 a second.
    return static_cast<int>(std::max<qint64>(50, range_ms / w));
}

void TrafficGraphWidget::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    scrollTimer->start(scrollIntervalMs());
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
    const int w = width() - XMARGIN * 2;
    const float right = XMARGIN + w;
    if (nMins <= 0) return right;
    const qint64 range_ms = qint64{nMins} * 60 * 1000;
    return right - static_cast<float>(w) * static_cast<float>(nAnchorMs - time_ms) / static_cast<float>(range_ms);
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
    nAnchorMs = QDateTime::currentMSecsSinceEpoch();
    // The width or the range may have changed since the last paint.
    const int scroll_ms = scrollIntervalMs();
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
        painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax-yMarginText, FormatRate(val));
        for(float y = val; y < fMax; y += val) {
            int yy = YMARGIN + h - h * y / fMax;
            painter.drawLine(XMARGIN, yy, width() - XMARGIN, yy);
        }
        // if we drew 3 or fewer lines, break them up at the next lower order of magnitude
        if(fMax / val <= 3.0f) {
            axisCol = axisCol.darker();
            val = pow(10.0f, base - 1);
            painter.setPen(axisCol);
            painter.drawText(XMARGIN, YMARGIN + h - h * val / fMax-yMarginText, FormatRate(val));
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

    if (nMins <= 0 || w <= 0) return;

    // Spacing of the time lines, in seconds
    qint64 interval;
    if (nMins <= 15) interval = 1 * 60;
    else if (nMins <= 60) interval = 5 * 60;
    else if (nMins <= 180) interval = 10 * 60;
    else if (nMins <= 360) interval = 30 * 60;
    else interval = 60 * 60;

    // nAnchorMs (the right edge) is now, so the time lines and the traffic
    // scroll together as the scroll timer repaints.
    const QDateTime anchor = QDateTime::fromMSecsSinceEpoch(nAnchorMs);
    // Align the lines to local wall-clock time, so a timezone that is not
    // a whole number of hours from UTC still gets lines on the hour.
    const qint64 utc_offset = anchor.offsetFromUtc();
    const qint64 local_anchor = nAnchorMs / 1000 + utc_offset;
    const qint64 first_local = local_anchor - (local_anchor % interval);

    // Ranges over 6 hours can cross midnight: name the day in each label.
    const QString label_format = nMins > 360 ? QStringLiteral("ddd hh:mm") : QStringLiteral("hh:mm");
    // Label only every label_step-th line, so labels never overlap. Lines
    // are labelled by their time, not their position, so a label stays on
    // its line as the graph scrolls.
    const QFontMetrics fm(font());
    const int label_width = GUIUtil::TextWidth(fm, anchor.toString(label_format));
    const float line_spacing = static_cast<float>(w) * interval / (qint64{nMins} * 60);
    const qint64 label_step = std::max<qint64>(1, static_cast<qint64>(std::ceil((label_width + 10) / line_spacing)));

    for (qint64 local_t = first_local; ; local_t -= interval) {
        const qint64 t_ms = (local_t - utc_offset) * 1000;
        const int x = static_cast<int>(std::lround(timeToX(t_ms)));
        if (x < XMARGIN) break;

        painter.setPen(gridCol);
        painter.drawLine(x, YMARGIN, x, YMARGIN + h);

        if ((local_t / interval) % label_step == 0) {
            const QString label = QDateTime::fromMSecsSinceEpoch(t_ms).toString(label_format);
            const int tw = GUIUtil::TextWidth(fm, label);
            const int lx = std::clamp(x - tw / 2, XMARGIN, std::max(XMARGIN, width() - XMARGIN - tw));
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
    const qint64 elapsed_ms = sampleClock.restart();
    if (elapsed_ms <= 0) return;

    quint64 bytesIn = clientModel->node().getTotalBytesRecv(),
            bytesOut = clientModel->node().getTotalBytesSent();
    // bytes per millisecond is kB/s
    float in_rate_kilobytes_per_sec = static_cast<float>(bytesIn - nLastBytesIn) / elapsed_ms;
    float out_rate_kilobytes_per_sec = static_cast<float>(bytesOut - nLastBytesOut) / elapsed_ms;
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    vSamplesIn.push_front(in_rate_kilobytes_per_sec);
    vSamplesOut.push_front(out_rate_kilobytes_per_sec);
    vSampleTimes.push_front(now_ms);
    nLastBytesIn = bytesIn;
    nLastBytesOut = bytesOut;

    // Drop samples that are off the left edge of the graph. Keep the
    // first one past it, so the traffic reaches the edge.
    const qint64 range_ms = qint64{nMins} * 60 * 1000;
    while (vSampleTimes.size() > 1 &&
           (vSampleTimes.size() > DESIRED_SAMPLES + 1 || now_ms - vSampleTimes.at(vSampleTimes.size() - 2) > range_ms)) {
        vSamplesIn.pop_back();
        vSamplesOut.pop_back();
        vSampleTimes.pop_back();
    }

    float tmax = 0.0f;
    for (const float f : vSamplesIn) {
        if(f > tmax) tmax = f;
    }
    for (const float f : vSamplesOut) {
        if(f > tmax) tmax = f;
    }
    fMax = tmax;
    update();
}

void TrafficGraphWidget::setGraphRangeMins(int mins)
{
    nMins = mins;
    int msecsPerSample = nMins * 60 * 1000 / DESIRED_SAMPLES;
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
