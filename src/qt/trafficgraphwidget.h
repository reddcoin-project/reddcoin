// Copyright (c) 2011-2020 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_TRAFFICGRAPHWIDGET_H
#define BITCOIN_QT_TRAFFICGRAPHWIDGET_H

#include <QElapsedTimer>
#include <QQueue>
#include <QString>
#include <QWidget>

#include <functional>
#include <vector>

class ClientModel;

QT_BEGIN_NAMESPACE
class QHideEvent;
class QPaintEvent;
class QPainterPath;
class QShowEvent;
class QTimer;
QT_END_NAMESPACE

/**
 * The arithmetic of the network traffic graph, kept free of the clock and
 * the node so it can be tested. Times are milliseconds since the epoch, rates
 * are kB/s, and x coordinates span the plot area [left, left + width].
 */
namespace TrafficGraph {
/** Most samples kept; one is taken every range / MAX_SAMPLES. */
constexpr int MAX_SAMPLES = 800;

/** x coordinate of time_ms on a graph whose right edge is now_ms. */
float TimeToX(qint64 time_ms, qint64 now_ms, int range_mins, int left, int width);

/** Spacing of the vertical time lines, in seconds. */
qint64 GridIntervalSecs(int range_mins);

struct GridLine {
    qint64 time_ms;
    int x;
    bool labelled;
};

/**
 * The vertical time lines of a graph whose right edge is now_ms, newest
 * first. Lines fall on whole intervals of local time (utc_offset_secs from
 * UTC) and none lies left of the plot area. Only enough of them are
 * labelled to keep labels label_width wide from overlapping, chosen by time
 * so a label stays on its line as the graph scrolls.
 */
std::vector<GridLine> GridLines(qint64 now_ms, qint64 utc_offset_secs, int range_mins, int left, int width, int label_width);

/** Text of the label of a time line; ranges over 6 hours name the day. */
QString Label(qint64 time_ms, qint64 utc_offset_secs, int range_mins);

/** Rate of bytes received over elapsed_ms, in kB/s. 0 when no time passed. */
float Rate(quint64 bytes, qint64 elapsed_ms);

/** A rate given in kB/s, with a unit that suits its size. */
QString FormatRate(float kilobytes_per_sec);

/**
 * Drop the oldest samples (at the back) that are off the left edge at now_ms,
 * keeping one past it so the traffic reaches the edge, and keep at most
 * MAX_SAMPLES + 1.
 */
void TrimSamples(QQueue<float>& in, QQueue<float>& out, QQueue<qint64>& times, qint64 now_ms, int range_mins);

/** Largest rate in either queue, 0 if both are empty. */
float MaxRate(const QQueue<float>& in, const QQueue<float>& out);

/** Milliseconds the graph takes to scroll by one pixel, at least 50. */
int ScrollIntervalMs(int range_mins, int width);
} // namespace TrafficGraph

class TrafficGraphWidget : public QWidget
{
    Q_OBJECT

public:
    explicit TrafficGraphWidget(QWidget *parent = nullptr);
    void setClientModel(ClientModel *model);
    int getGraphRangeMins() const;

protected:
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;

public Q_SLOTS:
    void updateRates();
    void setGraphRangeMins(int mins);
    void clear();

private:
    friend class TrafficGraphTests;

    void paintPath(QPainterPath &path, const QQueue<float> &samples) const;
    /** x coordinate of a point in time, measured back from the right edge (nAnchorMs) */
    float timeToX(qint64 time_ms) const;
    /**
     * Record the node's byte totals, elapsed_ms after the previous sample, as
     * a sample of the rates taken at now_ms.
     */
    void recordTotals(quint64 bytes_in, quint64 bytes_out, qint64 elapsed_ms, qint64 now_ms);
    /** Record one sample of the rates, taken at now_ms. */
    void addSample(float in_rate, float out_rate, qint64 now_ms);

    /** Takes a sample every range / TrafficGraph::MAX_SAMPLES */
    QTimer *timer;
    /** Repaints the graph as it scrolls, while it is visible */
    QTimer *scrollTimer;
    /** Wall-clock time in ms since the epoch; replaced by tests */
    std::function<qint64()> clock;
    float fMax;
    int nMins;
    QQueue<float> vSamplesIn;
    QQueue<float> vSamplesOut;
    /** Wall-clock time (ms since epoch) at which each sample was taken, newest first */
    QQueue<qint64> vSampleTimes;
    /** Wall-clock time at the right edge of the graph: the time of the current paint */
    qint64 nAnchorMs;
    /** Time since the previous sample, used to turn byte counts into rates */
    QElapsedTimer sampleClock;
    quint64 nLastBytesIn;
    quint64 nLastBytesOut;
    ClientModel *clientModel;
};

#endif // BITCOIN_QT_TRAFFICGRAPHWIDGET_H
